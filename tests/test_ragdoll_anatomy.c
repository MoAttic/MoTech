#include "check.h"
#include "motech/ragdoll_anatomy.h"

/*
 * Every joint of a body takes its axis from the trunk, counts its limits from the straight limb,
 * and is refused once any of them could bend it the wrong way. No physics engine runs here.
 */

constexpr float DEGREE = 0.01745329252f;
constexpr double CLOSE = 1.0e-4;
constexpr MoTechQuat LEVEL = {0, 0, 0, 1};
constexpr MoTechVec3 LEFT = {1, 0, 0};
constexpr MoTechVec3 UP = {0, 1, 0};
constexpr MoTechVec3 DOWN = {0, -1, 0};
constexpr MoTechVec3 FRONT = {0, 0, 1};
constexpr MoTechVec3 BACK = {0, 0, -1};

/* A person who faces +z, with its left at +x. The joints of one left limb below the hips. */
enum { ROOT, UPPER, LOWER, LIMB };

/* The turn by an angle around a unit axis. */
static MoTechQuat turn(MoTechVec3 axis, float degrees) {
    const float half = degrees * DEGREE / 2;
    const float s = sinf(half);
    return motech_quat(axis.x * s, axis.y * s, axis.z * s, cosf(half));
}

static void check_near(MoTechVec3 a, MoTechVec3 b) {
    CHECK_NEAR(motech_vec3_length(motech_vec3_sub(a, b)), 0.0, CLOSE);
}

