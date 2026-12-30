#include "check.h"
#include "motech/animation.h"
#include "weird.h"

static const MoTechTransform REST = {{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}};

static int skeleton(const MoTechSkeletonJoint *joints, size_t count) {
    MoTechSkeletonDesc desc = {joints, count};
    return motech_skeleton_validate(&desc);
}

static void test_skeleton(void) {
    MoTechSkeletonJoint j[] = {{"root", -1, REST}, {"arm", 0, REST}, {"prop", -1, REST}};
    CHECK_EQ(skeleton(j, 3), MOTECH_OK); /* a second root is fine */
    CHECK_EQ(motech_skeleton_validate(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(skeleton(nullptr, 3), MOTECH_ERR_INVALID);
    CHECK_EQ(skeleton(j, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(skeleton(j, MOTECH_SKELETON_MAX_JOINTS + 1), MOTECH_ERR_INVALID);
    j[1].parent = 1;
    CHECK_EQ(skeleton(j, 3), MOTECH_ERR_INVALID);
    j[1].parent = 0;
    j[2].name = "arm";
    CHECK_EQ(skeleton(j, 3), MOTECH_ERR_EXISTS);
    j[2].name = "";
    CHECK_EQ(skeleton(j, 3), MOTECH_ERR_INVALID);
    j[2].name = "prop";
    j[2].rest.rotation.w = 0;
    CHECK_EQ(skeleton(j, 3), MOTECH_ERR_INVALID);
}

static void test_clip(void) {
    MoTechVec3Key walk[] = {{0, {0, 0, 0}}, {1, {1, 0, 0}}};
    MoTechQuatKey turn[] = {{0.5f, {0, 0, 0, 1}}};
    MoTechClipTrack tracks[2] = {
        {.positions = walk, .position_count = 2, .rotations = turn, .rotation_count = 1}, {0}};
    MoTechClipDesc clip = {1, 1.0f, tracks, 2};
    CHECK_EQ(motech_clip_validate(&clip, 2), MOTECH_OK);
    CHECK_EQ(motech_clip_validate(&clip, 3), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_clip_validate(nullptr, 2), MOTECH_ERR_INVALID);
    clip.seconds = 0;
    CHECK_EQ(motech_clip_validate(&clip, 2), MOTECH_ERR_INVALID);
    clip.seconds = 0.75f; /* the last key lies past the end */
    CHECK_EQ(motech_clip_validate(&clip, 2), MOTECH_ERR_INVALID);
    clip.seconds = 1;
    walk[1].seconds = 0; /* time must rise */
    CHECK_EQ(motech_clip_validate(&clip, 2), MOTECH_ERR_INVALID);
    walk[1].seconds = 1;
    turn[0].value.w = 3;
    CHECK_EQ(motech_clip_validate(&clip, 2), MOTECH_ERR_INVALID);
    turn[0].value.w = 1;
    tracks[1].scale_count = 1; /* a count without keys */
    CHECK_EQ(motech_clip_validate(&clip, 2), MOTECH_ERR_INVALID);
}

static void test_blend(void) {
    MoTechTransform pose[2] = {REST, REST};
    float weights[2] = {0.5f, 0};
    MoTechBlendLayer layer = {pose, weights, 1, 0};
    CHECK_EQ(motech_blend_validate(&layer, 1, 2), MOTECH_OK);
    CHECK_EQ(motech_blend_validate(&layer, 0, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_blend_validate(nullptr, 1, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_blend_validate(&layer, MOTECH_BLEND_MAX_LAYERS + 1, 2), MOTECH_ERR_INVALID);
    weights[1] = -1;
    CHECK_EQ(motech_blend_validate(&layer, 1, 2), MOTECH_ERR_INVALID);
    weights[1] = 0;
    layer.weight = NAN;
    CHECK_EQ(motech_blend_validate(&layer, 1, 2), MOTECH_ERR_INVALID);
    layer.weight = 1;
    layer.additive = 2;
    CHECK_EQ(motech_blend_validate(&layer, 1, 2), MOTECH_ERR_INVALID);
    layer.additive = 0;
    pose[1].position.z = INFINITY;
    CHECK_EQ(motech_blend_validate(&layer, 1, 2), MOTECH_ERR_INVALID);
    CHECK(!motech_transforms_valid(nullptr, 1));
}

static void test_table(void) {
    CHECK_EQ(motech_animation_api_check(nullptr), MOTECH_ERR_INVALID);
    MoTechAnimationApi api = {.table = MOTECH_TABLE_HEADER(MoTechAnimationApi)};
    CHECK_EQ(motech_animation_api_check(&api), MOTECH_ERR_CONTRACT);
    api.table.abi_version = (MOTECH_ABI_MAJOR + 1u) << 16;
    CHECK_EQ(motech_animation_api_check(&api), MOTECH_ERR_VERSION);
}

/* The cursors and the pose come back, and a state of another size is refused. */
static void test_state_part(void) {
    MoTechClipCursor cursors[2] = {{1, 0.25f, 0.5f, 0}, {2, 0.75f, 0.5f, 1}};
    MoTechTransform pose[2] = {{{1, 2, 3}, {0, 0, 0, 1}, {1, 1, 1}},
                               {{4, 5, 6}, {0, 0, 0, 1}, {1, 1, 1}}};
    MoTechAnimationState state = {cursors, pose, 2, 2};
    MoTechStatePart part;
    CHECK_EQ(motech_animation_state_part(&state, &part), MOTECH_OK);
    uint8_t bytes[256];
    size_t size = 0;
    uint64_t before = 0;
    uint64_t after = 0;
    CHECK_EQ(part.save(part.self, bytes, sizeof(bytes), &size), MOTECH_OK);
    CHECK_EQ(size, part.max_bytes);
    CHECK_EQ(part.hash(part.self, &before), MOTECH_OK);
    cursors[1].seconds = 0.5f;
    pose[1].position.y = 0.0f;
    CHECK_EQ(part.hash(part.self, &after), MOTECH_OK);
    CHECK(after != before);
    CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_OK);
    CHECK(cursors[1].seconds == 0.75f && pose[1].position.y == 5.0f);
    CHECK_EQ(part.hash(part.self, &after), MOTECH_OK);
    CHECK_EQ(after, before);
    CHECK_EQ(part.restore(part.self, bytes, size - 1), MOTECH_ERR_FORMAT);
    CHECK_EQ(part.save(part.self, bytes, size - 1, &size), MOTECH_ERR_FULL);
    state = (MoTechAnimationState){nullptr, pose, 1, 1};
    CHECK_EQ(motech_animation_state_part(&state, &part), MOTECH_ERR_INVALID);
    state = (MoTechAnimationState){0};
    CHECK_EQ(motech_animation_state_part(&state, &part), MOTECH_ERR_INVALID);
}

/* One second of keys and cursor times at the slow and at the fast rate. */
static void test_rates(void) {
    static const int rates[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH};
    static MoTechVec3Key keys[1024]; /* room for one key a tick at the fast rate */
    for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        const uint32_t count = (uint32_t)rates[r];
        const bool fits = count >= 2 && count <= sizeof keys / sizeof keys[0];
        CHECK(fits);
        if (!fits) {
            continue;
        }
        for (uint32_t i = 0; i < count; i++) {
            keys[i] = (MoTechVec3Key){(float)i / (float)rates[r], {(float)i, 0, 0}};
        }
        MoTechClipTrack track = {.positions = keys, .position_count = count};
        MoTechClipDesc clip = {1, 1.0f, &track, 1};
        CHECK_EQ(motech_clip_validate(&clip, 1), MOTECH_OK);
        keys[count - 1].seconds = keys[count - 2].seconds;
        CHECK_EQ(motech_clip_validate(&clip, 1), MOTECH_ERR_INVALID);

        MoTechClipCursor cursor = {1, 0.0f, 1.0f, 0};
        MoTechAnimationState state = {&cursor, nullptr, 1, 0};
        MoTechStatePart part;
        CHECK_EQ(motech_animation_state_part(&state, &part), MOTECH_OK);
        uint8_t bytes[sizeof cursor];
        size_t size = 0;
        for (uint32_t tick = 0; tick < count; tick++) {
            cursor.seconds = (float)tick / (float)rates[r];
            CHECK_EQ(part.save(part.self, bytes, sizeof bytes, &size), MOTECH_OK);
            const float kept = cursor.seconds;
            cursor.seconds = -1.0f;
            CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_OK);
            CHECK_EQ(cursor.seconds, kept);
        }
    }
}

static void test_non_finite(void) {
    static const float refused[] = {NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        const float bad = refused[i];
        MoTechVec3Key key = {0, {0, 0, 0}};
        MoTechQuatKey turn = {0, {0, 0, 0, 1}};
        MoTechClipTrack track = {
            .positions = &key, .position_count = 1, .rotations = &turn, .rotation_count = 1};
        MoTechClipDesc clip = {1, bad, &track, 1};
        CHECK_EQ(motech_clip_validate(&clip, 1), MOTECH_ERR_INVALID);
        clip.seconds = 1.0f;
        CHECK_EQ(motech_clip_validate(&clip, 1), MOTECH_OK);
        key.seconds = bad;
        CHECK_EQ(motech_clip_validate(&clip, 1), MOTECH_ERR_INVALID);
        key.seconds = 0;
        key.value.y = bad;
        CHECK_EQ(motech_clip_validate(&clip, 1), MOTECH_ERR_INVALID);
        key.value.y = 0;
        turn.value.x = bad;
        CHECK_EQ(motech_clip_validate(&clip, 1), MOTECH_ERR_INVALID);

        MoTechTransform pose = REST;
        pose.scale.z = bad;
        CHECK(!motech_transforms_valid(&pose, 1));
        float joint = bad;
        MoTechBlendLayer layer = {&REST, &joint, 1, 0};
        CHECK_EQ(motech_blend_validate(&layer, 1, 1), MOTECH_ERR_INVALID);
        joint = 1;
        layer.weight = bad;
        CHECK_EQ(motech_blend_validate(&layer, 1, 1), MOTECH_ERR_INVALID);
    }
    MoTechSkeletonJoint joint = {nullptr, -1, REST};
    CHECK_EQ(skeleton(&joint, 1), MOTECH_ERR_INVALID);
    joint.name = "root";
    joint.parent = -2;
    CHECK_EQ(skeleton(&joint, 1), MOTECH_ERR_INVALID);
    joint.parent = INT32_MIN;
    CHECK_EQ(skeleton(&joint, 1), MOTECH_ERR_INVALID);
}

/* A state whose saved form is past the limit of a part is refused. No array is read for that. */
static void test_state_limits(void) {
    MoTechClipCursor cursor = {0};
    MoTechTransform pose = REST;
    const uint32_t most = MOTECH_STATE_PART_MAX_BYTES / (uint32_t)sizeof(MoTechClipCursor);
    MoTechStatePart part;
    MoTechAnimationState state = {&cursor, nullptr, most, 0};
    CHECK_EQ(motech_animation_state_part(&state, &part), MOTECH_OK);
    CHECK_EQ(part.max_bytes, (size_t)MOTECH_STATE_PART_MAX_BYTES);
    state.cursor_count = most + 1;
    CHECK_EQ(motech_animation_state_part(&state, &part), MOTECH_ERR_INVALID);
    state = (MoTechAnimationState){&cursor, &pose, most, 1};
    CHECK_EQ(motech_animation_state_part(&state, &part), MOTECH_ERR_INVALID);
    state = (MoTechAnimationState){&cursor, &pose, UINT32_MAX, UINT32_MAX};
    CHECK_EQ(motech_animation_state_part(&state, &part), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_animation_state_part(nullptr, &part), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_animation_state_part(&state, nullptr), MOTECH_ERR_INVALID);
}

/* A saved word that no pose or cursor can hold is refused, and nothing is written. */
static void refused_restore(MoTechClipCursor cursor, float pose_x) {
    MoTechClipCursor live = cursor;
    MoTechTransform pose = REST;
    pose.position.x = pose_x;
    MoTechAnimationState state = {&live, &pose, 1, 1};
    MoTechStatePart part;
    CHECK_EQ(motech_animation_state_part(&state, &part), MOTECH_OK);
    uint8_t bytes[sizeof live + sizeof pose];
    size_t size = 0;
    CHECK_EQ(part.save(part.self, bytes, sizeof bytes, &size), MOTECH_OK);
    live = (MoTechClipCursor){7, 0.5f, 0.5f, 0};
    pose = REST;
    CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_ERR_FORMAT);
    CHECK(live.clip == 7 && live.seconds == 0.5f && pose.position.x == 0.0f);
}

static void test_restore_refusals(void) {
    static const float refused[] = {NAN, INFINITY, -INFINITY, -1.0f};
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        refused_restore((MoTechClipCursor){1, refused[i], 1.0f, 0}, 0.0f);
        refused_restore((MoTechClipCursor){1, 0.0f, refused[i], 0}, 0.0f);
    }
    for (size_t i = 0; i < 3; i++) {
        refused_restore((MoTechClipCursor){1, 0.0f, 1.0f, 0}, refused[i]);
    }
    refused_restore((MoTechClipCursor){1, 0.0f, 1.0f, 2}, 0.0f);

    /* a pose that no tick has sampled yet is all zero and still comes back */
    MoTechClipCursor cursor = {UINT32_MAX, -0.0f, 0.0f, 1};
    MoTechTransform pose = {0};
    MoTechAnimationState state = {&cursor, &pose, 1, 1};
    MoTechStatePart part;
    CHECK_EQ(motech_animation_state_part(&state, &part), MOTECH_OK);
    uint8_t bytes[sizeof cursor + sizeof pose];
    size_t size = 0;
    CHECK_EQ(part.save(part.self, bytes, sizeof bytes, &size), MOTECH_OK);
    pose = REST;
    CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_OK);
    CHECK(pose.rotation.w == 0.0f && cursor.clip == UINT32_MAX);
}

int main(void) {
    test_begin();
    test_restore_refusals();
    test_rates();
    test_non_finite();
    test_state_limits();
    test_state_part();
    test_skeleton();
    test_clip();
    test_blend();
    test_table();
    return test_finish();
}
