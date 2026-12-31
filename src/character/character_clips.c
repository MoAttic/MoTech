/* The reader of motech.clips/1 and of its track file. */
#include "motech/character_rig.h"

#include <stdlib.h>
#include <string.h>

#include "physics_math.h"
#include "record.h"

/** The layout of a track file: the magic, a version, the joints and the clips, then the keys. Each
 * number has four bytes, the lowest first. */
enum : uint32_t {
    WORD_BYTES = 4,
    BYTE_BITS = 8,
    TRACKS_VERSION = 1,
    HEADER_BYTES = 4 * WORD_BYTES,
    KEY_BYTES = MOTECH_CLIP_KEY_FLOATS * WORD_BYTES
};
static const char kMagic[] = "MTCL";
static const char kSchema[] = "motech.clips/1";
static const char kTracks[] = "tracks";
static const char kClips[] = "clips";
/* The largest whole number that a JSON number holds without a loss. */
static constexpr double WHOLE_MOST = 0x1p53;

/** A clip as the file has it. */
typedef struct ClipRow {
    MoTechClip clip;
    int32_t source_clip;
    int32_t frames;
    int64_t offset;
} ClipRow;

/** Reads a place in the track file into an int64_t. */
static bool read_offset(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                        void *place) {
    return motech_json_whole_in(json, node, field->range, place);
}

/** The members of a clip. The offset stands last, since its fault has words of its own. */
enum : size_t {
    CLIP_NAME,
    CLIP_RATE,
    CLIP_LOOP,
    CLIP_SOURCE,
    CLIP_FRAMES,
    CLIP_OFFSET,
    CLIP_MEMBERS
};
static const MoTechRecordField CLIP_FIELDS[] = {
    [CLIP_NAME] = {.name = "name",
                   .read = motech_record_text,
                   .at = offsetof(ClipRow, clip.name),
                   .cap = MOTECH_RIG_NAME_MAX},
    [CLIP_RATE] = {.name = "rate",
                   .read = motech_record_number,
                   .at = offsetof(ClipRow, clip.rate),
                   .range = {1.0, 240.0}},
    [CLIP_LOOP] = {.name = "loop", .read = motech_record_truth, .at = offsetof(ClipRow, clip.loop)},
    [CLIP_SOURCE] = {.name = "source_clip",
                     .read = motech_record_whole,
                     .at = offsetof(ClipRow, source_clip),
                     .range = {0.0, INT32_MAX}},
    [CLIP_FRAMES] = {.name = "frames",
                     .read = motech_record_whole,
                     .at = offsetof(ClipRow, frames),
                     .range = {1.0, INT32_MAX}},
    [CLIP_OFFSET] = {.name = "offset",
                     .read = read_offset,
                     .at = offsetof(ClipRow, offset),
                     .range = {HEADER_BYTES, WHOLE_MOST}},
};
static const MoTechRecord CLIP = {CLIP_FIELDS, CLIP_MEMBERS};

/** The head of a clip document, which counts the joints of its rig. */
typedef struct Head {
    int32_t joints;
} Head;
static const MoTechRecordField HEAD_FIELDS[] = {
    {.name = "schema"},
    {.name = kTracks},
    {.name = "joints",
     .read = motech_record_whole,
     .at = offsetof(Head, joints),
     .range = {0.0, INT32_MAX}},
    {.name = kClips},
};
static const MoTechRecord HEAD = {HEAD_FIELDS, 4};

/** The two files, the clips that are made from them and who hears of a fault. */
typedef struct Reader {
    const MoTechJson *json;
    const uint8_t *tracks;
    size_t size;
    MoTechClips clips;
    size_t *offsets; /* where the keys of each clip start in the tracks */
    MoTechPackFault *fault;
} Reader;

/** Reads a number of the track file. */
static uint32_t word_at(const uint8_t *bytes) {
    uint32_t word = 0;
    for (uint32_t i = 0; i < WORD_BYTES; i++) {
        word |= (uint32_t)bytes[i] << (i * BYTE_BITS);
    }
    return word;
}

/** Tells whether the track file is of this version and has these joints and clips. */
static bool tracks_agree(const Reader *r, uint32_t clips) {
    if (r->size < HEADER_BYTES || memcmp(r->tracks, kMagic, WORD_BYTES) != 0) {
        return false;
    }
    const size_t wanted[] = {TRACKS_VERSION, r->clips.joint_count, clips};
    bool same = true;
    for (size_t i = 0; i < sizeof wanted / sizeof wanted[0]; i++) {
        same = same && word_at(r->tracks + (i + 1) * WORD_BYTES) == wanted[i];
    }
    return same;
}

/** Reads the next clip, all but its keys. No clip before it has its name. */
static bool read_clip(Reader *r, uint32_t node) {
    ClipRow row = {0};
    const size_t index = r->clips.clip_count;
    const size_t bad = motech_record_fill(r->json, node, &CLIP, &row);
    if (bad == CLIP_NAME || !motech_record_holds(r->json, node, &CLIP, 0)) {
        return motech_pack_refuse(r->fault, "clip %zu is malformed", index);
    }
    if (motech_clips_find(&r->clips, row.clip.name) != nullptr) {
        return motech_pack_refuse(r->fault, "clip %s stands twice", row.clip.name);
    }
    if (bad < CLIP_OFFSET) {
        return motech_pack_refuse(r->fault, "clip %s is malformed", row.clip.name);
    }
    if (bad == CLIP_OFFSET || (uint64_t)row.offset > r->size) {
        return motech_pack_refuse(r->fault, "clip %s starts outside the file", row.clip.name);
    }
    const size_t offset = (size_t)row.offset;
    row.clip.frames = (uint32_t)row.frames;
    if (row.clip.frames > (r->size - offset) / (r->clips.joint_count * KEY_BYTES)) {
        return motech_pack_refuse(r->fault, "clip %s has keys past the file", row.clip.name);
    }
    r->offsets[index] = offset;
    r->clips.clip_count = index + 1;
    r->clips.clips[index] = row.clip;
    return true;
}