static bool same_vec(MoTechVec3 a, MoTechVec3 b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

static bool same_pose(const MoTechPose *a, const MoTechPose *b) {
    const MoTechQuat p = a->rotation;
    const MoTechQuat q = b->rotation;
    const bool turned = p.x == q.x && p.y == q.y && p.z == q.z && p.w == q.w;
    return turned && same_vec(a->position, b->position);
}

static bool same_body(const MoTechBodyDesc *a, const MoTechBodyDesc *b) {
    const MoTechPose from = {a->position, a->rotation};
    const MoTechPose to = {b->position, b->rotation};
    const bool made = a->shape == b->shape && a->motion == b->motion && a->mesh == b->mesh;
    const bool met = a->group == b->group && a->mask == b->mask && a->fast == b->fast;
    const bool moves = same_vec(a->velocity, b->velocity) && same_vec(a->spin, b->spin);
    const bool touches = a->mass == b->mass && a->friction == b->friction && a->bounce == b->bounce;
    const bool slows = a->damping == b->damping && a->spin_damping == b->spin_damping;
    return made && met && moves && touches && slows && same_vec(a->size, b->size) &&
           same_pose(&from, &to);
}

/* Every member is the same. The bytes between two members have no meaning. */
static bool same_joint(const MoTechRagdollJoint *a, const MoTechRagdollJoint *b) {
    const bool named = a->bone == b->bone && a->parent == b->parent;
    const bool typed = a->kind == b->kind && a->anatomy == b->anatomy;
    const bool bends = a->bend_min == b->bend_min && a->bend_max == b->bend_max;
    const bool leans = a->side_min == b->side_min && a->side_max == b->side_max;
    const bool turns = a->twist == b->twist && a->friction_torque == b->friction_torque;
    return named && typed && bends && leans && turns && same_vec(a->bend, b->bend) &&
           same_body(&a->body, &b->body) && same_pose(&a->parent_frame, &b->parent_frame) &&
           same_pose(&a->child_frame, &b->child_frame);
}

/* Binds a joint at a pivot whose bone points along `bone`, hanging on a bone along `above`. */
static int bind_from(uint32_t anatomy, MoTechVec3 above, MoTechVec3 bone,
                     MoTechRagdollJoint *joint) {
    const MoTechTrunk trunk = {LEFT, UP, FRONT};
    MoTechJointPlace place = {.anatomy = anatomy,
                              .parent = {motech_vec3_scale(above, -0.5f), LEVEL},
                              .child = {motech_vec3_scale(bone, 0.5f), LEVEL},
                              .bone = bone};
    const int rc = motech_joint_stance(&trunk, above, &place);
    return rc == MOTECH_OK ? motech_joint_bind(&place, joint) : rc;
}

/* A left arm or leg that hangs straight. */
static void make_limb(MoTechRagdollJoint limb[LIMB], bool arm) {
    memset(limb, 0, LIMB * sizeof(*limb));
    limb[ROOT].parent = -1;
    limb[UPPER].parent = ROOT;
    limb[LOWER].parent = UPPER;
    const uint32_t upper = arm ? MOTECH_ANATOMY_SHOULDER : MOTECH_ANATOMY_HIP;
    const uint32_t lower = arm ? MOTECH_ANATOMY_ELBOW : MOTECH_ANATOMY_KNEE;
    CHECK_EQ(bind_from(upper, UP, DOWN, &limb[UPPER]), MOTECH_OK);
    CHECK_EQ(bind_from(lower, DOWN, DOWN, &limb[LOWER]), MOTECH_OK);
    CHECK_EQ(motech_joint_check(limb, UPPER), MOTECH_OK);
    CHECK_EQ(motech_joint_check(limb, LOWER), MOTECH_OK);
}

/* Where the bone of a hinge points once it is turned by an angle around its own axis. */
static MoTechVec3 bent(const MoTechRagdollJoint *joint, float degrees) {
    const MoTechVec3 bone = {0, cosf(degrees * DEGREE), sinf(degrees * DEGREE)};
    return motech_quat_rotate(joint->parent_frame.rotation, bone);
}

static void test_ranges(void) {
    MoTechJointRange range = {0};
    CHECK_EQ(motech_joint_range(0, &range), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_range(MOTECH_ANATOMY_TAIL + 1, &range), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_range(UINT32_MAX, &range), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_range(MOTECH_ANATOMY_KNEE, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(range.kind, 0u);
    for (uint32_t a = MOTECH_ANATOMY_SPINE; a <= MOTECH_ANATOMY_TAIL; a++) {
        CHECK_EQ(motech_joint_range(a, &range), MOTECH_OK);
        const bool hinge = a == MOTECH_ANATOMY_ELBOW || a == MOTECH_ANATOMY_KNEE;
        CHECK_EQ(range.kind, hinge ? MOTECH_JOINT_HINGE : MOTECH_JOINT_BALL);
        CHECK(range.bend_back > 0 && range.bend_most > 0 && range.bend_most < 180 * DEGREE);
        CHECK(range.side_in <= range.side_out && range.side_out < 180 * DEGREE);
        CHECK(range.twist < 90 * DEGREE);
        CHECK(!hinge || (range.side_out == 0 && range.twist == 0 && range.bend_back < 5 * DEGREE));
    }
}

/* A knee goes to the back and an elbow to the front, about axes that point opposite ways. */
static void test_hinges_flex_apart(void) {
    MoTechRagdollJoint limb[LIMB];
    make_limb(limb, false);
    check_near(limb[LOWER].bend, BACK);
    check_near(bent(&limb[LOWER], 0), DOWN);
    check_near(bent(&limb[LOWER], 90), BACK);
    make_limb(limb, true);
    check_near(limb[LOWER].bend, FRONT);
    check_near(bent(&limb[LOWER], 90), FRONT);
}

/* An arm that is stretched to the side still flexes to the front, and a raised leg to the back of
 * the thigh, which then looks down. */
static void test_stance_goes_with_the_limb(void) {
    MoTechRagdollJoint joint = {0};
    CHECK_EQ(bind_from(MOTECH_ANATOMY_ELBOW, LEFT, LEFT, &joint), MOTECH_OK);
    check_near(joint.bend, FRONT);
    CHECK_EQ(bind_from(MOTECH_ANATOMY_KNEE, FRONT, FRONT, &joint), MOTECH_OK);
    check_near(joint.bend, DOWN);
    CHECK_EQ(bind_from(MOTECH_ANATOMY_ELBOW, UP, UP, &joint), MOTECH_OK); /* half a turn */
    check_near(joint.bend, BACK);
    CHECK_EQ(bind_from(MOTECH_ANATOMY_ANKLE, DOWN, FRONT, &joint), MOTECH_OK); /* a foot */
    check_near(joint.bend, UP);
    CHECK_EQ(bind_from(MOTECH_ANATOMY_ANKLE, DOWN, DOWN, &joint), MOTECH_OK); /* no foot */
    check_near(joint.bend, FRONT);
}

/* The limits count from the straight limb, so a skeleton that rests with bent elbows gets the same
 * parent frame and limits as one that hangs straight. */
static void test_a_bent_rest_changes_no_limit(void) {
    MoTechRagdollJoint straight = {0};
    MoTechRagdollJoint rest = {0};
    CHECK_EQ(bind_from(MOTECH_ANATOMY_ELBOW, DOWN, DOWN, &straight), MOTECH_OK);
    const float angles[] = {-3, 20, 104, 147};
    for (size_t i = 0; i < sizeof(angles) / sizeof(angles[0]); i++) {
        const MoTechVec3 bone = bent(&straight, angles[i]);
        CHECK_EQ(bind_from(MOTECH_ANATOMY_ELBOW, DOWN, bone, &rest), MOTECH_OK);
        CHECK_NEAR(rest.bend_min, straight.bend_min, 0.0);
        CHECK_NEAR(rest.bend_max, straight.bend_max, 0.0);
        check_near(rest.bend, straight.bend);
        /* the child frame lies along the bone, so the hinge reads the angle of the bend */
        const MoTechVec3 y = motech_quat_rotate(rest.child_frame.rotation, UP);
        check_near(y, bone);
    }
}

/* The skin of a shin leans to the front by 60 degrees, and its middle with it. The limits still
 * count from the bone, so the knee cannot go past straight by what the skin leans. */
static void test_a_body_beside_its_bone(void) {
    MoTechRagdollJoint limb[LIMB];
    make_limb(limb, false);
    const MoTechRagdollJoint bound = limb[LOWER];
    MoTechJointPlace place = {.anatomy = MOTECH_ANATOMY_KNEE,
                              .parent = {{0, 0.5f, 0}, LEVEL},
                              .child = {{0, -0.25f, 0.433f}, LEVEL},
                              .bone = DOWN,
                              .along = DOWN,
                              .bend = BACK,
                              .out = LEFT};
    CHECK_EQ(motech_joint_bind(&place, &limb[LOWER]), MOTECH_OK);
    CHECK_EQ(motech_joint_settle(&place.parent, &place.child, &limb[LOWER]), MOTECH_OK);
    CHECK_EQ(motech_joint_check(limb, LOWER), MOTECH_OK);
    const MoTechQuat same = limb[LOWER].child_frame.rotation;
    CHECK_NEAR(fabsf(motech_quat_dot(same, bound.child_frame.rotation)), 1.0, CLOSE);
}

/* Out is the side a limb may go far to, whichever way the frame of its joint turns. */
static void test_sides_follow_the_body(void) {
    MoTechRagdollJoint joint = {0};
    MoTechJointPlace place = {.anatomy = MOTECH_ANATOMY_HIP,
                              .parent = {{0, 1, 0}, LEVEL},
                              .child = {{0, -0.5f, 0}, LEVEL},
                              .bone = DOWN};
    for (int side = -1; side <= 1; side += 2) {
        const MoTechTrunk trunk = {{(float)side, 0, 0}, UP, FRONT};
        CHECK_EQ(motech_joint_stance(&trunk, UP, &place), MOTECH_OK);
        CHECK_EQ(motech_joint_bind(&place, &joint), MOTECH_OK);
        const MoTechVec3 z = motech_quat_rotate(joint.parent_frame.rotation, FRONT);
        const float out = z.x * (float)side > 0 ? joint.side_max : -joint.side_min;
        const float in = z.x * (float)side > 0 ? -joint.side_min : joint.side_max;
        CHECK_NEAR(out, 60 * DEGREE, CLOSE);
        CHECK_NEAR(in, 30 * DEGREE, CLOSE);
    }
}

static void refuse(MoTechRagdollJoint limb[LIMB], MoTechRagdollJoint wrong) {
    const MoTechRagdollJoint right = limb[LOWER];
    limb[LOWER] = wrong;
    CHECK_EQ(motech_joint_check(limb, LOWER), MOTECH_ERR_INVALID);
    limb[LOWER] = right;
    CHECK_EQ(motech_joint_check(limb, LOWER), MOTECH_OK);
}

/* Each way a hinge can be wrong is refused, for an elbow and for a knee. */
static void test_wrong_hinges(bool arm) {
    MoTechRagdollJoint limb[LIMB];
    make_limb(limb, arm);
    MoTechRagdollJoint wrong = limb[LOWER];
    wrong.bend_min = -20 * DEGREE; /* past straight */
    refuse(limb, wrong);
    wrong = limb[LOWER];
    wrong.bend_max = 170 * DEGREE;
    refuse(limb, wrong);
    wrong.bend_max = NAN;
    refuse(limb, wrong);
    wrong = limb[LOWER];
    wrong.bend_min = wrong.bend_max = 0; /* no range */
    refuse(limb, wrong);
    wrong = limb[LOWER];
    wrong.twist = 0.1f;
    refuse(limb, wrong);
    wrong = limb[LOWER];
    wrong.side_max = 0.1f;
    refuse(limb, wrong);
    wrong = limb[LOWER];
    wrong.kind = MOTECH_JOINT_BALL;
    refuse(limb, wrong);
    wrong = limb[LOWER];
    wrong.anatomy = 0;
    refuse(limb, wrong);
    wrong.anatomy = arm ? MOTECH_ANATOMY_KNEE : MOTECH_ANATOMY_ELBOW;
    refuse(limb, wrong);
    wrong = limb[LOWER];
    wrong.parent = ROOT;
    refuse(limb, wrong);

    /* a reversed axis: against its bend, and with a bend that is reversed too */
    const MoTechQuat back = motech_quat_mul(limb[LOWER].parent_frame.rotation, turn(UP, 180));
    wrong = limb[LOWER];
    wrong.parent_frame.rotation = back;
    refuse(limb, wrong);
    wrong.bend = motech_vec3_scale(wrong.bend, -1.0f);
    refuse(limb, wrong);
    wrong = limb[LOWER];
    wrong.bend = motech_vec3(0, 0, 0);
    refuse(limb, wrong);
    wrong = limb[LOWER];
    wrong.parent_frame.rotation = (MoTechQuat){0, 0, 0, 0};
    refuse(limb, wrong);
    wrong = limb[LOWER];
    wrong.child_frame.position = motech_vec3(0, 0, 0); /* the body lies on its joint */
    refuse(limb, wrong);
    wrong.child_frame.position = motech_vec3(0, -0.5f, 0); /* and behind it */
    refuse(limb, wrong);
}

/* A ball that leaves its range is refused, and so is one that opens to both sides. */
static void test_wrong_balls(void) {
    MoTechRagdollJoint limb[LIMB];
    make_limb(limb, false);
    const MoTechRagdollJoint right = limb[UPPER];
    MoTechRagdollJoint wrong[] = {right, right, right, right, right, right};
    wrong[0].bend_min = -45 * DEGREE;
    wrong[1].bend_max = INFINITY;
    wrong[2].twist = 180 * DEGREE;
    wrong[3].side_min = -45 * DEGREE;
    wrong[3].side_max = 45 * DEGREE;
    wrong[4].parent_frame.rotation = LEVEL;
    wrong[5].bend_min = 0.1f; /* the straight limb is outside */
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        limb[UPPER] = wrong[i];
        CHECK_EQ(motech_joint_check(limb, UPPER), MOTECH_ERR_INVALID);
    }
    limb[UPPER] = right;
    limb[UPPER].bend_max = 60 * DEGREE; /* a game may allow less */
    CHECK_EQ(motech_joint_check(limb, UPPER), MOTECH_OK);
    CHECK_EQ(motech_joint_check(limb, ROOT), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_check(nullptr, UPPER), MOTECH_ERR_INVALID);
}

/* The angle between the axes that both bodies give a hinge in a pose of the child. */
static float axis_gap(const MoTechRagdollJoint *joint, MoTechQuat child) {
    const MoTechVec3 a = motech_quat_rotate(joint->parent_frame.rotation, LEFT);
    const MoTechVec3 b =
        motech_quat_rotate(child, motech_quat_rotate(joint->child_frame.rotation, LEFT));
    return acosf(fminf(motech_vec3_dot(a, b), 1.0f)) / DEGREE;
}

/* A forearm that is rolled around its own length, or bent in a rolled plane, starts without a snap.
 * A knee follows less far, and no limb follows a bend to the wrong side. */
static void test_settle(void) {
    const MoTechPose upper = {{0, 0.5f, 0}, LEVEL};
    MoTechRagdollJoint limb[LIMB];
    make_limb(limb, true);
    MoTechRagdollJoint bound = limb[LOWER];

    MoTechPose lower = {{0, -0.5f, 0}, turn(UP, 90)}; /* pronated and straight */
    CHECK(axis_gap(&bound, lower.rotation) > 80);
    CHECK_EQ(motech_joint_settle(&upper, &lower, &limb[LOWER]), MOTECH_OK);
    CHECK_NEAR(axis_gap(&limb[LOWER], lower.rotation), 0.0, 0.1);
    check_near(limb[LOWER].bend, bound.bend);
    CHECK_EQ(motech_joint_check(limb, LOWER), MOTECH_OK);

    const struct {
        float roll; /* of the plane of the bend around the upper arm */
        float taken;
    } rolls[] = {{68, 68}, {-68, -68}, {88, 75}, {180, 0}};
    for (size_t i = 0; i < sizeof(rolls) / sizeof(rolls[0]); i++) {
        limb[LOWER] = bound;
        lower.rotation = motech_quat_mul(turn(UP, rolls[i].roll), turn(LEFT, -90));
        CHECK_EQ(motech_joint_settle(&upper, &lower, &limb[LOWER]), MOTECH_OK);
        check_near(limb[LOWER].bend, motech_quat_rotate(turn(UP, rolls[i].taken), FRONT));
        CHECK_NEAR(limb[LOWER].bend_min, bound.bend_min, 0.0);
        CHECK_EQ(motech_joint_check(limb, LOWER), MOTECH_OK);
    }

    make_limb(limb, false);
    lower.rotation = motech_quat_mul(turn(UP, 60), turn(LEFT, 90));
    CHECK_EQ(motech_joint_settle(&upper, &lower, &limb[LOWER]), MOTECH_OK);
    check_near(limb[LOWER].bend, motech_quat_rotate(turn(UP, 40), BACK));
    CHECK_EQ(motech_joint_check(limb, LOWER), MOTECH_OK);

    const MoTechRagdollJoint hip = limb[UPPER];
    CHECK_EQ(motech_joint_settle(&upper, &lower, &limb[UPPER]), MOTECH_OK); /* a ball stays */
    CHECK(same_joint(&hip, &limb[UPPER]));
    lower.rotation.w = NAN;
    CHECK_EQ(motech_joint_settle(&upper, &lower, &limb[LOWER]), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_settle(nullptr, &upper, &limb[LOWER]), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_settle(&upper, nullptr, &limb[LOWER]), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_settle(&upper, &upper, nullptr), MOTECH_ERR_INVALID);
}

/* Broken input binds nothing and leaves the joint as it was. */
static void test_broken_places(void) {
    const MoTechTrunk trunk = {LEFT, UP, FRONT};
    MoTechJointPlace right = {.anatomy = MOTECH_ANATOMY_KNEE,
                              .parent = {{0, 0.5f, 0}, LEVEL},
                              .child = {{0, -0.5f, 0}, LEVEL},
                              .bone = DOWN};
    CHECK_EQ(motech_joint_stance(&trunk, DOWN, &right), MOTECH_OK);
    MoTechJointPlace wrong[] = {right, right, right, right, right, right, right};
    wrong[0].anatomy = 0;
    wrong[1].bone = motech_vec3(0, 0, 0);
    wrong[2].along = motech_vec3(0, NAN, 0);
    wrong[3].bend = right.along;
    wrong[4].bone = LEFT; /* the bone lies along its own axis */
    wrong[5].parent.rotation.w = 2;
    wrong[6].out = motech_vec3(0, 0, 0);
    MoTechRagdollJoint joint = {.friction_torque = 7};
    const MoTechRagdollJoint kept = joint;
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        CHECK_EQ(motech_joint_bind(&wrong[i], &joint), MOTECH_ERR_INVALID);
        CHECK(same_joint(&joint, &kept));
    }
    CHECK_EQ(motech_joint_bind(nullptr, &joint), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_bind(&right, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_bind(&right, &joint), MOTECH_OK);
    CHECK_NEAR(joint.friction_torque, 7.0, 0.0);

    const MoTechTrunk skewed = {LEFT, UP, UP};
    CHECK_EQ(motech_joint_stance(&skewed, DOWN, &right), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_stance(nullptr, DOWN, &right), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_stance(&trunk, DOWN, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_joint_stance(&trunk, motech_vec3(0, 0, 0), &right), MOTECH_ERR_INVALID);
    right.bone = motech_vec3(0, -2, 0);
    CHECK_EQ(motech_joint_stance(&trunk, DOWN, &right), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    test_ranges();
    test_hinges_flex_apart();
    test_stance_goes_with_the_limb();
    test_a_bent_rest_changes_no_limit();
    test_a_body_beside_its_bone();
    test_sides_follow_the_body();
    test_wrong_hinges(true);
    test_wrong_hinges(false);
    test_wrong_balls();
    test_settle();
    test_broken_places();
    return test_finish();
}
