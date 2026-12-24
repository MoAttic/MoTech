#include "check.h"
#include "motech/animation.h"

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
    api.table.abi_version = 2u << 16;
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

int main(void) {
    test_begin();
    test_state_part();
    test_skeleton();
    test_clip();
    test_blend();
    test_table();
    return test_finish();
}
