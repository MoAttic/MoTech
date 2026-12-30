#include "conformance_toy.h"

#include <math.h>
#include <stdlib.h>

#include "motech/state.h"

/**
 * @module Checks what a Physics plugin does with joints between two bodies, the contacts of a step
 * and compounds. A capability that the plugin does not offer is not checked. A plugin with a saved
 * state MUST replay joints and contacts with the same bits.
 */

constexpr uint64_t TICKS = 64; /* in a second */
constexpr int SECOND = 64;     /* steps */
constexpr int REST = 3 * SECOND;
constexpr int MIDWAY = 4;
constexpr int FALL = 24;
constexpr size_t ROOM = 1048576; /* bytes of a saved state */
constexpr float PULL = -10.0f;
constexpr float BALL = 0.5f; /* its radius */
constexpr float WEIGHT = 2.0f;
constexpr float FINE = 1.0e-3f;
constexpr float COARSE = 0.05f;
constexpr float FASTEST = 25.0f;         /* of the velocity, the spin and a kick */
constexpr float HALF_ROOT = 0.70710678f; /* the sine and the cosine of an eighth of a turn */
constexpr float HINGE_LIMIT = 0.5f;
constexpr float HINGE_RISE = 0.47942554f; /* the sine of the limit, where the arm ends */
constexpr float SLIDER_LIMIT = 1.0f;
constexpr float SLIDER_AT = 2.0f; /* how far above the hinge the slider runs */
constexpr float PACE = 4.0f;
constexpr float SPRING = 8.0f;
constexpr float FORCE = 1000.0f;
constexpr size_t PAIRS = 3;
constexpr size_t LISTED = 8;
constexpr size_t CONTACT_BYTES = 48;
constexpr float HANG = 1.2f; /* above a ball that it touches at 1 */
constexpr float APART = 5.0f;
constexpr float QUARTER = 0.25f;
constexpr float HALF = 0.5f;
constexpr float ABOVE = 4.0f;
constexpr float ELSEWHERE = 50.0f;
constexpr uint32_t SLAB_SURFACE = 7;
constexpr uint32_t BLOCK_SURFACE = 9;
constexpr uint32_t BLOCK_CORNERS = 8;
constexpr uint32_t SIDE_CORNERS = 4;

#define EXPECT_BODIES(s, cond) motech_toy_expect((s)->report, (cond), #cond, __LINE__)

/** One world of the plugin under test. */
typedef struct Scene {
    MoTechConformance *report;
    const MoTechPhysicsApi *api;
    MoTechPhysicsWorld *world;
} Scene;

/** True when two values are no farther apart than eps. */
static bool within(float a, float b, float eps) {
    return fabsf(a - b) <= eps;
}

/** Opens a world that lists so many contacts, or reports the failure. */
static bool scene_open(Scene *s, float gravity, size_t contacts) {
    MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig)};
    const bool saves = (s->api->capabilities & MOTECH_PHYSICS_CAP_SAVE_STATE) != 0;
    config.state_bytes = saves ? ROOM : 0;
    config.max_contacts = contacts;
    config.gravity.y = gravity;
    config.tick_rate = (MoTechTickRate){TICKS, MOTECH_NS_PER_SECOND};
    config.collision_steps = 1;
    config.threads = 1;
    config.max_bodies = 2 * SIDE_CORNERS;
    config.max_speed = FASTEST;
    config.max_spin = FASTEST;
    config.max_kick = FASTEST;
    config.rest_speed = COARSE;
    config.rest_seconds = HALF;
    s->world = nullptr;
    const int rc = s->api->world_create(s->api->self, &config, &s->world);
    EXPECT_BODIES(s, rc == MOTECH_OK && s->world != nullptr);
    return rc == MOTECH_OK && s->world != nullptr;
}

/** Runs steps that must all succeed. */
static void scene_steps(const Scene *s, int count) {
    int failed = 0;
    while (count-- > 0) {
        failed += s->api->step(s->world) != MOTECH_OK;
    }
    EXPECT_BODIES(s, failed == 0);
}

/** Adds a body and returns its id. A FREE body gets a mass. */
static MoTechBodyId scene_add(const Scene *s, MoTechBodyDesc desc) {
    desc.rotation = motech_quat_identity();
    desc.mass = desc.motion == MOTECH_MOTION_FREE ? WEIGHT : 0.0f;
    desc.friction = HALF;
    desc.group = 1;
    desc.mask = 1;
    MoTechBodyId id = 0;
    EXPECT_BODIES(s, s->api->body_create(s->world, &desc, &id) == MOTECH_OK && id != 0);
    return id;
}

