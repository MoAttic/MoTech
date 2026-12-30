#include "motech/character_rig.h"

#include "check.h"

/* A made up body of two joints with every tag on the head. */
#define AT "\"position\":[0,1,0],\"rotation\":[0,0,0,1]"
#define JOINTS                                                                                     \
    "\"joints\":[{\"name\":\"hips\",\"parent\":-1," AT "},"                                        \
    "{\"name\":\"top\",\"parent\":0," AT "}]"
#define TAG(name) "{\"tag\":\"" name "\",\"joint\":\"top\"," AT "}"
#define FOUR_TAGS TAG("tag_muzzle") "," TAG("tag_head") "," TAG("tag_chest") "," TAG("tag_flag")
#define TAGS "\"tags\":[" TAG("tag_weapon") "," FOUR_TAGS "]"
#define HALVES "\"upper\":[\"top\"],\"lower\":[\"hips\"]"
#define RIG "{\"schema\":\"motech.rig/1\"," JOINTS "," TAGS "," HALVES "}"

/* Two clips over two joints: a named one of two frames and a numbered one of one frame. */
#define ROW(name, frames, offset)                                                                  \
    "{\"name\":\"" name "\",\"source_clip\":3,\"frames\":" frames ",\"rate\":30,\"loop\":true,"    \
    "\"offset\":" offset "}"
#define CLIPS_OF(joints, rows)                                                                     \
    "{\"schema\":\"motech.clips/1\",\"tracks\":\"data/fixture/a/clips.bin\",\"joints\":" joints    \
    ",\"clips\":[" rows "]}"
#define CLIPS CLIPS_OF("2", ROW("run", "2", "16") "," ROW("move-0012", "1", "128"))

enum { JOINT_COUNT = 2, KEYS = 6, HEAD_WORDS = 4, FLOATS = KEYS * 7 };

/* A track file in memory: MTCL, version 1, the joints, the clips and the keys. */
typedef struct {
    uint32_t head[HEAD_WORDS];
    float keys[FLOATS];
} Tracks;

static Tracks made_tracks(void) {
    Tracks tracks = {.head = {0, 1, JOINT_COUNT, 2}};
    memcpy(&tracks.head[0], "MTCL", 4);
    for (size_t k = 0; k < KEYS; k++) {
        tracks.keys[k * 7] = (float)k;
        tracks.keys[k * 7 + 6] = 1.0f;
    }
    return tracks;
}

/* What the last read said, emptied before each one. */
static MoTechPackFault told;

static int read_rig(const char *text, MoTechRig *out) {
    told = (MoTechPackFault){0};
    return motech_rig_read(text, strlen(text), out, &told);
}

static int read_clips(const char *text, const Tracks *tracks, size_t size, const MoTechRig *rig,
                      MoTechClips *out) {
    const MoTechClipFiles files = {text, strlen(text), tracks, size};
    told = (MoTechPackFault){0};
    return motech_clips_read(&files, rig, out, &told);
}

static void test_rig(void) {
    MoTechRig rig = {0};
    CHECK_EQ(read_rig(RIG, &rig), MOTECH_OK);
    CHECK_EQ(rig.joint_count, 2u);
    CHECK_EQ(motech_rig_joint(&rig, "top"), 1);
    CHECK_EQ(motech_rig_joint(&rig, "tail"), -1);
    CHECK_EQ(rig.joints[1].parent, 0);
    CHECK(rig.joints[1].half_upper);
    CHECK(!rig.joints[0].half_upper);
    CHECK_EQ(rig.tags[MOTECH_TAG_WEAPON].joint, 1u);
    CHECK(rig.tags[MOTECH_TAG_FLAG].position.y == 1.0f);
    motech_rig_free(&rig);
    CHECK_EQ(rig.joint_count, 0u);
    motech_rig_free(&rig);
}

static void test_rig_refusals(void) {
#define DOC(joints, tags, halves) "{\"schema\":\"motech.rig/1\"," joints "," tags "," halves "}"
    static const char *const bad[] = {
        DOC("\"joints\":[]", TAGS, HALVES),
        DOC("\"joints\":[{\"name\":\"top\",\"parent\":0," AT "}]", TAGS,
            "\"upper\":[],\"lower\":[]"),
        DOC("\"joints\":[{\"name\":\"top\",\"parent\":-1," AT "},{\"name\":\"top\",\"parent\":0," AT
            "}]",
            TAGS, "\"upper\":[],\"lower\":[]"),
        DOC(JOINTS, "\"tags\":[" FOUR_TAGS "]", HALVES),
        DOC(JOINTS, "\"tags\":[" TAG("tag_head") "," FOUR_TAGS "]", HALVES),
        DOC(JOINTS, "\"tags\":[" TAG("tag_tail") "," FOUR_TAGS "]", HALVES),
        DOC(JOINTS, TAGS, "\"upper\":[\"tail\"],\"lower\":[]"),
        DOC(JOINTS, TAGS, "\"upper\":[]"),
        DOC("\"joints\":[{\"name\":\"top\",\"parent\":-1,\"position\":[0,0,0],"
            "\"rotation\":[0,0,0,0.5]}]",
            TAGS, "\"upper\":[],\"lower\":[]"),
        "{\"schema\":\"motech.rig/1\"}",
    };
    static const char *const why[] = {
        "needs 1 to 256 joints",
        "joint top comes before its parent",
        "top stands twice",
        "tag_weapon is missing",
        "tag_head stands twice",
        "a tag is malformed or none of the five",
        "upper names no joint at 0",
        "not a motech.rig/1 document with its members and no other",
        "joint top has no place or no turn of unit length",
        "not a motech.rig/1 document with its members and no other",
    };
    static_assert(sizeof why == sizeof bad);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        MoTechRig rig = {.joint_count = 0};
        CHECK_EQ(read_rig(bad[i], &rig), MOTECH_ERR_FORMAT);
        CHECK_STR(told.text, why[i]);
        CHECK(rig.joints == nullptr);
    }
    MoTechRig rig = {0};
    CHECK_EQ(read_rig("{\"schema\":\"motech.rig/2\"}", &rig), MOTECH_ERR_VERSION);
    CHECK_STR(told.text, "is motech.rig/2 and the game reads motech.rig/1, install the pack again");
    CHECK_EQ(read_rig("{", &rig), MOTECH_ERR_FORMAT);
    CHECK_STR(told.text, why[7]);
    CHECK_EQ(motech_rig_read(bad[1], strlen(bad[1]), &rig, nullptr), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_rig_read(nullptr, 0, &rig, nullptr), MOTECH_ERR_INVALID);
}

