/* The cues of every layer, their songs and the picks between them. */
#include "motech/music_catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json_place.h"

static const char kTracks[] = "tracks";
static const char kPick[] = "pick";
static const char kLoop[] = "loop";
static const char kTransition[] = "transition";
static const char kFade[] = "fade_ms";
static const char kGain[] = "gain";
static const char kFallback[] = "fallback";
static const char kLoopStart[] = "loop_start";
static const char kLoopEnd[] = "loop_end";
/* The words of the document, in the order of their enums. */
static const char *const kPicks[] = {"first", "random", "shuffle", "sequence"};
static const char *const kTransitions[] = {"crossfade", "after_fade_out"};
/* The endings of a file that takes the place of a song. The first one wins in one layer. */
static const char *const kDropIns[] = {".ogg", ".wav"};

constexpr size_t CUES_FIRST_CAP = 16;
constexpr size_t WORD_CAP = 16;
constexpr uint32_t MILLIS_PER_SECOND = 1000;
/* What a lookup gives for a name that is not there, and a cue that played nothing yet. */
constexpr size_t NOWHERE = SIZE_MAX;
constexpr uint32_t NEVER = UINT32_MAX;

/** One song of a cue and the file that plays for it. */
typedef struct Song {
    char path[MOTECH_MUSIC_PATH_MAX];
    size_t layer;
    bool replaced;
} Song;

/** A cue with its songs and the state of its pick. */
typedef struct Entry {
    MoTechMusicCue cue;
    Song *songs;     /* with room for one, also when the document lists none */
    uint32_t *order; /* of a shuffle */
    uint32_t next;   /* the place in the order or in the list */
    uint32_t last;   /* the song that a shuffle gave last */
    size_t fallback; /* the place of that cue, or NOWHERE */
} Entry;

/** Every cue once, in the order in which the names first came. */
struct MoTechMusicCatalog {
    Entry *entries;
    size_t count;
    size_t cap;
};

/** The document of one layer and the catalog that takes its cues. */
typedef struct Reader {
    const MoTechJson *json;
    MoTechMusicCatalog *catalog;
    MoTechPackFault *fault;
    const char *layer_name;
    size_t layer;
} Reader;

/** Frees what an entry owns. */
static void drop_entry(Entry *entry) {
    free(entry->songs);
    free(entry->order);
    *entry = (Entry){0};
}

void motech_music_catalog_destroy(MoTechMusicCatalog *catalog) {
    if (catalog == nullptr) {
        return;
    }
    for (size_t i = 0; i < catalog->count; i++) {
        drop_entry(&catalog->entries[i]);
    }
    free(catalog->entries);
    free(catalog);
}

/** Finds the place of a cue. */
static size_t find_entry(const MoTechMusicCatalog *catalog, const char *name) {
    for (size_t i = 0; i < catalog->count; i++) {
        if (strcmp(catalog->entries[i].cue.name, name) == 0) {
            return i;
        }
    }
    return NOWHERE;
}

/** Reads a member that is one of a few words. */
static bool read_word(const Reader *r, uint32_t node, const char *const *words, size_t count,
                      size_t *out) {
    char word[WORD_CAP];
    if (!motech_json_text(r->json, node, word, sizeof word)) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (strcmp(words[i], word) == 0) {
            *out = i;
            return true;
        }
    }
    return false;
}

/** Reads how a cue picks and how it takes over. Returns the member that is wrong, or nullptr. */
static const char *bad_rule(const Reader *r, uint32_t entry, MoTechMusicCue *cue) {
    size_t pick = 0;
    size_t transition = 0;
    int64_t fade = 0;
    const MoTechJsonRange fades = {0.0, MOTECH_MUSIC_FADE_MAX_MS};
    const MoTechJsonRange gains = {0.0, 1.0};
    if (!read_word(r, motech_json_member(r->json, entry, kPick), kPicks,
                   sizeof kPicks / sizeof kPicks[0], &pick)) {
        return kPick;
    }
    if (!read_word(r, motech_json_member(r->json, entry, kTransition), kTransitions,
                   sizeof kTransitions / sizeof kTransitions[0], &transition)) {
        return kTransition;
    }
    if (!motech_json_whole_in(r->json, motech_json_member(r->json, entry, kFade), fades, &fade)) {
        return kFade;
    }
    /* A level of 0 ends a song, so no cue may ask for it. */
    if (!motech_json_number_in(r->json, motech_json_member(r->json, entry, kGain), gains,
                               &cue->gain) ||
        cue->gain <= 0.0f) {
        return kGain;
    }
    cue->pick = (MoTechMusicPick)pick;
    cue->transition = (MoTechMusicTransition)transition;
    cue->fade_ms = (uint32_t)fade;
    return nullptr;
}