/** Adds a ball. */
static MoTechBodyId scene_ball(const Scene *s, uint32_t motion, MoTechVec3 at) {
    return scene_add(s, (MoTechBodyDesc){.shape = MOTECH_SHAPE_SPHERE,
                                         .motion = motion,
                                         .size = {BALL, 0, 0},
                                         .position = at});
}

/** A base with an arm on a hinge and a car on a slider. */
typedef struct Rig {
    MoTechBodyId base, arm, car;
    MoTechBodyJointId hinge, slider;
} Rig;

/** Builds a rig with both joints at their place 0. */
static Rig rig_make(const Scene *s) {
    Rig rig = {.base = scene_ball(s, MOTECH_MOTION_FIXED, motech_vec3(0, 0, 0)),
               .arm = scene_ball(s, MOTECH_MOTION_FREE, motech_vec3(1, 0, 0)),
               .car = scene_ball(s, MOTECH_MOTION_FREE, motech_vec3(0, SLIDER_AT, 0))};
    const MoTechQuat upright = {0, -HALF_ROOT, 0, HALF_ROOT}; /* turns x to the z of the world */
    const MoTechBodyJointDesc hinge = {.kind = MOTECH_BODY_JOINT_HINGE,
                                       .body_a = rig.base,
                                       .body_b = rig.arm,
                                       .frame_a = {{0, 0, 0}, upright},
                                       .frame_b = {{-1, 0, 0}, upright},
                                       .min = -HINGE_LIMIT,
                                       .max = HINGE_LIMIT};
    const MoTechBodyJointDesc slider = {.kind = MOTECH_BODY_JOINT_SLIDER,
                                        .body_a = rig.base,
                                        .body_b = rig.car,
                                        .frame_a = {{0, SLIDER_AT, 0}, {0, 0, 0, 1}},
                                        .frame_b = {{0, 0, 0}, {0, 0, 0, 1}},
                                        .min = -SLIDER_LIMIT,
                                        .max = SLIDER_LIMIT};
    EXPECT_BODIES(s, s->api->joint_create(s->world, &hinge, &rig.hinge) == MOTECH_OK);
    EXPECT_BODIES(s, s->api->joint_create(s->world, &slider, &rig.slider) == MOTECH_OK);
    return rig;
}

/** Drives both joints of a rig alike. */
static void rig_drive(const Scene *s, const Rig *rig, uint32_t mode, float target) {
    const MoTechBodyJointDrive drive = {mode, target, SPRING, 1.0f, FORCE};
    EXPECT_BODIES(s, s->api->joint_drive(s->world, rig->hinge, &drive) == MOTECH_OK);
    EXPECT_BODIES(s, s->api->joint_drive(s->world, rig->slider, &drive) == MOTECH_OK);
}

/** Expects both joints of a rig at a place, no farther off than eps. */
static void rig_expect(const Scene *s, const Rig *rig, float hinge, float slider, float eps) {
    MoTechBodyJointState at = {0};
    EXPECT_BODIES(s, s->api->joint_state(s->world, rig->hinge, &at) == MOTECH_OK);
    EXPECT_BODIES(s, within(at.place, hinge, eps));
    EXPECT_BODIES(s, s->api->joint_state(s->world, rig->slider, &at) == MOTECH_OK);
    EXPECT_BODIES(s, within(at.place, slider, eps));
}

/** Refuses joints and drives that no plugin can hold. */
static void check_joint_refusals(const Scene *s, const Rig *rig) {
    const MoTechBodyJointDesc weld = {.kind = MOTECH_BODY_JOINT_FIXED,
                                      .body_a = rig->arm,
                                      .body_b = rig->car,
                                      .frame_a = {{0, 0, 0}, {0, 0, 0, 1}},
                                      .frame_b = {{0, 0, 0}, {0, 0, 0, 1}}};
    MoTechBodyJointId id = 0;
    MoTechBodyJointDesc bad = weld;
    bad.max = 1.0f; /* a weld has no way to go */
    EXPECT_BODIES(s, s->api->joint_create(s->world, &bad, &id) == MOTECH_ERR_INVALID);
    bad = weld;
    bad.body_b = rig->arm;
    EXPECT_BODIES(s, s->api->joint_create(s->world, &bad, &id) == MOTECH_ERR_INVALID);
    bad.body_b = 0;
    EXPECT_BODIES(s, s->api->joint_create(s->world, &bad, &id) == MOTECH_ERR_NOT_FOUND);
    MoTechBodyJointDrive drive = {.mode = MOTECH_BODY_DRIVE_SPEED, .target = 1.0f};
    EXPECT_BODIES(s, s->api->joint_drive(s->world, rig->hinge, &drive) == MOTECH_ERR_INVALID);
    drive.max_force = FORCE;
    EXPECT_BODIES(s, s->api->joint_drive(s->world, 0, &drive) == MOTECH_ERR_NOT_FOUND);
}

