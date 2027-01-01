#include "motech/pack_audit.h"

#include <string.h>

#include "motech/pack.h"
#include "motech/pack_archive.h"
#include "motech/text.h"

/** Tells whether the store has every call an audit makes. */
static bool store_whole(const MoTechPackStore *store) {
    bool looks = store->open != nullptr && store->was_installed != nullptr;
    return looks && store->rom_found != nullptr && store->reextract != nullptr;
}

/** Tells whether an entry has a valid id, a title and a known need. */
static bool entry_sound(const MoTechPackEntry *entry) {
    bool named = entry->id != nullptr && motech_pack_name_valid(entry->id);
    bool titled = entry->title != nullptr && entry->title[0] != '\0';
    bool known = entry->need == MOTECH_PACK_OPTIONAL || entry->need == MOTECH_PACK_ESSENTIAL;
    return named && titled && known;
}

/** Tells whether an earlier entry has the id of the one at the index. */
static bool id_repeats(const MoTechPackSet *set, size_t index) {
    for (size_t i = 0; i < index; i++) {
        if (strcmp(set->entries[i].id, set->entries[index].id) == 0) {
            return true;
        }
    }
    return false;
}

int motech_pack_set_validate(const MoTechPackSet *set) {
    if (set == nullptr || set->entries == nullptr || !store_whole(&set->store)) {
        return MOTECH_ERR_CONTRACT;
    }
    bool essential = false;
    for (size_t i = 0; i < set->count; i++) {
        if (!entry_sound(&set->entries[i]) || id_repeats(set, i)) {
            return MOTECH_ERR_CONTRACT;
        }
        essential = essential || set->entries[i].need == MOTECH_PACK_ESSENTIAL;
    }
    return essential ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

/** Records that the whole pack is missing or cannot be opened. */
static void fail_whole(MoTechPackResult *result, int status) {
    *result = (MoTechPackResult){.state = MOTECH_PACK_FAILED, .status = status, .whole = true};
}

/** Counts a file that failed, keeps its status when it is the first and its path when it fits. */
static void fail_file(MoTechPackResult *result, const char *path, int status) {
    if (result->missing + result->corrupt == 0) {
        result->status = status;
    }
    result->state = MOTECH_PACK_FAILED;
    if (status == MOTECH_ERR_NOT_FOUND) {
        result->missing++;
    } else {
        result->corrupt++;
    }
    if (result->item_count == MOTECH_PACK_ITEMS_MAX) {
        return;
    }
    char *item = result->items[result->item_count++];
    motech_text_message(item, MOTECH_PACK_ITEM_MAX, "%s", path);
    for (char *c = item; *c != '\0'; c++) {
        if (*c < ' ' || *c > '~') {
            *c = '?'; /* a screen prints the name */
        }
    }
}

/** Looks at one expected file. Any status but MOTECH_OK ends the look at the pack. */
static int look_at_file(const MoTechPackView *view, size_t index, MoTechPackResult *result) {
    const char *path = view->expected(view->self, index);
    if (path == nullptr || !motech_pack_path_valid(path)) {
        return MOTECH_ERR_FORMAT;
    }
    int status = view->check(view->self, path);
    if (status == MOTECH_OK || status == MOTECH_ERR_NOMEM) {
        return status;
    }
    if (view->covered != nullptr && view->covered(view->self, path)) {
        result->covered++;
    } else {
        fail_file(result, path, status);
    }
    return MOTECH_OK;
}

/** Looks at every expected file of an open pack. A list that cannot be read breaks the pack. */
static int look_at_files(const MoTechPackView *view, MoTechPackResult *result) {
    if (view->expected == nullptr || view->check == nullptr || view->expected_count == 0) {
        fail_whole(result, MOTECH_ERR_CONTRACT);
        return MOTECH_OK;
    }
    for (size_t i = 0; i < view->expected_count; i++) {
        int status = look_at_file(view, i, result);
        if (status == MOTECH_ERR_NOMEM) {
            return status;
        }
        if (status != MOTECH_OK) {
            fail_whole(result, status);
            return MOTECH_OK;
        }
    }
    return MOTECH_OK;
}

/** Returns where a pack stands that is not installed. */
static void judge_absent(const MoTechPackStore *store, const MoTechPackEntry *entry,
                         MoTechPackResult *result) {
    if (entry->need == MOTECH_PACK_OPTIONAL) {
        result->state = MOTECH_PACK_ABSENT;
    } else if (store->was_installed(store->self, entry->id)) {
        fail_whole(result, MOTECH_ERR_NOT_FOUND);
    } else {
        result->state = MOTECH_PACK_NEW;
    }
}

/** Writes the state of a pack as it is installed now. */
static int look_at_pack(const MoTechPackStore *store, const MoTechPackEntry *entry,
                        MoTechPackResult *result) {
    *result = (MoTechPackResult){.state = MOTECH_PACK_READY};
    MoTechPackView view = {0};
    int status = store->open(store->self, entry->id, &view);
    if (status == MOTECH_ERR_NOMEM) {
        return status;
    }
    if (status == MOTECH_ERR_NOT_FOUND) {
        judge_absent(store, entry, result);
        return MOTECH_OK;
    }
    if (status != MOTECH_OK) {
        fail_whole(result, status);
        return MOTECH_OK;
    }
    status = look_at_files(&view, result);
    if (store->close != nullptr) {
        store->close(store->self, &view);
    }
    return status;
}

/** Tells whether a ROM could make a pack better. */
static bool wants_rom(const MoTechPackResult *result) {
    bool lacks = result->state == MOTECH_PACK_FAILED || result->state == MOTECH_PACK_NEW;
    return lacks || result->covered > 0;
}

/** Audits one pack and, when it lacks a file and its ROM is found, makes it again. */
static int audit_pack(const MoTechPackStore *store, const MoTechPackEntry *entry,
                      MoTechPackResult *result) {
    int status = look_at_pack(store, entry, result);
    if (status != MOTECH_OK || !wants_rom(result)) {
        return status;
    }
    if (!store->rom_found(store->self, entry->id)) {
        return MOTECH_OK;
    }
    result->rom_found = true;
    int made = store->reextract(store->self, entry->id, result);
    status = look_at_pack(store, entry, result); /* also after a failure, which may leave a pack */
    if (result->state == MOTECH_PACK_NEW) {
        fail_whole(result,
                   MOTECH_ERR_NOT_FOUND); /* the ROM is there, so nobody has to ask for it */
    }
    result->rom_found = true;
    result->reextracted = true;
    result->reextract_status = made;
    return status;
}

int motech_pack_audit_one(const MoTechPackSet *set, size_t index, MoTechPackResult *result) {
    if (result == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int status = motech_pack_set_validate(set);
    if (status != MOTECH_OK) {
        return status;
    }
    if (index >= set->count) {
        return MOTECH_ERR_INVALID;
    }
    status = audit_pack(&set->store, &set->entries[index], result);
    if (status != MOTECH_OK) {
        *result = (MoTechPackResult){0};
    }
    return status;
}

int motech_pack_audit(const MoTechPackSet *set, MoTechPackResult *results) {
    if (results == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int status = motech_pack_set_validate(set);
    if (status != MOTECH_OK) {
        return status;
    }
    memset(results, 0, set->count * sizeof results[0]);
    for (size_t i = 0; status == MOTECH_OK && i < set->count; i++) {
        status = motech_pack_audit_one(set, i, &results[i]);
    }
    return status;
}

int motech_pack_result_fail(MoTechPackResult *result, const char *item, int status) {
    if (result == nullptr || item == nullptr || status == MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    bool loaded = result->state == MOTECH_PACK_READY || result->state == MOTECH_PACK_FAILED;
    if (!loaded || result->whole || item[0] == '\0') {
        return MOTECH_ERR_INVALID;
    }
    fail_file(result, item, status);
    return MOTECH_OK;
}

/** Returns what one pack alone means for the start. */
static MoTechPackVerdict verdict_of(MoTechPackNeed need, MoTechPackState state) {
    bool needed = need == MOTECH_PACK_ESSENTIAL;
    switch (state) {
    case MOTECH_PACK_READY:
        return MOTECH_PACK_BOOT;
    case MOTECH_PACK_ABSENT:
        return needed ? MOTECH_PACK_EXIT : MOTECH_PACK_BOOT;
    case MOTECH_PACK_NEW:
        return MOTECH_PACK_FIRST_START;
    case MOTECH_PACK_FAILED:
        return needed ? MOTECH_PACK_EXIT : MOTECH_PACK_CONTINUE;
    case MOTECH_PACK_UNCHECKED:
        return MOTECH_PACK_EXIT;
    }
    return MOTECH_PACK_EXIT;
}

MoTechPackVerdict motech_pack_verdict(const MoTechPackSet *set, const MoTechPackResult *results) {
    if (set == nullptr || set->entries == nullptr || results == nullptr) {
        return MOTECH_PACK_EXIT;
    }
    bool essential = false;
    MoTechPackVerdict verdict = MOTECH_PACK_BOOT;
    for (size_t i = 0; i < set->count; i++) {
        MoTechPackVerdict one = verdict_of(set->entries[i].need, results[i].state);
        verdict = one < verdict ? one : verdict; /* the order of the verdicts is their weight */
        essential = essential || set->entries[i].need == MOTECH_PACK_ESSENTIAL;
    }
    return essential ? verdict : MOTECH_PACK_EXIT;
}

int motech_pack_check_vfs(void *self, const char *path) {
    const MoTechVfs *vfs = self;
    void *data = nullptr;
    size_t size = 0;
    if (vfs == nullptr || path == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int status = motech_vfs_read(vfs, path, &data, &size);
    motech_vfs_free(data);
    return status;
}

int motech_pack_check_archive(void *self, const char *path) {
    const MoTechArchive *archive = self;
    if (archive == nullptr || path == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    return motech_archive_holds(archive, path) ? MOTECH_OK : MOTECH_ERR_NOT_FOUND;
}