static void test_clips(void) {
    MoTechRig rig = {0};
    MoTechClips clips = {0};
    const Tracks tracks = made_tracks();
    CHECK_EQ(read_rig(RIG, &rig), MOTECH_OK);
    CHECK_EQ(read_clips(CLIPS, &tracks, sizeof tracks, &rig, &clips), MOTECH_OK);
    CHECK_EQ(clips.clip_count, 2u);
    const MoTechClip *run = motech_clips_find(&clips, "run");
    const MoTechClip *ride = motech_clips_find(&clips, "move-0012");
    CHECK(run != nullptr && ride != nullptr);
    if (run != nullptr && ride != nullptr) {
        CHECK_EQ(run->frames, 2u);
        CHECK(run->loop);
        CHECK(run->keys[(size_t)3 * 7] == 3.0f);
        CHECK(ride->keys[7] == 5.0f);
    }
    CHECK(motech_clips_find(&clips, "swim") == nullptr);
    char path[64];
    CHECK_EQ(motech_clips_tracks(CLIPS, strlen(CLIPS), path, sizeof path), MOTECH_OK);
    CHECK_STR(path, "data/fixture/a/clips.bin");
    CHECK_EQ(motech_clips_tracks(CLIPS, strlen(CLIPS), path, 4), MOTECH_ERR_FORMAT);
    motech_clips_free(&clips);
    motech_clips_free(&clips);
    motech_rig_free(&rig);
}

static void test_clip_refusals(void) {
    static const char *const bad[] = {
        CLIPS_OF("3", ROW("run", "1", "16") "," ROW("move-0012", "1", "128")),
        CLIPS_OF("2", ROW("run", "1", "16")),
        CLIPS_OF("2", ROW("run", "1", "16") "," ROW("run", "1", "16")),
        CLIPS_OF("2", ROW("run", "1", "16") "," ROW("walk", "2", "128")),
        CLIPS_OF("2", ROW("run", "1", "16") "," ROW("walk", "1", "8")),
        CLIPS_OF("2", ROW("run", "1", "16") "," ROW("walk", "0", "16")),
        CLIPS_OF("2", ROW("run", "1", "16") "," ROW("walk", "1.5", "16")),
        CLIPS_OF("2", ROW("run", "1", "16") "," ROW("walk", "1", "99999")),
    };
    static const char *const why[] = {
        "3 joints where the rig has 2",
        "its track file is no MTCL version 1 file of these joints and clips",
        "clip run stands twice",
        "clip walk has keys past the file",
        "clip walk starts outside the file",
        "clip walk is malformed",
        "clip walk is malformed",
        "clip walk starts outside the file",
    };
    static_assert(sizeof why == sizeof bad);
    MoTechRig rig = {0};
    MoTechClips clips = {0};
    Tracks tracks = made_tracks();
    CHECK_EQ(read_rig(RIG, &rig), MOTECH_OK);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(read_clips(bad[i], &tracks, sizeof tracks, &rig, &clips), MOTECH_ERR_FORMAT);
        CHECK_STR(told.text, why[i]);
        CHECK(clips.clips == nullptr);
    }
    CHECK_EQ(read_clips(CLIPS, &tracks, 8, &rig, &clips), MOTECH_ERR_FORMAT);
    tracks.keys[6] = 0.5f;
    CHECK_EQ(read_clips(CLIPS, &tracks, sizeof tracks, &rig, &clips), MOTECH_ERR_FORMAT);
    CHECK_STR(told.text, "a key of run has a turn off unit length");
    tracks = made_tracks();
    tracks.keys[0] = NAN;
    CHECK_EQ(read_clips(CLIPS, &tracks, sizeof tracks, &rig, &clips), MOTECH_ERR_FORMAT);
    tracks = made_tracks();
    tracks.head[1] = 2;
    CHECK_EQ(read_clips(CLIPS, &tracks, sizeof tracks, &rig, &clips), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_clips_read(nullptr, &rig, &clips, nullptr), MOTECH_ERR_INVALID);
    motech_rig_free(&rig);
}

int main(void) {
    test_begin();
    test_rig();
    test_rig_refusals();
    test_clips();
    test_clip_refusals();
    return test_finish();
}