/** Copies one key. Its place is finite and its turn has unit length. */
static bool copy_key(const uint8_t *from, float *to) {
    enum { X, Y, Z, TURN_X, TURN_Y, TURN_Z, TURN_W };
    for (size_t i = 0; i < MOTECH_CLIP_KEY_FLOATS; i++) {
        const uint32_t word = word_at(from + i * WORD_BYTES);
        memcpy(&to[i], &word, sizeof word);
    }
    return finite3(motech_vec3(to[X], to[Y], to[Z])) &&
           motech_json_unit(motech_quat(to[TURN_X], to[TURN_Y], to[TURN_Z], to[TURN_W]));
}

/** Copies the keys of every clip into one block that the clips then own. */
static int read_keys(Reader *r) {
    MoTechClips *clips = &r->clips;
    size_t total = 0;
    for (size_t c = 0; c < clips->clip_count; c++) {
        total += clips->clips[c].frames * clips->joint_count;
    }
    if (total == 0) {
        (void)motech_pack_refuse(r->fault, "its clips have no keys");
        return MOTECH_ERR_FORMAT;
    }
    clips->keys = calloc(total, KEY_BYTES);
    if (clips->keys == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    float *to = clips->keys;
    for (size_t c = 0; c < clips->clip_count; c++) {
        MoTechClip *clip = &clips->clips[c];
        const uint8_t *from = r->tracks + r->offsets[c];
        clip->keys = to;
        for (size_t k = 0; k < clip->frames * clips->joint_count; k++) {
            if (!copy_key(from, to)) {
                (void)motech_pack_refuse(r->fault, "a key of %s has a turn off unit length",
                                         clip->name);
                return MOTECH_ERR_FORMAT;
            }
            from += KEY_BYTES;
            to += MOTECH_CLIP_KEY_FLOATS;
        }
    }
    return MOTECH_OK;
}

/** Tells whether the document has its members and as many joints as the rig. */
static bool read_head(const Reader *r) {
    Head head = {0};
    if (!motech_record_read(r->json, 0, &HEAD, &head)) {
        return motech_pack_refuse(r->fault, "not a %s document with its members and no other",
                                  kSchema);
    }
    return (size_t)head.joints == r->clips.joint_count ||
           motech_pack_refuse(r->fault, "%d joints where the rig has %zu", (int)head.joints,
                              r->clips.joint_count);
}

/** Reads the document and then the keys that it names. */
static int read_clips(Reader *r) {
    if (!read_head(r)) {
        return MOTECH_ERR_FORMAT;
    }
    const uint32_t list = motech_json_member(r->json, 0, kClips);
    const uint32_t count = motech_json_count(r->json, list);
    const bool counted = count > 0 && count <= MOTECH_CLIPS_MAX && r->clips.joint_count > 0;
    if (!counted || !tracks_agree(r, count)) {
        (void)motech_pack_refuse(
            r->fault, "its track file is no MTCL version 1 file of these joints and clips");
        return MOTECH_ERR_FORMAT;
    }
    r->clips.clips = calloc(count, sizeof *r->clips.clips);
    r->offsets = calloc(count, sizeof *r->offsets);
    if (r->clips.clips == nullptr || r->offsets == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (!read_clip(r, motech_json_item(r->json, list, i))) {
            return MOTECH_ERR_FORMAT;
        }
    }
    return read_keys(r);
}

int motech_clips_read(const MoTechClipFiles *files, const MoTechRig *rig, MoTechClips *out,
                      MoTechPackFault *fault) {
    if (files == nullptr || rig == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (files->document == nullptr || files->tracks == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    int status =
        motech_json_open_told(files->document, files->document_size, kSchema, fault, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    Reader reader = {.json = &file.json,
                     .tracks = files->tracks,
                     .size = files->tracks_size,
                     .clips = {.joint_count = rig->joint_count},
                     .fault = fault};
    status = read_clips(&reader);
    free(reader.offsets);
    motech_json_close(&file);
    if (status == MOTECH_OK) {
        *out = reader.clips;
    } else {
        motech_clips_free(&reader.clips);
    }
    return status;
}

int motech_clips_tracks(const void *document, size_t size, char *path, size_t cap) {
    if (document == nullptr || path == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    const int status = motech_json_open(document, size, kSchema, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    const uint32_t tracks = motech_json_member(&file.json, 0, kTracks);
    const bool named = motech_json_text(&file.json, tracks, path, cap);
    motech_json_close(&file);
    return named ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

void motech_clips_free(MoTechClips *clips) {
    free(clips->clips);
    free(clips->keys);
    *clips = (MoTechClips){0};
}

const MoTechClip *motech_clips_find(const MoTechClips *clips, const char *name) {
    for (size_t i = 0; i < clips->clip_count; i++) {
        if (strcmp(clips->clips[i].name, name) == 0) {
            return &clips->clips[i];
        }
    }
    return nullptr;
}
