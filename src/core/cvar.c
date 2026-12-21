#include "motech/cvar.h"

#include <limits.h>
#include <stdlib.h>
#include <strings.h>

#include "internal.h"

typedef struct Entry {
    MoTechCvar pub;
    char *name;
    char *string;
    char *reset;
    MoTechCvarValidateFn validate;
    void *validate_user;
} Entry;

struct MoTechCvarRegistry {
    Entry **items;
    size_t count;
    size_t cap;
};

static void parse_numbers(Entry *e) {
    long n = strtol(e->string, nullptr, 10);
    if (n > INT32_MAX) {
        n = INT32_MAX;
    } else if (n < INT32_MIN) {
        n = INT32_MIN;
    }
    e->pub.integer = (int32_t)n;
    e->pub.value = strtof(e->string, nullptr);
}

static Entry *lookup(const MoTechCvarRegistry *r, const char *name) {
    if (!r || !name) {
        return nullptr;
    }
    for (size_t i = 0; i < r->count; i++) {
        if (strcasecmp(r->items[i]->name, name) == 0) {
            return r->items[i];
        }
    }
    return nullptr;
}

static int assign(Entry *e, const char *value) {
    if (strcmp(e->string, value) == 0) {
        return MOTECH_OK;
    }
    char *copy = motech_strdup(value);
    if (!copy) {
        return MOTECH_ERR_NOMEM;
    }
    free(e->string);
    e->string = copy;
    e->pub.string = copy;
    e->pub.modified = 1;
    parse_numbers(e);
    return MOTECH_OK;
}

bool motech_cvar_name_valid(const char *name) {
    if (!name || !*name) {
        return false;
    }
    for (const char *p = name; *p; p++) {
        char c = *p;
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 c == '_' || c == '.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

MoTechCvarRegistry *motech_cvar_registry_create(void) {
    return (MoTechCvarRegistry *)calloc(1, sizeof(MoTechCvarRegistry));
}

void motech_cvar_registry_destroy(MoTechCvarRegistry *r) {
    if (!r) {
        return;
    }
    for (size_t i = 0; i < r->count; i++) {
        Entry *e = r->items[i];
        free(e->name);
        free(e->string);
        free(e->reset);
        free(e);
    }
    free((void *)r->items);
    free(r);
}

const MoTechCvar *motech_cvar_register(MoTechCvarRegistry *r, const char *name, const char *def,
                                       uint32_t flags) {
    if (!r || !def || !motech_cvar_name_valid(name)) {
        return nullptr;
    }
    Entry *e = lookup(r, name);
    if (e) {
        char *reset = motech_strdup(def);
        if (!reset) {
            return nullptr;
        }
        free(e->reset);
        e->reset = reset;
        e->pub.reset = reset;
        e->pub.flags |= flags;
        return &e->pub;
    }
    if (r->count == r->cap) {
        size_t cap = r->cap ? r->cap * 2 : 16;
        Entry **items = (Entry **)realloc((void *)r->items, cap * sizeof(Entry *));
        if (!items) {
            return nullptr;
        }
        r->items = items;
        r->cap = cap;
    }
    e = (Entry *)calloc(1, sizeof(Entry));
    if (!e) {
        return nullptr;
    }
    e->name = motech_strdup(name);
    e->string = motech_strdup(def);
    e->reset = motech_strdup(def);
    if (!e->name || !e->string || !e->reset) {
        free(e->name);
        free(e->string);
        free(e->reset);
        free(e);
        return nullptr;
    }
    e->pub.name = e->name;
    e->pub.string = e->string;
    e->pub.reset = e->reset;
    e->pub.flags = flags;
    parse_numbers(e);
    r->items[r->count++] = e;
    return &e->pub;
}

const MoTechCvar *motech_cvar_find(const MoTechCvarRegistry *r, const char *name) {
    Entry *e = lookup(r, name);
    return e ? &e->pub : nullptr;
}

int motech_cvar_set_force(MoTechCvarRegistry *r, const char *name, const char *value) {
    Entry *e = lookup(r, name);
    if (!e) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!value) {
        return MOTECH_ERR_INVALID;
    }
    if (e->validate && !e->validate(e->validate_user, value)) {
        return MOTECH_ERR_INVALID;
    }
    return assign(e, value);
}

int motech_cvar_set_validator(MoTechCvarRegistry *r, const char *name, MoTechCvarValidateFn fn,
                              void *user) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    Entry *e = lookup(r, name);
    if (!e) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (fn && !fn(user, e->string)) {
        return MOTECH_ERR_INVALID;
    }
    e->validate = fn;
    e->validate_user = fn ? user : nullptr;
    return MOTECH_OK;
}

int motech_cvar_set(MoTechCvarRegistry *r, const char *name, const char *value) {
    Entry *e = lookup(r, name);
    if (e && (e->pub.flags & MOTECH_CVAR_READONLY)) {
        return MOTECH_ERR_READONLY;
    }
    return motech_cvar_set_force(r, name, value);
}

int motech_cvar_reset(MoTechCvarRegistry *r, const char *name) {
    Entry *e = lookup(r, name);
    if (!e) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (e->pub.flags & MOTECH_CVAR_READONLY) {
        return MOTECH_ERR_READONLY;
    }
    return assign(e, e->reset);
}

void motech_cvar_clear_modified(MoTechCvarRegistry *r, const char *name) {
    Entry *e = lookup(r, name);
    if (e) {
        e->pub.modified = 0;
    }
}

size_t motech_cvar_count(const MoTechCvarRegistry *r) {
    return r ? r->count : 0;
}

void motech_cvar_each(const MoTechCvarRegistry *r, MoTechCvarVisitFn fn, void *user) {
    if (!r || !fn) {
        return;
    }
    for (size_t i = 0; i < r->count; i++) {
        fn(user, &r->items[i]->pub);
    }
}
