/* The reader of the sound table of a pack. */
#include "motech/pack_cues.h"

#include <stdlib.h>
#include <string.h>

#include "json_place.h"
#include "motech/pack.h"

static const char kSchema[] = "motech.cues/1";
static const char kOwner[] = "owner";
static const char kOwners[] = "owners";
static const char kCues[] = "cues";
static const char kChance[] = "chance";
static const char kCooldown[] = "cooldown";
static const char kMissing[] = "missing";
static const char kQuip[] = "quip";
static const char kPick[] = "pick";
static const char kGain[] = "gain";
static const char kFalloff[] = "falloff";
static const char kLoop[] = "loop";
static const char kFolder[] = "audio/";
static constexpr double GAIN_MOST = 4.0;
static constexpr double FALLOFF_MOST = 4.0;
static constexpr double COOLDOWN_MOST = 3600.0;
static constexpr size_t WORD_CAP = 16;
/* What a lookup gives for a name that is not there. */
static constexpr size_t NOWHERE = SIZE_MAX;

/** The document, what it is read against and the table so far. */
typedef struct {
    const MoTechJson *json;
    const MoTechCueSource *source;
    MoTechCueTable *table;
    MoTechPackFault *fault; /* why the table as a whole is refused */
} Reader;

/* The reasons that more than one check gives. */
static const char kBadCue[] = "owner %s, cue %s: %s is missing or out of range";
static const char kBadEntry[] = "owner %s: its entry is malformed";

/** Tells whether the kinds of the game hold to their invariant. */
static bool kinds_valid(const MoTechCueSource *source) {
    for (size_t i = 0; i < source->kind_count; i++) {
        const MoTechCueKind *kind = &source->kinds[i];
        const bool counted =
            kind->cue_count <= MOTECH_CUE_NAMES_MAX && kind->required <= kind->cue_count;
        if (!counted || kind->name == nullptr) {
            return false;
        }
    }
    return true;
}

/** Reads the member owner of an entry: the index of its kind and its id. */
static bool read_owner(const Reader *r, uint32_t entry, MoTechCueOwner *out) {
    static const char *const names[] = {"kind", "id"};
    static const MoTechJsonMembers members = {names, 2, 2};
    const uint32_t node = motech_json_member(r->json, entry, kOwner);
    char kind[MOTECH_CUE_ID_MAX];
    if (!motech_json_has_only(r->json, node, &members) ||
        !motech_json_text(r->json, motech_json_member(r->json, node, "kind"), kind, sizeof kind)) {
        return false;
    }
    if (!motech_json_text(r->json, motech_json_member(r->json, node, "id"), out->id,
                          sizeof out->id)) {
        return false;
    }
    for (size_t i = 0; i < r->source->kind_count; i++) {
        if (strcmp(r->source->kinds[i].name, kind) == 0) {
            out->kind = (uint32_t)i;
            return true;
        }
    }
    return false;
}

/** Finds the owner of a kind with an id among those read so far, hidden ones too. */
static size_t find_owner(const MoTechCueTable *table, uint32_t kind, const char *id) {
    for (size_t i = 0; i < table->owner_count; i++) {
        if (table->owners[i].kind == kind && strcmp(table->owners[i].id, id) == 0) {
            return i;
        }
    }
    return NOWHERE;
}

/** Finds the cue that a string node names among those of a kind. */
static size_t find_cue(const Reader *r, uint32_t kind, uint32_t node) {
    const MoTechCueKind *known = &r->source->kinds[kind];
    char name[MOTECH_CUE_ID_MAX];
    if (!motech_json_text(r->json, node, name, sizeof name)) {
        return NOWHERE;
    }
    for (size_t i = 0; i < known->cue_count; i++) {
        if (strcmp(known->cues[i], name) == 0) {
            return i;
        }
    }
    return NOWHERE;
}