/** Reads a frame of the range, which may be left out. */
static bool read_frame(const Reader *r, uint32_t node, size_t *out) {
    int64_t frame = 0;
    if (node == MOTECH_JSON_NONE) {
        return true;
    }
    if (!motech_json_whole_in(r->json, node, (MoTechJsonRange){0.0, UINT32_MAX}, &frame)) {
        return false;
    }
    *out = (size_t)frame;
    return true;
}

/** Reads the loop and its range, which a stinger must not have. */
static const char *bad_loop(const Reader *r, uint32_t entry, MoTechMusicCue *cue) {
    const uint32_t start = motech_json_member(r->json, entry, kLoopStart);
    const uint32_t end = motech_json_member(r->json, entry, kLoopEnd);
    const bool ranged = start != MOTECH_JSON_NONE || end != MOTECH_JSON_NONE;
    if (!motech_json_bool(r->json, motech_json_member(r->json, entry, kLoop), &cue->loop)) {
        return kLoop;
    }
    if (!ranged) {
        return nullptr;
    }
    cue->range = (MoTechMusicLoop){.loop = true, .end = MOTECH_MUSIC_TO_END};
    if (!cue->loop || !read_frame(r, start, &cue->range.start)) {
        return kLoopStart;
    }
    const bool ended = read_frame(r, end, &cue->range.end) && cue->range.start < cue->range.end;
    return ended ? nullptr : kLoopEnd;
}

/** Reads the name of the fallback, which a cue with songs may leave out. */
static const char *bad_fallback(const Reader *r, uint32_t entry, MoTechMusicCue *cue) {
    const uint32_t node = motech_json_member(r->json, entry, kFallback);
    if (node == MOTECH_JSON_NONE) {
        return cue->track_count > 0 ? nullptr : kTracks;
    }
    const bool named = motech_json_text(r->json, node, cue->fallback, sizeof cue->fallback);
    return named && motech_music_cue_valid(cue->fallback) ? nullptr : kFallback;
}

/** Tells whether a pack path names a file that can be a song. */
static bool is_song(const char *path) {
    const MoTechAssetKind kind = motech_pack_classify(path);
    return kind == MOTECH_ASSET_MUSIC || kind == MOTECH_ASSET_SOUND;
}

/** Reads the paths of the songs. */
static const char *bad_tracks(const Reader *r, uint32_t list, Entry *entry) {
    for (uint32_t i = 0; i < entry->cue.track_count; i++) {
        char *path = entry->songs[i].path;
        const uint32_t node = motech_json_item(r->json, list, i);
        if (!motech_json_text(r->json, node, path, MOTECH_MUSIC_PATH_MAX) || !is_song(path)) {
            return kTracks;
        }
    }
    return nullptr;
}

/** Makes room for the songs of a cue and for a file that takes the place of them all. */
static int make_songs(const Reader *r, uint32_t list, Entry *entry) {
    const size_t count = motech_json_count(r->json, list);
    if (!motech_json_is(r->json, list, MOTECH_JSON_ARRAY) || count > MOTECH_MUSIC_TRACKS_MAX) {
        return MOTECH_ERR_FORMAT;
    }
    entry->cue.track_count = count;
    entry->songs = calloc(count + 1, sizeof *entry->songs);
    entry->order = calloc(count + 1, sizeof *entry->order);
    return entry->songs != nullptr && entry->order != nullptr ? MOTECH_OK : MOTECH_ERR_NOMEM;
}

/** Refuses a cue and names its layer, its name and the member that is wrong. */
static int refuse_cue(const Reader *r, const char *name, const char *member) {
    (void)motech_pack_refuse(r->fault, "layer %s, cue %s: %s is missing or wrong", r->layer_name,
                             name, member);
    return MOTECH_ERR_FORMAT;
}