/** Drives a hinge and a slider into their limits, pulls them to a place and takes them apart. */
static void check_joints(const Scene *s) {
    const Rig rig = rig_make(s);
    rig_expect(s, &rig, 0.0f, 0.0f, FINE);
    check_joint_refusals(s, &rig);
    rig_drive(s, &rig, MOTECH_BODY_DRIVE_SPEED, PACE);
    scene_steps(s, SECOND);
    rig_expect(s, &rig, HINGE_LIMIT, SLIDER_LIMIT, COARSE);
    MoTechBodyState arm = {0};
    MoTechBodyState car = {0};
    EXPECT_BODIES(s, s->api->body_state(s->world, rig.arm, &arm) == MOTECH_OK);
    EXPECT_BODIES(s, within(arm.position.y, HINGE_RISE, COARSE));
    EXPECT_BODIES(s, s->api->body_state(s->world, rig.car, &car) == MOTECH_OK);
    EXPECT_BODIES(s, within(car.position.x, SLIDER_LIMIT, COARSE));
    EXPECT_BODIES(s, within(car.position.y, SLIDER_AT, COARSE));
    rig_drive(s, &rig, MOTECH_BODY_DRIVE_PLACE, QUARTER);
    scene_steps(s, SECOND);
    rig_expect(s, &rig, QUARTER, QUARTER, COARSE);
    rig_drive(s, &rig, MOTECH_BODY_DRIVE_SPEED, -PACE);
    scene_steps(s, SECOND);
    rig_expect(s, &rig, -HINGE_LIMIT, -SLIDER_LIMIT, COARSE);

    MoTechBodyJointState gone = {0};
    EXPECT_BODIES(s, s->api->body_destroy(s->world, rig.arm) == MOTECH_OK);
    EXPECT_BODIES(s, s->api->joint_state(s->world, rig.hinge, &gone) == MOTECH_ERR_NOT_FOUND);
    EXPECT_BODIES(s, s->api->joint_destroy(s->world, rig.slider) == MOTECH_OK);
    EXPECT_BODIES(s, s->api->joint_destroy(s->world, rig.slider) == MOTECH_ERR_NOT_FOUND);
    scene_steps(s, 1);
}

/** Both joints of a rig and the hash of its world at one tick. */
typedef struct Moment {
    MoTechBodyJointState hinge, slider;
    uint64_t hash;
} Moment;

/** Reads a moment. */
static Moment moment_of(const Scene *s, const Rig *rig) {
    Moment now = {0};
    EXPECT_BODIES(s, s->api->joint_state(s->world, rig->hinge, &now.hinge) == MOTECH_OK);
    EXPECT_BODIES(s, s->api->joint_state(s->world, rig->slider, &now.slider) == MOTECH_OK);
    EXPECT_BODIES(s, s->api->state_hash(s->world, &now.hash) == MOTECH_OK);
    return now;
}

/** Expects a rig exactly as it was at a moment. */
static void expect_moment(const Scene *s, const Rig *rig, const Moment *then) {
    rig_expect(s, rig, then->hinge.place, then->slider.place, 0.0f);
    EXPECT_BODIES(s, moment_of(s, rig).hash == then->hash);
}