/** Reads the cues that an owner has no sound for. A line it may have is never one of them. */
static bool read_missing(const Reader *r, uint32_t entry, MoTechCueOwner *owner) {
    const uint32_t list = motech_json_member(r->json, entry, kMissing);
    if (!motech_json_is(r->json, list, MOTECH_JSON_ARRAY)) {
        return motech_pack_refuse(&owner->fault, kBadEntry, owner->id);
    }
    for (uint32_t i = 0; i < motech_json_count(r->json, list); i++) {
        const size_t cue = find_cue(r, owner->kind, motech_json_item(r->json, list, i));
        const bool known = cue < r->source->kinds[owner->kind].required;
        const uint64_t bit = known ? (uint64_t)1 << cue : 0;
        if (!known || (owner->missing & bit) != 0) {
            return motech_pack_refuse(&owner->fault,
                                      "owner %s: missing[%u] is no cue or stands twice", owner->id,
                                      (unsigned)i);
        }
        owner->missing |= bit;
    }
    return true;
}

/** Reads how often an owner speaks, which it may leave out. */
static bool read_quip(const Reader *r, uint32_t entry, MoTechCueOwner *owner) {
    static const char *const names[] = {kChance, kCooldown};
    static const MoTechJsonMembers members = {names, 2, 2};
    const uint32_t quip = motech_json_member(r->json, entry, kQuip);
    if (quip == MOTECH_JSON_NONE) {
        return true;
    }
    const uint32_t chance = motech_json_member(r->json, quip, kChance);
    const uint32_t cooldown = motech_json_member(r->json, quip, kCooldown);
    const MoTechJsonRange wait = {0.0, COOLDOWN_MOST};
    const bool timed =
        motech_json_has_only(r->json, quip, &members) &&
        motech_json_number_in(r->json, chance, (MoTechJsonRange){0.0, 1.0}, &owner->chance) &&
        motech_json_number_in(r->json, cooldown, wait, &owner->cooldown);
    if (!timed || owner->chance <= 0.0f) {
        return motech_pack_refuse(
            &owner->fault,
            "owner %s: quip needs a chance over 0 to 1 and a cooldown of 0 to 3600 seconds",
            owner->id);
    }
    return true;
}

/** Reads what one entry says about its owner. A fault hides the owner. */
static void read_entry(const Reader *r, uint32_t entry, MoTechCueOwner *owner) {
    static const char *const names[] = {kOwner, kMissing, kQuip};
    static const MoTechJsonMembers members = {names, 3, 2};
    if (!motech_json_has_only(r->json, entry, &members)) {
        (void)motech_pack_refuse(&owner->fault, kBadEntry, owner->id);
        owner->hidden = true;
        return;
    }
    owner->hidden = !read_quip(r, entry, owner) || !read_missing(r, entry, owner);
}

/** Reads every owner. One that stands twice makes the table wrong as a whole. */
static int read_owners(const Reader *r) {
    const uint32_t list = motech_json_member(r->json, 0, kOwners);
    const uint32_t count = motech_json_count(r->json, list);
    r->table->owners = calloc((size_t)count + 1, sizeof *r->table->owners);
    if (r->table->owners == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t entry = motech_json_item(r->json, list, i);
        MoTechCueOwner owner = {0};
        if (!read_owner(r, entry, &owner)) {
            (void)motech_pack_refuse(r->fault, "owners[%u] names no owner of a known kind",
                                     (unsigned)i);
            return MOTECH_ERR_FORMAT;
        }
        if (find_owner(r->table, owner.kind, owner.id) != NOWHERE) {
            (void)motech_pack_refuse(r->fault, "owner %s is listed twice", owner.id);
            return MOTECH_ERR_FORMAT;
        }
        read_entry(r, entry, &owner);
        r->table->owner_count++;
        r->table->owners[r->table->owner_count - 1] = owner;
    }
    return MOTECH_OK;
}

