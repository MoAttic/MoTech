#include "motech/character_doll.h"

#include "check.h"

/* A made up rig whose names say nothing about a body. */
static MoTechRigJoint JOINTS[] = {
    {.name = "a", .parent = -1}, {.name = "b", .parent = 0}, {.name = "c", .parent = 1}};
static const MoTechRig RIG = {.joints = JOINTS, .joint_count = 3};

#define BONE(joint, parent, anatomy)                                                               \
    "{\"bone\":\"" joint "\",\"parent\":" parent ",\"anatomy\":\"" anatomy                         \
    "\",\"mass\":2.5,\"strength\":0.5}"
#define DOLL(bones) "{\"schema\":\"motech.ragdoll/1\",\"joints\":[" bones "]}"
#define HIPS BONE("a", "-1", "root")

/* What the last read said, emptied before each one. */
static MoTechPackFault told;

static int read_text(const char *text, MoTechDoll *out) {
    told = (MoTechPackFault){0};
    return motech_doll_read(text, strlen(text), &RIG, out, &told);
}

static void test_reads_bones(void) {
    MoTechDoll doll = {0};
    CHECK_EQ(read_text(DOLL(HIPS "," BONE("c", "0", "hip") "," BONE("b", "1", "knee")), &doll),
             MOTECH_OK);
    CHECK_EQ(doll.bone_count, 3u);
    CHECK_EQ(doll.bones[0].anatomy, 0u);
    CHECK_EQ(doll.bones[0].parent, -1);
    CHECK_EQ(doll.bones[1].joint, 2u);
    CHECK_EQ(doll.bones[1].anatomy, (uint32_t)MOTECH_ANATOMY_HIP);
    CHECK_EQ(doll.bones[2].anatomy, (uint32_t)MOTECH_ANATOMY_KNEE);
    CHECK_EQ(doll.bones[2].parent, 1);
    CHECK(doll.bones[2].mass == 2.5f && doll.bones[2].strength == 0.5f);
}

static void test_refusals(void) {
    static const char *const bad[] = {
        DOLL(""),
        DOLL(BONE("a", "-1", "hip")),
        DOLL(BONE("d", "-1", "root")),
        DOLL(HIPS "," BONE("a", "0", "hip")),
        DOLL(HIPS "," BONE("b", "-1", "root")),
        DOLL(HIPS "," BONE("b", "-1", "hip")),
        DOLL(HIPS "," BONE("b", "0", "root")),
        DOLL(HIPS "," BONE("b", "1", "hip")),
        DOLL(HIPS "," BONE("b", "0", "wing")),
        DOLL("{\"bone\":\"a\",\"parent\":-1,\"anatomy\":\"root\",\"mass\":0,\"strength\":1}"),
        DOLL("{\"bone\":\"a\",\"parent\":-1,\"anatomy\":\"root\",\"mass\":1,\"strength\":2}"),
        DOLL("{\"bone\":\"a\",\"parent\":-1,\"anatomy\":\"root\",\"mass\":1}"),
        "{\"schema\":\"motech.ragdoll/1\"}",
        DOLL("{\"bone\":\"a\",\"parent\":-1,\"anatomy\":7,\"mass\":1,\"strength\":1}"),
        DOLL(BONE("a_bone_name_of_thirty_two_bytes_", "-1", "root")),
    };
    static const char *const why[] = {
        "needs 1 to 64 bones",
        "hip is no anatomy of bone a",
        "bone 0 is malformed or names no joint",
        "bone a stands twice",
        "the doll has two roots, b is the second",
        "the doll has two roots, b is the second",
        "root is no anatomy of bone b",
        "bone b comes before its parent",
        "wing is no anatomy of bone b",
        "bone 0 is malformed or names no joint",
        "bone 0 is malformed or names no joint",
        "bone 0 is malformed or names no joint",
        "not a motech.ragdoll/1 document with its members and no other",
        "bone a has no anatomy",
        "the bone name a_bone_name_of_thirty_two_bytes_ has 32 bytes or more",
    };
    static_assert(sizeof why == sizeof bad);
    MoTechDoll doll = {.bone_count = 9};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(read_text(bad[i], &doll), MOTECH_ERR_FORMAT);
        CHECK_STR(told.text, why[i]);
    }
    CHECK_EQ(read_text("{\"schema\":\"motech.ragdoll/2\"}", &doll), MOTECH_ERR_VERSION);
    CHECK_EQ(motech_doll_read(nullptr, 0, &RIG, &doll, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_doll_read("{}", 2, nullptr, &doll, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(doll.bone_count, 9u);
}

int main(void) {
    test_begin();
    test_reads_bones();
    test_refusals();
    return test_finish();
}
