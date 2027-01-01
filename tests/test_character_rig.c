#include "motech/character_rig.h"

#include "check.h"
#include "fortified_memchr.h"

/* A made up body of two joints with two sockets and two masks, named as a game would. */
#define AT "\"position\":[0,1,0],\"rotation\":[0,0,0,1]"
#define JOINTS                                                                                     \
    "\"joints\":[{\"name\":\"hips\",\"parent\":-1," AT "},"                                        \
    "{\"name\":\"top\",\"parent\":0," AT "}]"
#define SOCKET(name, joint) "{\"name\":\"" name "\",\"joint\":\"" joint "\"," AT "}"
#define SOCKETS "\"sockets\":[" SOCKET("flag", "top") "," SOCKET("seat", "hips") "]"
#define MASK(name, joints) "{\"name\":\"" name "\",\"joints\":[" joints "]}"
#define MASKS "\"masks\":[" MASK("legs", "\"hips\"") "," MASK("all", "\"hips\",\"top\"") "]"
#define DOC(joints, sockets, masks) "{\"schema\":\"motech.rig/1\"," joints "," sockets "," masks "}"
#define RIG DOC(JOINTS, SOCKETS, MASKS)

static const char *const SOCKET_NAMES[] = {"seat", "flag"};
static const char *const MASK_NAMES[] = {"all", "legs"};
static const MoTechRigNames NAMES = {SOCKET_NAMES, 2, MASK_NAMES, 2};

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

static int read_named(const char *text, const MoTechRigNames *names, MoTechRig *out) {
    told = (MoTechPackFault){0};
    return motech_rig_read(text, strlen(text), names, out, &told);
}

static int read_rig(const char *text, MoTechRig *out) {
    return read_named(text, &NAMES, out);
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
    /* The sockets and the bits follow the order of the asked names, not that of the file. */
    CHECK_EQ(rig.socket_count, 2u);
    CHECK_EQ(rig.sockets[0].joint, 0u);
    CHECK_EQ(rig.sockets[1].joint, 1u);
    CHECK(rig.sockets[1].position.y == 1.0f);
    CHECK_EQ(rig.joints[0].masks, 3u);
    CHECK_EQ(rig.joints[1].masks, 1u);
    motech_rig_free(&rig);
    CHECK_EQ(rig.joint_count, 0u);
    motech_rig_free(&rig);
}

static void test_turret_without_halves(void) {
    static const char *const sockets[] = {"turret", "barrel"};
    static const MoTechRigNames names = {sockets, 2, nullptr, 0};
    static const char text[] =
        DOC(JOINTS, "\"sockets\":[" SOCKET("turret", "hips") "," SOCKET("barrel", "top") "]",
            "\"masks\":[]");
    MoTechRig rig = {0};
    CHECK_EQ(read_named(text, &names, &rig), MOTECH_OK);
    CHECK_EQ(rig.socket_count, 2u);
    CHECK_EQ(rig.sockets[1].joint, 1u);
    CHECK_EQ(rig.joints[1].masks, 0u);
    motech_rig_free(&rig);
}

static void test_missing_name_is_told(void) {
    static const char *const sockets[] = {"seat", "flag", "barrel"};
    static const char *const masks[] = {"all", "legs", "neck"};
    const MoTechRigNames socket_more = {sockets, 3, MASK_NAMES, 2};
    const MoTechRigNames mask_more = {SOCKET_NAMES, 2, masks, 3};
    MoTechRig rig = {0};
    CHECK_EQ(read_named(RIG, &socket_more, &rig), MOTECH_ERR_FORMAT);
    CHECK_STR(told.text, "socket barrel is missing");
    CHECK_EQ(read_named(RIG, &mask_more, &rig), MOTECH_ERR_FORMAT);
    CHECK_STR(told.text, "mask neck is missing");
    CHECK(rig.joints == nullptr);
}