/** Reads the path of a row, a sound in the folder of the pack. */
static bool read_path(const Reader *r, uint32_t entry, char *out) {
    const size_t pack = strlen(r->source->pack);
    const size_t folder = sizeof kFolder - 1;
    if (!motech_json_text(r->json, motech_json_member(r->json, entry, "path"), out,
                          MOTECH_CUE_PATH_MAX) ||
        motech_pack_classify(out) != MOTECH_ASSET_SOUND) {
        return false;
    }
    return strncmp(out, kFolder, folder) == 0 &&
           strncmp(out + folder, r->source->pack, pack) == 0 && out[folder + pack] == '/';
}

/** Reads the member pick, which is random or cycle. */
static bool read_pick(const Reader *r, uint32_t entry, bool *in_turn) {
    char word[WORD_CAP];
    if (!motech_json_text(r->json, motech_json_member(r->json, entry, kPick), word, sizeof word)) {
        return false;
    }
    *in_turn = strcmp(word, "cycle") == 0;
    return *in_turn || strcmp(word, "random") == 0;
}

/** Reads a whole number of a row. */
static bool read_whole(const Reader *r, uint32_t entry, const char *name, MoTechJsonRange range,
                       int64_t *out) {
    return motech_json_whole_in(r->json, motech_json_member(r->json, entry, name), range, out);
}

/** Reads the loop of a row. One that repeats ends after its start. */
static bool read_loop(const Reader *r, uint32_t entry, MoTechCueRow *row) {
    const MoTechJsonRange samples = {0.0, INT32_MAX};
    int64_t start = 0;
    int64_t end = 0;
    const bool placed = read_whole(r, entry, "loop_start", samples, &start) &&
                        read_whole(r, entry, "loop_end", samples, &end);
    row->loop_start = (uint32_t)start;
    row->loop_end = (uint32_t)end;
    if (!placed ||
        !motech_json_bool(r->json, motech_json_member(r->json, entry, kLoop), &row->loop)) {
        return false;
    }
    return !row->loop || start < end;
}

/** Reads the pitch of a row. */
static bool read_pitch(const Reader *r, uint32_t entry, MoTechCueRow *row) {
    static const char *const names[] = {"cents", "swing_base", "swing_reach"};
    int32_t *const to[] = {&row->cents, &row->swing_base, &row->swing_reach};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        int64_t value = 0;
        if (!read_whole(r, entry, names[i], (MoTechJsonRange){INT16_MIN, INT16_MAX}, &value)) {
            return false;
        }
        *to[i] = (int32_t)value;
    }
    return true;
}

/** Reads the optional tag, a name that starts as every tag of a rig does. */
static bool read_tag(const Reader *r, uint32_t entry, MoTechCueRow *row) {
    static const char start[] = "tag_";
    const uint32_t node = motech_json_member(r->json, entry, "tag");
    if (node == MOTECH_JSON_NONE) {
        return true;
    }
    return motech_json_text(r->json, node, row->tag, sizeof row->tag) &&
           strncmp(row->tag, start, sizeof start - 1) == 0;
}

/** Finds the member of a row that is missing or out of range, or nullptr. */
static const char *bad_member(const Reader *r, uint32_t entry, MoTechCueRow *row) {
    int64_t falloff = 0;
    const uint32_t gain = motech_json_member(r->json, entry, kGain);
    if (!motech_json_number_in(r->json, gain, (MoTechJsonRange){0.0, GAIN_MOST}, &row->gain)) {
        return kGain;
    }
    if (!read_whole(r, entry, kFalloff, (MoTechJsonRange){0.0, FALLOFF_MOST}, &falloff)) {
        return kFalloff;
    }
    row->falloff = (uint32_t)falloff;
    if (!read_pick(r, entry, &row->in_turn)) {
        return kPick;
    }
    if (!read_loop(r, entry, row)) {
        return kLoop;
    }
    if (!read_pitch(r, entry, row)) {
        return "the pitch";
    }
    return read_tag(r, entry, row) ? nullptr : "tag";
}