/** Goes back to joints on their way to a limit, and they reach it again with the same bits. */
static void check_joint_replay(const Scene *s, uint8_t *saved) {
    const Rig rig = rig_make(s);
    rig_drive(s, &rig, MOTECH_BODY_DRIVE_SPEED, PACE);
    scene_steps(s, MIDWAY);
    size_t size = 0;
    EXPECT_BODIES(s, s->api->state_save(s->world, saved, ROOM, &size) == MOTECH_OK);
    const Moment midway = moment_of(s, &rig);
    scene_steps(s, SECOND);
    const Moment end = moment_of(s, &rig);
    EXPECT_BODIES(s, midway.hinge.place < end.hinge.place);
    rig_expect(s, &rig, HINGE_LIMIT, SLIDER_LIMIT, COARSE);
    /* a joint with another drive and one that is gone are both as they were */
    rig_drive(s, &rig, MOTECH_BODY_DRIVE_PLACE, 0.0f);
    EXPECT_BODIES(s, s->api->joint_destroy(s->world, rig.slider) == MOTECH_OK);
    scene_steps(s, 1);
    EXPECT_BODIES(s, s->api->state_restore(s->world, saved, size) == MOTECH_OK);
    expect_moment(s, &rig, &midway);
    scene_steps(s, SECOND);
    expect_moment(s, &rig, &end);
}

/** What the steps of a fall told of its contacts. */
typedef struct Heard {
    uint64_t digest; /* of every contact of every step */
    size_t most;     /* contacts in one step */
    float speed;     /* the largest */
    float impulse;   /* the largest */
    int full;        /* steps that ran out of room */
} Heard;

/** Hangs free balls over fixed ones, made in a mixed order, so the lower id is above or below. */
static void hang_balls(const Scene *s) {
    for (size_t i = 0; i < 2 * PAIRS; i++) {
        const size_t pair = i % PAIRS;
        const bool above = (i < PAIRS) == (pair == 1);
        const uint32_t motion = above ? MOTECH_MOTION_FREE : MOTECH_MOTION_FIXED;
        const float height = above ? HANG : 0.0f;
        (void)scene_ball(s, motion, motech_vec3(-APART * (float)pair, height, 0));
    }
}

/** Checks one contact against its bodies and the one listed before it. */
static void check_contact(const Scene *s, const MoTechContact *c, const MoTechContact *last) {
    MoTechBodyState a = {0};
    MoTechBodyState b = {0};
    EXPECT_BODIES(s, s->api->body_state(s->world, c->body_a, &a) == MOTECH_OK);
    EXPECT_BODIES(s, s->api->body_state(s->world, c->body_b, &b) == MOTECH_OK);
    const MoTechVec3 way = motech_vec3_sub(b.position, a.position);
    EXPECT_BODIES(s, motech_vec3_dot(way, c->normal) > 0.0f);
    EXPECT_BODIES(s, within(motech_vec3_length(c->normal), 1.0f, FINE));
    EXPECT_BODIES(s, c->speed >= 0.0f && c->impulse >= 0.0f);
    EXPECT_BODIES(s, c->body_a < c->body_b);
    if (last) {
        const bool later = last->body_a == c->body_a && last->body_b < c->body_b;
        EXPECT_BODIES(s, last->body_a < c->body_a || later);
    }
}

/** Lets the balls fall and hears the contacts of every step. */
static Heard hear_fall(const Scene *s) {
    static_assert(sizeof(MoTechContact) == CONTACT_BYTES, "a contact holds no padding");
    Heard heard = {.digest = MOTECH_STATE_HASH_START};
    for (int step = 0; step < FALL; step++) {
        const int rc = s->api->step(s->world);
        EXPECT_BODIES(s, rc == MOTECH_OK || rc == MOTECH_ERR_FULL);
        heard.full += rc == MOTECH_ERR_FULL;
        MoTechContact list[LISTED] = {0};
        size_t count = 0;
        EXPECT_BODIES(s, s->api->contacts(s->world, list, LISTED, &count) == MOTECH_OK);
        count = count < LISTED ? count : LISTED;
        heard.digest = motech_state_mix(heard.digest, &count, sizeof(count));
        heard.digest = motech_state_mix(heard.digest, list, count * sizeof(list[0]));
        heard.most = count > heard.most ? count : heard.most;
        for (size_t i = 0; i < count; i++) {
            check_contact(s, &list[i], i > 0 ? &list[i - 1] : nullptr);
            heard.speed = fmaxf(heard.speed, list[i].speed);
            heard.impulse = fmaxf(heard.impulse, list[i].impulse);
        }
    }
    return heard;
}

/** Hears a fall in a world of its own that lists so many contacts. */
static Heard hear_world(Scene *s, size_t contacts) {
    Heard heard = {0};
    if (!scene_open(s, PULL, contacts)) {
        return heard;
    }
    hang_balls(s);
    heard = hear_fall(s);
    size_t count = 0;
    const int rc = s->api->contacts(s->world, nullptr, 0, &count);
    EXPECT_BODIES(s, rc == (count > 0 ? MOTECH_ERR_FULL : MOTECH_OK));
    EXPECT_BODIES(s, s->api->contacts(s->world, nullptr, 0, nullptr) == MOTECH_ERR_INVALID);
    s->api->world_destroy(s->world);
    return heard;
}

