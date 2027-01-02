#include "motech/hold.h"

#include <stdlib.h>
#include <string.h>

#include "map.h"

/** One key. A forgotten one has no name and stands in the table of ids alone. */
typedef struct Key {
    HoldLink by_id; /* first, so a link of that table is its key */
    HoldLink by_name;
    char *name;
    size_t uses;
    uint32_t id;
} Key;

struct MoTechHoldKeys {
    MoTechHoldHost host;
    HoldMap names;
    HoldMap ids;
};

static Key *key_of_name(HoldLink *link) {
    return (Key *)(void *)((char *)link - offsetof(Key, by_name));
}

static uint64_t name_hash(const char *name) {
    uint64_t hash = UINT64_C(0xcbf29ce484222325);
    for (const char *at = name; *at != '\0'; at++) {
        hash = (hash ^ (unsigned char)*at) * UINT64_C(0x100000001b3);
    }
    return hash;
}

static Key *named(const MoTechHoldKeys *keys, const char *name) {
    const uint64_t hash = name_hash(name);
    for (HoldLink *link = hold_map_chain(&keys->names, hash); link != nullptr; link = link->next) {
        Key *key = key_of_name(link);
        if (link->hash == hash && strcmp(key->name, name) == 0) {
            return key;
        }
    }
    return nullptr;
}

static void key_free(Key *key) {
    free(key->name);
    free(key);
}

/** A new key in both tables with no use, or null without memory. */
static Key *key_make(MoTechHoldKeys *keys, const char *name, uint32_t id) {
    Key *key = calloc(1, sizeof(Key));
    const size_t size = strlen(name) + 1U;
    char *copy = key != nullptr ? malloc(size) : nullptr;
    if (copy == nullptr) {
        free(key);
        return nullptr;
    }
    memcpy(copy, name, size);
    key->name = copy;
    key->id = id;
    key->by_id.hash = hold_hash_number(id);
    key->by_name.hash = name_hash(name);
    if (hold_map_add(&keys->ids, &key->by_id) != MOTECH_OK) {
        key_free(key);
        return nullptr;
    }
    if (hold_map_add(&keys->names, &key->by_name) != MOTECH_OK) {
        hold_map_remove(&keys->ids, &key->by_id);
        key_free(key);
        return nullptr;
    }
    return key;
}

int motech_hold_keys_create(const MoTechHoldHost *host, MoTechHoldKeys **out) {
    if (host == nullptr || host->release == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechHoldKeys *keys = calloc(1, sizeof(MoTechHoldKeys));
    if (keys == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    keys->host = *host;
    *out = keys;
    return MOTECH_OK;
}

/** Frees every key, giving its registration back when asked to. */
static void empty(MoTechHoldKeys *keys, bool give_back) {
    for (size_t i = 0; i < keys->ids.size; i++) {
        HoldLink *link = keys->ids.buckets[i];
        while (link != nullptr) {
            Key *key = (Key *)(void *)link;
            link = link->next;
            if (give_back) {
                keys->host.release(keys->host.user, key->id);
            }
            key_free(key);
        }
    }
    hold_map_clear(&keys->ids);
    hold_map_clear(&keys->names);
}

void motech_hold_keys_destroy(MoTechHoldKeys *keys) {
    if (keys != nullptr) {
        empty(keys, true);
        free(keys);
    }
}

void motech_hold_keys_forfeit(MoTechHoldKeys *keys) {
    if (keys != nullptr) {
        empty(keys, false);
    }
}

int motech_hold_keys_use(MoTechHoldKeys *keys, const char *key, uint32_t *id) {
    if (keys == nullptr || key == nullptr || id == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    Key *found = named(keys, key);
    if (found == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    found->uses++;
    *id = found->id;
    return MOTECH_OK;
}

int motech_hold_keys_add(MoTechHoldKeys *keys, const char *key, uint32_t id, uint32_t *held) {
    if (keys == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (key == nullptr || held == nullptr) {
        keys->host.release(keys->host.user, id);
        return MOTECH_ERR_INVALID;
    }
    Key *found = named(keys, key);
    const bool known = found != nullptr;
    if (!known) {
        found = key_make(keys, key, id);
    }
    if (known || found == nullptr) {
        keys->host.release(keys->host.user, id);
    }
    if (found == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    found->uses++;
    *held = found->id;
    return MOTECH_OK;
}

void motech_hold_keys_done(MoTechHoldKeys *keys, uint32_t id) {
    if (keys == nullptr) {
        return;
    }
    const uint64_t hash = hold_hash_number(id);
    HoldLink *link = hold_map_chain(&keys->ids, hash);
    while (link != nullptr && ((Key *)(void *)link)->id != id) {
        link = link->next;
    }
    Key *key = (Key *)(void *)link;
    if (key == nullptr || --key->uses != 0) {
        return;
    }
    hold_map_remove(&keys->ids, &key->by_id);
    if (key->name != nullptr) {
        hold_map_remove(&keys->names, &key->by_name);
    }
    key_free(key);
    keys->host.release(keys->host.user, id);
}

void motech_hold_keys_forget(MoTechHoldKeys *keys) {
    if (keys == nullptr) {
        return;
    }
    for (size_t i = 0; i < keys->ids.size; i++) {
        for (HoldLink *link = keys->ids.buckets[i]; link != nullptr; link = link->next) {
            Key *key = (Key *)(void *)link;
            free(key->name);
            key->name = nullptr;
        }
    }
    hold_map_clear(&keys->names);
}

MoTechHoldKeysStats motech_hold_keys_stats(const MoTechHoldKeys *keys) {
    return (MoTechHoldKeysStats){.entries = keys->ids.count,
                                 .places = keys->ids.size + keys->names.size};
}