/** Reads all of a row but its owner and its cue, and tells the owner what is wrong with it. */
static bool read_sound(const Reader *r, uint32_t entry, MoTechCueRow *row, MoTechCueOwner *owner) {
    static const char *const names[] = {
        kOwner,       "cue",      kPick,   "path",       kGain,         kFalloff, kLoop,
        "loop_start", "loop_end", "cents", "swing_base", "swing_reach", "tag"};
    static const MoTechJsonMembers members = {names, 13, 12};
    const char *cue = r->source->kinds[owner->kind].cues[row->cue];
    if (!motech_json_has_only(r->json, entry, &members)) {
        return motech_pack_refuse(&owner->fault, "owner %s, cue %s: the row is malformed",
                                  owner->id, cue);
    }
    if (!read_path(r, entry, row->path)) {
        return motech_pack_refuse(&owner->fault, "owner %s, cue %s: %s is outside audio/%s/",
                                  owner->id, cue, row->path, r->source->pack);
    }
    const char *bad = bad_member(r, entry, row);
    return bad == nullptr || motech_pack_refuse(&owner->fault, kBadCue, owner->id, cue, bad);
}

/** Tells whether an earlier row of the cue has the same way to pick. */
static bool picks_agree(const MoTechCueTable *table, const MoTechCueRow *row) {
    const size_t first = motech_pack_cues_next(table, &table->owners[row->owner], row->cue, 0);
    return first == table->row_count || table->rows[first].in_turn == row->in_turn;
}

/** Reads the cue and the sound of a row of an owner. */
static bool read_cue(const Reader *r, uint32_t entry, MoTechCueRow *row, MoTechCueOwner *owner) {
    const size_t cue = find_cue(r, owner->kind, motech_json_member(r->json, entry, "cue"));
    if (cue == NOWHERE) {
        return motech_pack_refuse(&owner->fault, "owner %s: a row names no cue of its kind",
                                  owner->id);
    }
    row->cue = (uint32_t)cue;
    if (!read_sound(r, entry, row, owner)) {
        return false;
    }
    if (!picks_agree(r->table, row)) {
        return motech_pack_refuse(&owner->fault, "owner %s, cue %s has two pick rules", owner->id,
                                  r->source->kinds[owner->kind].cues[cue]);
    }
    return true;
}

/** Reads one row. A fault hides its owner, and the row of a hidden owner is passed over. */
static bool read_row(const Reader *r, uint32_t entry) {
    MoTechCueOwner named = {0};
    if (!read_owner(r, entry, &named)) {
        return false;
    }
    const size_t at = find_owner(r->table, named.kind, named.id);
    if (at == NOWHERE) {
        return false;
    }
    MoTechCueOwner *owner = &r->table->owners[at];
    MoTechCueRow row = {.owner = (uint32_t)at};
    if (!read_cue(r, entry, &row, owner)) {
        owner->hidden = true;
        return true;
    }
    owner->played |= (uint64_t)1 << row.cue;
    r->table->row_count++;
    r->table->rows[r->table->row_count - 1] = row;
    return true;
}

/** Reads every row. */
static int read_rows(const Reader *r) {
    const uint32_t list = motech_json_member(r->json, 0, kCues);
    const uint32_t count = motech_json_count(r->json, list);
    r->table->rows = calloc((size_t)count + 1, sizeof *r->table->rows);
    if (r->table->rows == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (!read_row(r, motech_json_item(r->json, list, i))) {
            (void)motech_pack_refuse(
                r->fault, "cues[%u] is malformed or its owner has no entry in owners", (unsigned)i);
            return MOTECH_ERR_FORMAT;
        }
    }
    return MOTECH_OK;
}