/** The contacts of a step have the same order and the same bits in every run. */
static void check_contacts(Scene *s) {
    const Heard first = hear_world(s, LISTED);
    const Heard second = hear_world(s, LISTED);
    EXPECT_BODIES(s, first.most == PAIRS && first.full == 0);
    EXPECT_BODIES(s, first.speed > 1.0f && first.impulse > 1.0f);
    EXPECT_BODIES(s, first.digest == second.digest);
    const Heard cut = hear_world(s, 1); /* a short list keeps the first contacts and says so */
    EXPECT_BODIES(s, cut.most == 1 && cut.full > 0);
    const Heard none = hear_world(s, 0);
    EXPECT_BODIES(s, none.most == 0 && none.full == 0);
}

/** The digest of the contacts that a world lists right now. */
static uint64_t listed_now(const Scene *s) {
    MoTechContact list[LISTED] = {0};
    size_t count = 0;
    EXPECT_BODIES(s, s->api->contacts(s->world, list, LISTED, &count) == MOTECH_OK);
    EXPECT_BODIES(s, count > 0);
    return motech_state_mix(MOTECH_STATE_HASH_START, list, sizeof(list));
}

/** A restored world still lists the contacts of its last step and hears the same ones again. */
static void check_contact_replay(const Scene *s, uint8_t *saved) {
    hang_balls(s);
    (void)hear_fall(s);
    size_t size = 0;
    EXPECT_BODIES(s, s->api->state_save(s->world, saved, ROOM, &size) == MOTECH_OK);
    const uint64_t listed = listed_now(s);
    const Heard first = hear_fall(s);
    EXPECT_BODIES(s, s->api->state_restore(s->world, saved, size) == MOTECH_OK);
    EXPECT_BODIES(s, listed_now(s) == listed);
    EXPECT_BODIES(s, hear_fall(s).digest == first.digest);
}

/** Makes a slab with a block on it, a box part and a hull part, and refuses broken ones. */
static MoTechMeshId make_stand(const Scene *s) {
    static const MoTechVec3 block[BLOCK_CORNERS] = {
        {-QUARTER, -QUARTER, -QUARTER}, {QUARTER, -QUARTER, -QUARTER},
        {-QUARTER, QUARTER, -QUARTER},  {QUARTER, QUARTER, -QUARTER},
        {-QUARTER, -QUARTER, QUARTER},  {QUARTER, -QUARTER, QUARTER},
        {-QUARTER, QUARTER, QUARTER},   {QUARTER, QUARTER, QUARTER}};
    MoTechCompoundPart parts[] = {{.kind = MOTECH_PART_BOX,
                                   .surface = SLAB_SURFACE,
                                   .size = {1, QUARTER, HALF},
                                   .rotation = {0, 0, 0, 1}},
                                  {.kind = MOTECH_PART_HULL,
                                   .surface = BLOCK_SURFACE,
                                   .position = {0, HALF, 0},
                                   .rotation = {0, 0, 0, 1},
                                   .points = block,
                                   .point_count = SIDE_CORNERS}};
    MoTechCompoundDesc desc = {parts, 0};
    MoTechMeshId id = 0;
    EXPECT_BODIES(s, s->api->compound_create(s->world, &desc, &id) == MOTECH_ERR_INVALID);
    desc.part_count = 2; /* one side of the block has no volume */
    EXPECT_BODIES(s, s->api->compound_create(s->world, &desc, &id) == MOTECH_ERR_INVALID);
    parts[1].point_count = BLOCK_CORNERS;
    EXPECT_BODIES(s, s->api->compound_create(s->world, &desc, &id) == MOTECH_OK && id != 0);
    return id;
}

/** Adds a body of a compound. */
static MoTechBodyId add_compound(const Scene *s, MoTechMeshId compound, uint32_t motion,
                                 MoTechVec3 at) {
    return scene_add(
        s, (MoTechBodyDesc){
               .shape = MOTECH_SHAPE_COMPOUND, .motion = motion, .mesh = compound, .position = at});
}