/** Reads the members of a cue into an entry that has its name. */
static int read_members(const Reader *r, uint32_t node, Entry *entry) {
    static const char *const names[] = {kTracks, kPick,     kLoop,      kTransition, kFade,
                                        kGain,   kFallback, kLoopStart, kLoopEnd};
    static const MoTechJsonMembers members = {names, 9, 6};
    MoTechMusicCue *cue = &entry->cue;
    if (!motech_json_has_only(r->json, node, &members)) {
        return refuse_cue(r, cue->name, "a member");
    }
    const uint32_t list = motech_json_member(r->json, node, kTracks);
    const int status = make_songs(r, list, entry);
    if (status != MOTECH_OK) {
        return status == MOTECH_ERR_FORMAT ? refuse_cue(r, cue->name, kTracks) : status;
    }
    const char *bad = bad_tracks(r, list, entry);
    bad = bad != nullptr ? bad : bad_rule(r, node, cue);
    bad = bad != nullptr ? bad : bad_loop(r, node, cue);
    bad = bad != nullptr ? bad : bad_fallback(r, node, cue);
    return bad == nullptr ? MOTECH_OK : refuse_cue(r, cue->name, bad);
}

/** Makes room for one more cue. */
static int grow(MoTechMusicCatalog *catalog) {
    if (catalog->count < catalog->cap) {
        return MOTECH_OK;
    }
    if (catalog->count >= MOTECH_MUSIC_CUES_MAX) {
        return MOTECH_ERR_FULL;
    }
    const size_t cap = catalog->cap > 0 ? catalog->cap * 2 : CUES_FIRST_CAP;
    Entry *entries = realloc(catalog->entries, cap * sizeof *entries);
    if (entries == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    catalog->entries = entries;
    catalog->cap = cap;
    return MOTECH_OK;
}

/** Puts a cue into the catalog, in the place of the one of a lower layer. */
static int keep_entry(MoTechMusicCatalog *catalog, const Entry *entry) {
    const size_t at = find_entry(catalog, entry->cue.name);
    if (at != NOWHERE) {
        drop_entry(&catalog->entries[at]);
        catalog->entries[at] = *entry;
        return MOTECH_OK;
    }
    const int status = grow(catalog);
    if (status == MOTECH_OK) {
        catalog->entries[catalog->count] = *entry;
        catalog->count++;
    }
    return status;
}

/** Reads one cue from the node of its name and the node of its value. */
static int read_cue(const Reader *r, uint32_t name, uint32_t node) {
    Entry entry = {.last = NEVER, .fallback = NOWHERE};
    entry.cue.layer = r->layer;
    if (!motech_json_text(r->json, name, entry.cue.name, sizeof entry.cue.name) ||
        !motech_music_cue_valid(entry.cue.name)) {
        (void)motech_pack_refuse(r->fault, "layer %s: a cue has no lowercase name", r->layer_name);
        return MOTECH_ERR_FORMAT;
    }
    int status = read_members(r, node, &entry);
    if (status == MOTECH_OK) {
        status = keep_entry(r->catalog, &entry);
    }
    if (status != MOTECH_OK) {
        drop_entry(&entry);
    }
    return status;
}

/** Reads every cue of a document. */
static int read_cues(const Reader *r) {
    static const char *const names[] = {"schema", "cues"};
    static const MoTechJsonMembers members = {names, 2, 2};
    const uint32_t cues = motech_json_member(r->json, 0, "cues");
    if (!motech_json_has_only(r->json, 0, &members) ||
        !motech_json_is(r->json, cues, MOTECH_JSON_OBJECT)) {
        (void)motech_pack_refuse(r->fault, "layer %s: not the members of a %s document",
                                 r->layer_name, MOTECH_MUSIC_SCHEMA);
        return MOTECH_ERR_FORMAT;
    }
    uint32_t name = cues + 1;
    for (uint32_t i = 0; i < motech_json_count(r->json, cues); i++) {
        const int status = read_cue(r, name, name + 1);
        if (status != MOTECH_OK) {
            return status;
        }
        name = r->json->nodes[name + 1].next;
    }
    return MOTECH_OK;
}

/** Reads the document of one layer. */
static int read_layer(const MoTechVfs *vfs, size_t layer, MoTechMusicCatalog *catalog,
                      MoTechPackFault *fault) {
    void *data = nullptr;
    size_t size = 0;
    const char *layer_name = motech_vfs_layer_name(vfs, layer);
    int status = motech_vfs_read_layer(vfs, layer, MOTECH_MUSIC_FILE, &data, &size);
    if (status == MOTECH_ERR_NOT_FOUND) {
        return status;
    }
    if (status != MOTECH_OK) {
        (void)motech_pack_refuse(fault, "layer %s: cannot read %s", layer_name, MOTECH_MUSIC_FILE);
        return status;
    }
    MoTechJsonFile file;
    status = motech_json_open_told(data, size, MOTECH_MUSIC_SCHEMA, fault, &file);
    if (status == MOTECH_OK) {
        status = read_cues(&(Reader){.json = &file.json,
                                     .catalog = catalog,
                                     .fault = fault,
                                     .layer_name = layer_name,
                                     .layer = layer});
        motech_json_close(&file);
    }
    motech_vfs_free(data);
    return status;
}

/** Finds a file that takes the place of a song, in the highest layer over the floor. */
static bool find_drop_in(const MoTechVfs *vfs, const char *stem, size_t floor, Song *song) {
    bool found = false;
    for (size_t i = 0; i < sizeof kDropIns / sizeof kDropIns[0]; i++) {
        char path[MOTECH_MUSIC_PATH_MAX];
        size_t layer = 0;
        const int length = snprintf(path, sizeof path, "%s%s", stem, kDropIns[i]);
        const bool named = length > 0 && (size_t)length < sizeof path;
        if (!named || motech_vfs_resolve(vfs, path, nullptr, 0, &layer) != MOTECH_OK) {
            continue;
        }
        if (layer > floor) {
            memcpy(song->path, path, sizeof path);
            song->layer = layer;
            floor = layer;
            found = true;
        }
    }
    return found;
}

/** Finds the file of a listed song, or the one that takes its place. */
static bool settle_song(const MoTechVfs *vfs, size_t cue_layer, Song *song) {
    char stem[MOTECH_MUSIC_PATH_MAX];
    memcpy(stem, song->path, sizeof stem);
    char *ending = strrchr(stem, '.');
    if (ending != nullptr) {
        *ending = '\0';
    }
    size_t layer = cue_layer;
    const bool listed = motech_vfs_resolve(vfs, song->path, nullptr, 0, &layer) == MOTECH_OK;
    song->layer = layer;
    const bool dropped = find_drop_in(vfs, stem, layer, song);
    song->replaced = song->layer > cue_layer;
    return listed || dropped;
}

/** Tells whether a path is the stem with some ending. */
static bool has_stem(const char *path, const char *stem) {
    const size_t length = strlen(stem);
    return strncmp(path, stem, length) == 0 && strrchr(path, '.') == path + length;
}

/** Finds the files of a cue: one for all of its songs, or one for each. */
static bool settle_cue(const MoTechVfs *vfs, Entry *entry) {
    MoTechMusicCue *cue = &entry->cue;
    char stem[MOTECH_MUSIC_PATH_MAX];
    if (snprintf(stem, sizeof stem, "music/%s", cue->name) >= (int)sizeof stem) {
        return false;
    }
    bool listed = false;
    for (size_t i = 0; i < cue->track_count; i++) {
        listed = listed || has_stem(entry->songs[i].path, stem);
    }
    Song whole = {.replaced = true};
    if (!listed && find_drop_in(vfs, stem, cue->layer, &whole)) {
        entry->songs[0] = whole;
        cue->track_count = 1;
        return true;
    }
    size_t kept = 0;
    for (size_t i = 0; i < cue->track_count; i++) {
        if (settle_song(vfs, cue->layer, &entry->songs[i])) {
            entry->songs[kept] = entry->songs[i];
            entry->order[kept] = (uint32_t)kept;
            kept++;
        }
    }
    cue->track_count = kept;
    return true;
}

/** Finds the cue that each fallback names. */
static bool link_fallbacks(MoTechMusicCatalog *catalog, MoTechPackFault *fault) {
    for (size_t i = 0; i < catalog->count; i++) {
        Entry *entry = &catalog->entries[i];
        if (entry->cue.fallback[0] == '\0') {
            continue;
        }
        entry->fallback = find_entry(catalog, entry->cue.fallback);
        if (entry->fallback == NOWHERE) {
            return motech_pack_refuse(fault, "cue %s falls back to %s, which no layer has",
                                      entry->cue.name, entry->cue.fallback);
        }
    }
    return true;
}

/** Tells whether every chain of fallbacks ends. */
static bool chains_end(const MoTechMusicCatalog *catalog, MoTechPackFault *fault) {
    for (size_t i = 0; i < catalog->count; i++) {
        size_t at = i;
        for (size_t steps = 0; at != NOWHERE; steps++) {
            if (steps == catalog->count) {
                return motech_pack_refuse(fault, "cue %s falls back in a circle",
                                          catalog->entries[i].cue.name);
            }
            at = catalog->entries[at].fallback;
        }
    }
    return true;
}

/** Reads every layer, then finds the files and the fallbacks of all cues. */
static int fill_catalog(const MoTechVfs *vfs, MoTechMusicCatalog *catalog, MoTechPackFault *fault) {
    bool found = false;
    for (size_t i = 0; i < motech_vfs_layer_count(vfs); i++) {
        const int status = read_layer(vfs, i, catalog, fault);
        if (status != MOTECH_OK && status != MOTECH_ERR_NOT_FOUND) {
            return status;
        }
        found = found || status == MOTECH_OK;
    }
    if (!found) {
        (void)motech_pack_refuse(fault, "no layer has %s", MOTECH_MUSIC_FILE);
        return MOTECH_ERR_NOT_FOUND;
    }
    for (size_t i = 0; i < catalog->count; i++) {
        if (!settle_cue(vfs, &catalog->entries[i])) {
            return MOTECH_ERR_FORMAT;
        }
    }
    const bool linked = link_fallbacks(catalog, fault) && chains_end(catalog, fault);
    return linked ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

int motech_music_catalog_load(const MoTechVfs *vfs, MoTechMusicCatalog **out,
                              MoTechPackFault *fault) {
    if (vfs == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechMusicCatalog *catalog = calloc(1, sizeof *catalog);
    if (catalog == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    const int status = fill_catalog(vfs, catalog, fault);
    if (status == MOTECH_OK) {
        *out = catalog;
    } else {
        motech_music_catalog_destroy(catalog);
    }
    return status;
}

size_t motech_music_catalog_count(const MoTechMusicCatalog *catalog) {
    return catalog != nullptr ? catalog->count : 0;
}

const MoTechMusicCue *motech_music_catalog_at(const MoTechMusicCatalog *catalog, size_t index) {
    return index < motech_music_catalog_count(catalog) ? &catalog->entries[index].cue : nullptr;
}

const MoTechMusicCue *motech_music_catalog_find(const MoTechMusicCatalog *catalog,
                                                const char *name) {
    if (catalog == nullptr || name == nullptr) {
        return nullptr;
    }
    return motech_music_catalog_at(catalog, find_entry(catalog, name));
}

/** Goes from a cue along its fallbacks to one with a song. */
static size_t find_sounding(const MoTechMusicCatalog *catalog, const char *name) {
    size_t at = find_entry(catalog, name);
    while (at != NOWHERE && catalog->entries[at].cue.track_count == 0) {
        at = catalog->entries[at].fallback;
    }
    return at;
}

/** Swaps two places of an order. */
static void swap_places(uint32_t *order, uint32_t a, uint32_t b) {
    const uint32_t held = order[a];
    order[a] = order[b];
    order[b] = held;
}

/** Mixes the order of a shuffle and keeps the song that played last from coming first. */
static int shuffle(Entry *entry, uint32_t count, MoTechRng *rng) {
    uint32_t drawn = 0;
    for (uint32_t i = count - 1; i > 0; i--) {
        const int status = motech_rng_range_u32(rng, 0, i + 1, &drawn);
        if (status != MOTECH_OK) {
            return status;
        }
        swap_places(entry->order, i, drawn);
    }
    if (entry->order[0] != entry->last) {
        return MOTECH_OK;
    }
    const int status = motech_rng_range_u32(rng, 1, count, &drawn);
    if (status == MOTECH_OK) {
        swap_places(entry->order, 0, drawn);
    }
    return status;
}

/** Picks a song of a cue that has at least two, by its rule. */
static int pick_song(Entry *entry, MoTechRng *rng, uint32_t *out) {
    const uint32_t count = (uint32_t)entry->cue.track_count;
    if (entry->cue.pick == MOTECH_MUSIC_PICK_FIRST) {
        return MOTECH_OK;
    }
    if (entry->cue.pick == MOTECH_MUSIC_PICK_RANDOM) {
        return motech_rng_range_u32(rng, 0, count, out);
    }
    const bool shuffled = entry->cue.pick == MOTECH_MUSIC_PICK_SHUFFLE;
    if (shuffled && entry->next == 0) {
        const int status = shuffle(entry, count, rng);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    *out = entry->order[entry->next];
    entry->last = *out;
    entry->next = (entry->next + 1) % count;
    return MOTECH_OK;
}

/** Names a song of an entry. */
static MoTechMusicChoice choice_of(const Entry *entry, size_t song) {
    return (MoTechMusicChoice){.cue = &entry->cue,
                               .path = entry->songs[song].path,
                               .layer = entry->songs[song].layer,
                               .replaced = entry->songs[song].replaced};
}

int motech_music_catalog_pick(MoTechMusicCatalog *catalog, const char *name, MoTechRng *rng,
                              MoTechMusicChoice *out) {
    if (catalog == nullptr || name == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const size_t at = find_sounding(catalog, name);
    if (at == NOWHERE) {
        return MOTECH_ERR_NOT_FOUND;
    }
    Entry *entry = &catalog->entries[at];
    uint32_t song = 0;
    const int status = entry->cue.track_count > 1 ? pick_song(entry, rng, &song) : MOTECH_OK;
    if (status == MOTECH_OK) {
        *out = choice_of(entry, song);
    }
    return status;
}

int motech_music_catalog_recall(const MoTechMusicCatalog *catalog, const char *name,
                                const char *path, MoTechMusicChoice *out) {
    const bool asked = catalog != nullptr && name != nullptr;
    if (!asked || path == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const size_t at = find_sounding(catalog, name);
    for (size_t i = 0; at != NOWHERE && i < catalog->entries[at].cue.track_count; i++) {
        if (strcmp(catalog->entries[at].songs[i].path, path) == 0) {
            *out = choice_of(&catalog->entries[at], i);
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

int motech_music_choice_loop(const MoTechMusicChoice *choice, const MoTechMusicMeta *meta,
                             size_t frames, MoTechMusicLoop *out) {
    if (choice == nullptr || choice->cue == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (choice->cue->range.loop && !choice->replaced) {
        return motech_music_loop_settle(&choice->cue->range, frames, out);
    }
    return motech_music_meta_loop(meta, frames, choice->cue->loop, out);
}

/** Tells whether the transport plays this very track. */
static bool sounds_now(const MoTechMusic *music, const MoTechMusicTrack *track) {
    const MoTechMusicTrack *now = &music->current.track;
    const bool song = now->pcm == track->pcm && now->source == track->source;
    const bool range = now->loop_start == track->loop_start && now->loop_end == track->loop_end;
    return song && range;
}

int motech_music_choice_play(const MoTechMusicChoice *choice, MoTechMusic *music,
                             const MoTechMusicTrack *track) {
    const bool chosen = choice != nullptr && choice->cue != nullptr;
    if (!chosen || music == nullptr || track == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechMusicCue *cue = choice->cue;
    const bool same = sounds_now(music, track);
    const bool after = cue->transition == MOTECH_MUSIC_AFTER_FADE_OUT;
    const uint32_t fade = (uint32_t)((uint64_t)cue->fade_ms * music->rate / MILLIS_PER_SECOND);
    const int status =
        after ? motech_music_play_after(music, track, fade) : motech_music_play(music, track, fade);
    if (status != MOTECH_OK || same) {
        return status;
    }
    return motech_music_fade(music, cue->gain, fade);
}