static void test_bad_names_are_invalid(void) {
    static const char *const twice[] = {"seat", "seat"};
    static const char *const empty[] = {""};
    static const char *const none[] = {nullptr};
    static const char *const longer[] = {
        "a0123456789012345678901234567890123456789012345678901234567890123"};
    const MoTechRigNames bad[] = {
        {twice, 2, nullptr, 0},
        {nullptr, 0, twice, 2},
        {empty, 1, nullptr, 0},
        {none, 1, nullptr, 0},
        {longer, 1, nullptr, 0},
        {nullptr, 1, nullptr, 0},
        {SOCKET_NAMES, MOTECH_RIG_SOCKETS_MAX + 1, nullptr, 0},
        {nullptr, 0, MASK_NAMES, MOTECH_RIG_MASKS_MAX + 1},
    };
    MoTechRig rig = {0};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(read_named(RIG, &bad[i], &rig), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(read_named(RIG, nullptr, &rig), MOTECH_ERR_INVALID);
}

/* Each object ends at the NUL, far below the cap, so a read of the whole cap runs past it. */
static void test_names_in_buffers_of_their_own_size(void) {
    const char seat[5] = "seat";
    char *flag = malloc(sizeof "flag");
    CHECK(flag != nullptr);
    if (flag == nullptr) {
        return;
    }
    memcpy(flag, "flag", sizeof "flag");
    const char *const sockets[] = {seat, flag};
    const MoTechRigNames names = {sockets, 2, MASK_NAMES, 2};
    MoTechRig rig = {0};
    test_bound(seat, sizeof seat);
    test_bound(flag, sizeof "flag");
    CHECK_EQ(read_named(RIG, &names, &rig), MOTECH_OK);
    test_unbound();
    CHECK_EQ(rig.socket_count, 2u);
    motech_rig_free(&rig);
    free(flag);
}

static void test_rig_refusals(void) {
    static const char *const bad[] = {
        DOC("\"joints\":[]", SOCKETS, MASKS),
        DOC("\"joints\":[{\"name\":\"top\",\"parent\":0," AT "}]", SOCKETS, MASKS),
        DOC("\"joints\":[{\"name\":\"top\",\"parent\":-1," AT "},{\"name\":\"top\",\"parent\":0," AT
            "}]",
            SOCKETS, MASKS),
        DOC(JOINTS, "\"sockets\":[" SOCKET("flag", "top") "]", MASKS),
        DOC(JOINTS, "\"sockets\":[" SOCKET("flag", "top") "," SOCKET("flag", "top") "]", MASKS),
        DOC(JOINTS, "\"sockets\":[" SOCKET("tail", "top") "]", MASKS),
        DOC(JOINTS, "\"sockets\":[" SOCKET("flag", "tail") "]", MASKS),
        DOC(JOINTS, SOCKETS, "\"masks\":[" MASK("all", "\"tail\"") "]"),
        DOC(JOINTS, SOCKETS, "\"masks\":{}"),
        DOC(JOINTS, SOCKETS, "\"masks\":[{\"name\":\"all\",\"joints\":7}]"),
        DOC(JOINTS, "\"sockets\":[7]", MASKS),
        DOC("\"joints\":[{\"name\":\"top\",\"parent\":-1,\"position\":[0,0,0],"
            "\"rotation\":[0,0,0,0.5]}]",
            SOCKETS, MASKS),
        /* The members of the old form are refused. */
        "{\"schema\":\"motech.rig/1\"," JOINTS ",\"tags\":[],\"upper\":[],\"lower\":[]}",
    };
    static const char *const why[] = {
        "needs 1 to 256 joints",
        "joint top comes before its parent",
        "top stands twice",
        "socket seat is missing",
        "flag stands twice",
        "socket tail is none the game asks for",
        "socket flag names no joint or its place is malformed",
        "mask all names no joint at 0",
        "masks is no list",
        "mask all is malformed",
        "a socket is malformed",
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
    CHECK_STR(told.text, why[12]);
    CHECK_EQ(motech_rig_read(bad[1], strlen(bad[1]), &NAMES, &rig, nullptr), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_rig_read(nullptr, 0, &NAMES, &rig, nullptr), MOTECH_ERR_INVALID);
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
    test_turret_without_halves();
    test_missing_name_is_told();
    test_bad_names_are_invalid();
    test_names_in_buffers_of_their_own_size();
    test_rig_refusals();
    test_clips();
    test_clip_refusals();
    return test_finish();
}