/** Reads the parts of a stand at the origin with rays from above and from the side. */
static void check_parts_seen(const Scene *s, MoTechBodyId stand) {
    MoTechRayHit hit = {0};
    MoTechRay ray = {{0, ABOVE, 0}, {0, -1, 0}, ELSEWHERE, 1};
    EXPECT_BODIES(s, s->api->raycast(s->world, &ray, &hit) == 1 && hit.body == stand);
    EXPECT_BODIES(s, hit.surface == BLOCK_SURFACE);
    EXPECT_BODIES(s, within(hit.point.y, HALF + QUARTER, FINE));
    ray.origin.x = HALF;
    EXPECT_BODIES(s, s->api->raycast(s->world, &ray, &hit) == 1 && hit.body == stand);
    EXPECT_BODIES(s, hit.surface == SLAB_SURFACE && within(hit.point.y, QUARTER, FINE));
    /* over the slab and beside the block there is nothing */
    ray = (MoTechRay){{HALF, HALF, -ABOVE}, {0, 0, 1}, ELSEWHERE, 1};
    EXPECT_BODIES(s, s->api->raycast(s->world, &ray, &hit) == 0);
}

/** Reads the parts of a fixed compound and drops the same one on a floor. */
static void check_compounds(const Scene *s) {
    const MoTechMeshId stand = make_stand(s);
    check_parts_seen(s, add_compound(s, stand, MOTECH_MOTION_FIXED, motech_vec3(0, 0, 0)));
    const MoTechCompoundPart slab = {
        .kind = MOTECH_PART_BOX, .size = {APART, HALF, APART}, .rotation = {0, 0, 0, 1}};
    const MoTechCompoundDesc ground = {&slab, 1};
    MoTechMeshId floor = 0;
    EXPECT_BODIES(s, s->api->compound_create(s->world, &ground, &floor) == MOTECH_OK);
    const MoTechBodyId level =
        add_compound(s, floor, MOTECH_MOTION_FIXED, motech_vec3(ELSEWHERE, -HALF, 0));
    const MoTechBodyId fell =
        add_compound(s, stand, MOTECH_MOTION_FREE, motech_vec3(ELSEWHERE, 1, 0));
    scene_steps(s, REST);
    MoTechBodyState state = {0};
    EXPECT_BODIES(s, s->api->body_state(s->world, fell, &state) == MOTECH_OK);
    EXPECT_BODIES(s, within(state.position.y, QUARTER, COARSE) && state.resting == 1);

    EXPECT_BODIES(s, s->api->compound_destroy(s->world, floor) == MOTECH_ERR_READONLY);
    EXPECT_BODIES(s, s->api->body_destroy(s->world, level) == MOTECH_OK);
    EXPECT_BODIES(s, s->api->compound_destroy(s->world, floor) == MOTECH_OK);
    EXPECT_BODIES(s, s->api->compound_destroy(s->world, floor) == MOTECH_ERR_NOT_FOUND);
}

/** Replays joints and contacts of a plugin with a saved state. */
static void check_replays(Scene *s) {
    uint8_t *saved = malloc(ROOM);
    EXPECT_BODIES(s, saved != nullptr);
    if (!saved) {
        return;
    }
    const uint32_t caps = s->api->capabilities;
    if ((caps & MOTECH_PHYSICS_CAP_BODY_JOINTS) != 0 && scene_open(s, 0.0f, 0)) {
        check_joint_replay(s, saved);
        s->api->world_destroy(s->world);
    }
    if ((caps & MOTECH_PHYSICS_CAP_CONTACTS) != 0 && scene_open(s, PULL, LISTED)) {
        check_contact_replay(s, saved);
        s->api->world_destroy(s->world);
    }
    free(saved);
}

void motech_conformance_bodies(MoTechConformance *r, const MoTechPhysicsApi *api) {
    Scene s = {.report = r, .api = api};
    const uint32_t caps = api->capabilities;
    if ((caps & MOTECH_PHYSICS_CAP_BODY_JOINTS) != 0 && scene_open(&s, 0.0f, 0)) {
        check_joints(&s);
        api->world_destroy(s.world);
    }
    if ((caps & MOTECH_PHYSICS_CAP_CONTACTS) != 0) {
        check_contacts(&s);
    }
    if ((caps & MOTECH_PHYSICS_CAP_COMPOUND) != 0 && scene_open(&s, PULL, 0)) {
        check_compounds(&s);
        api->world_destroy(s.world);
    }
    if ((caps & MOTECH_PHYSICS_CAP_SAVE_STATE) != 0) {
        check_replays(&s);
    }
}