/** Tells whether an owner answers once for each cue it must, and speaks only by its chance. */
static bool answered(const MoTechCueKind *kind, MoTechCueOwner *owner) {
    bool speaks = false;
    for (size_t i = kind->required; i < kind->cue_count; i++) {
        speaks = speaks || (owner->played >> i & 1) != 0;
    }
    if (speaks != (owner->chance > 0.0f)) {
        return motech_pack_refuse(&owner->fault, "owner %s, quip %s", owner->id,
                                  speaks ? "has rows and no chance and cooldown"
                                         : "has a chance and cooldown and no rows");
    }
    for (size_t i = 0; i < kind->required; i++) {
        const bool played = (owner->played >> i & 1) != 0;
        if (played == ((owner->missing >> i & 1) != 0)) {
            return motech_pack_refuse(
                &owner->fault, "owner %s, cue %s is %s", owner->id, kind->cues[i],
                played ? "in cues and in missing" : "in neither cues nor missing");
        }
    }
    return true;
}

/** Checks the head of the document. */
static bool head_valid(const Reader *r) {
    static const char *const names[] = {"schema", "pack", kOwners, kCues};
    static const MoTechJsonMembers members = {names, 4, 4};
    char pack[MOTECH_CUE_ID_MAX];
    if (!motech_json_has_only(r->json, 0, &members) ||
        !motech_json_text(r->json, motech_json_member(r->json, 0, "pack"), pack, sizeof pack)) {
        return false;
    }
    const bool lists =
        motech_json_is(r->json, motech_json_member(r->json, 0, kOwners), MOTECH_JSON_ARRAY) &&
        motech_json_is(r->json, motech_json_member(r->json, 0, kCues), MOTECH_JSON_ARRAY);
    return lists && strcmp(pack, r->source->pack) == 0;
}

/** Reads the whole table. */
static int read_table(const Reader *r) {
    if (!head_valid(r)) {
        (void)motech_pack_refuse(r->fault, "not a %s table of this pack", kSchema);
        return MOTECH_ERR_FORMAT;
    }
    int status = read_owners(r);
    if (status == MOTECH_OK) {
        status = read_rows(r);
    }
    for (size_t i = 0; status == MOTECH_OK && i < r->table->owner_count; i++) {
        MoTechCueOwner *owner = &r->table->owners[i];
        owner->hidden = owner->hidden || !answered(&r->source->kinds[owner->kind], owner);
    }
    return status;
}

int motech_pack_cues_read(const MoTechCueSource *source, MoTechCueTable *out,
                          MoTechPackFault *fault) {
    if (source == nullptr || out == nullptr || source->bytes == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (source->pack == nullptr || !kinds_valid(source)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    int status = motech_json_open_told(source->bytes, source->size, kSchema, fault, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechCueTable table = {0};
    status = read_table(
        &(Reader){.json = &file.json, .source = source, .table = &table, .fault = fault});
    motech_json_close(&file);
    if (status == MOTECH_OK) {
        *out = table;
    } else {
        motech_pack_cues_free(&table);
    }
    return status;
}

void motech_pack_cues_free(MoTechCueTable *table) {
    free(table->owners);
    free(table->rows);
    *table = (MoTechCueTable){0};
}

const MoTechCueOwner *motech_pack_cues_owner(const MoTechCueTable *table, uint32_t kind,
                                             const char *id) {
    const size_t at = find_owner(table, kind, id);
    if (at == NOWHERE || table->owners[at].hidden) {
        return nullptr;
    }
    return &table->owners[at];
}

const char *motech_pack_cues_fault(const MoTechCueTable *table, uint32_t kind, const char *id) {
    const size_t at = find_owner(table, kind, id);
    return at != NOWHERE && table->owners[at].hidden ? table->owners[at].fault.text : nullptr;
}

size_t motech_pack_cues_next(const MoTechCueTable *table, const MoTechCueOwner *owner, uint32_t cue,
                             size_t from) {
    const size_t index = (size_t)(owner - table->owners);
    for (size_t at = from; at < table->row_count; at++) {
        if (table->rows[at].owner == index && table->rows[at].cue == cue) {
            return at;
        }
    }
    return table->row_count;
}
