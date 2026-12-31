#include <inttypes.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech/state.h"
#include "motech_jolt.h"

/*
 * Joints between bodies, contacts of a step and compounds on the engine: a tank of a compound hull
 * and a turret, a prop that it crushes, a list of contacts that no thread count changes, saved
 * states with all three, and values that the solver could not survive.
 */

constexpr uint32_t THREADS = 4;
constexpr uint32_t MANY = 96;
constexpr size_t LISTED = 512;
constexpr size_t STATE_BYTES = 1048576;
constexpr float HULL_MASS = 1000.0f;
constexpr float TURRET_MASS = 200.0f;
constexpr float PROP_MASS = 5.0f;
constexpr float GRAVITY = 9.81f;
constexpr float AIM = 1.25f;
constexpr uint32_t HULL_SURFACE = 3;
constexpr uint32_t GLACIS_SURFACE = 4;

static int g_failures;
static int g_checks;
static const MoTechPhysicsApi *g_api;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

static MoTechPhysicsConfig config_of(uint32_t threads, uint32_t steps, size_t contacts) {
    return (MoTechPhysicsConfig){.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                 .tick_rate = {60, MOTECH_NS_PER_SECOND},
                                 .gravity = {0, -GRAVITY, 0},
                                 .max_bodies = 256,
                                 .max_ragdolls = 1,
                                 .threads = threads,
                                 .max_speed = 60,
                                 .max_spin = 25,
                                 .max_kick = 30,
                                 .rest_speed = 0.05f,
                                 .rest_seconds = 0.5f,
                                 .state_bytes = STATE_BYTES,
                                 .collision_steps = steps,
                                 .max_contacts = contacts};
}

static MoTechPhysicsWorld *open_world(uint32_t threads, uint32_t steps, size_t contacts) {
    const MoTechPhysicsConfig config = config_of(threads, steps, contacts);
    MoTechPhysicsWorld *world = nullptr;
    CHECK(g_api->world_create(g_api->self, &config, &world) == MOTECH_OK);
    if (!world) {
        exit(1);
    }
    return world;
}

static uint64_t hash_of(MoTechPhysicsWorld *world) {
    uint64_t hash = 0;
    CHECK(g_api->state_hash(world, &hash) == MOTECH_OK);
    return hash;
}

static void run(MoTechPhysicsWorld *world, int ticks) {
    for (int i = 0; i < ticks; i++) {
        CHECK(g_api->step(world) == MOTECH_OK);
    }
}

/* A box at a place, FREE with a mass and else FIXED. */
static MoTechBodyDesc box_of(MoTechVec3 half, MoTechVec3 at, float mass) {
    return (MoTechBodyDesc){.shape = MOTECH_SHAPE_BOX,
                            .motion = mass > 0 ? MOTECH_MOTION_FREE : MOTECH_MOTION_FIXED,
                            .size = half,
                            .position = at,
                            .rotation = {0, 0, 0, 1},
                            .mass = mass,
                            .friction = 0.6f,
                            .group = 1,
                            .mask = 1};
}

static MoTechBodyId add(MoTechPhysicsWorld *world, const MoTechBodyDesc *desc) {
    MoTechBodyId id = 0;
    CHECK(g_api->body_create(world, desc, &id) == MOTECH_OK);
    return id;
}

static MoTechBodyState state_of(MoTechPhysicsWorld *world, MoTechBodyId id) {
    MoTechBodyState state = {0};
    CHECK(g_api->body_state(world, id, &state) == MOTECH_OK);
    return state;
}

static MoTechBodyJointState joint_of(MoTechPhysicsWorld *world, MoTechBodyJointId id) {
    MoTechBodyJointState state = {0};
    CHECK(g_api->joint_state(world, id, &state) == MOTECH_OK);
    return state;
}

/* The contact of two bodies in the last step, or one without bodies. */
static MoTechContact contact_of(MoTechPhysicsWorld *world, MoTechBodyId x, MoTechBodyId y) {
    static MoTechContact list[LISTED];
    size_t count = 0;
    CHECK(g_api->contacts(world, list, LISTED, &count) == MOTECH_OK);
    for (size_t i = 0; i < count; i++) {
        if ((list[i].body_a == x && list[i].body_b == y) ||
            (list[i].body_a == y && list[i].body_b == x)) {
            return list[i];
        }
    }
    return (MoTechContact){0};
}

typedef struct Tank {
    MoTechMeshId shape;
    MoTechBodyId floor, hull, turret;
    MoTechBodyJointId ring;
} Tank;

/* A hull of a box and a sloped front, and a turret on a ring that turns around the up axis. */
static Tank make_tank(MoTechPhysicsWorld *world, float height) {
    Tank tank = {0};
    static const MoTechVec3 front[] = {{0, -0.5f, -1}, {0, -0.5f, 1},  {0, 0.5f, -1},
                                       {0, 0.5f, 1},   {1, -0.5f, -1}, {1, -0.5f, 1}};
    const MoTechCompoundPart parts[] = {{.kind = MOTECH_PART_BOX,
                                         .surface = HULL_SURFACE,
                                         .size = {2, 0.5f, 1},
                                         .rotation = {0, 0, 0, 1}},
                                        {.kind = MOTECH_PART_HULL,
                                         .surface = GLACIS_SURFACE,
                                         .position = {2, 0, 0},
                                         .rotation = {0, 0, 0, 1},
                                         .points = front,
                                         .point_count = 6}};
    const MoTechCompoundDesc desc = {parts, 2};
    CHECK(g_api->compound_create(world, &desc, &tank.shape) == MOTECH_OK);
    MoTechBodyDesc body = box_of(motech_vec3(50, 0.5f, 50), motech_vec3(0, -0.5f, 0), 0);
    tank.floor = add(world, &body);
    body = box_of(motech_vec3(0, 0, 0), motech_vec3(0, height, 0), HULL_MASS);
    body.shape = MOTECH_SHAPE_COMPOUND;
    body.mesh = tank.shape;
    tank.hull = add(world, &body);
    body = box_of(motech_vec3(0.7f, 0.3f, 0.7f), motech_vec3(0, height + 0.8f, 0), TURRET_MASS);
    tank.turret = add(world, &body);
    const float half = 0.70710678f; /* turns x to y */
    const MoTechBodyJointDesc ring = {.kind = MOTECH_BODY_JOINT_HINGE,
                                      .body_a = tank.hull,
                                      .body_b = tank.turret,
                                      .frame_a = {{0, 0.5f, 0}, {0, 0, half, half}},
                                      .frame_b = {{0, -0.3f, 0}, {0, 0, half, half}},
                                      .min = -MOTECH_HINGE_FREE,
                                      .max = MOTECH_HINGE_FREE};
    CHECK(g_api->joint_create(world, &ring, &tank.ring) == MOTECH_OK);
    return tank;
}

/* The turret turns to its aim and stays on a hull that is pushed forward. */
static void test_tank(void) {
    MoTechPhysicsWorld *world = open_world(1, 1, LISTED);
    const Tank tank = make_tank(world, 0.6f);
    const MoTechBodyJointDrive aim = {MOTECH_BODY_DRIVE_PLACE, AIM, 4, 1, 1.0e5f};
    CHECK(g_api->joint_drive(world, tank.ring, &aim) == MOTECH_OK);
    run(world, 120);
    MoTechBodyState hull = state_of(world, tank.hull);
    MoTechBodyState turret = state_of(world, tank.turret);
    CHECK(fabsf(joint_of(world, tank.ring).place - AIM) < 0.01f);
    CHECK(fabsf(hull.position.y - 0.5f) < 0.02f);
    CHECK(fabsf(turret.position.y - hull.position.y - 0.8f) < 0.02f);
    /* the turret rests on its ring and is no contact of the hull, and the floor carries both */
    CHECK(contact_of(world, tank.hull, tank.turret).body_a == 0);
    const float start = hull.position.x;
    for (int i = 0; i < 60; i++) {
        const MoTechVec3 push = motech_vec3(400, 0, 0);
        CHECK(g_api->body_impulse(world, tank.hull, push, nullptr) == MOTECH_OK);
        run(world, 1);
    }
    hull = state_of(world, tank.hull);
    turret = state_of(world, tank.turret);
    CHECK(hull.position.x > start + 1.0f);
    CHECK(fabsf(turret.position.x - hull.position.x) < 0.05f);
    CHECK(fabsf(joint_of(world, tank.ring).place - AIM) < 0.05f);

    MoTechRayHit hit = {0};
    MoTechRay ray = {{hull.position.x + 6, 0.2f, 0}, {-1, 0, 0}, 20, 1};
    CHECK(g_api->raycast(world, &ray, &hit) == 1 && hit.body == tank.hull);
    CHECK(hit.surface == GLACIS_SURFACE);
    ray = (MoTechRay){{hull.position.x - 6, 0.2f, 0}, {1, 0, 0}, 20, 1};
    CHECK(g_api->raycast(world, &ray, &hit) == 1 && hit.surface == HULL_SURFACE);
    /* a hull shape beside the origin of its body probes where the body would stand */
    MoTechBodyDesc probe = box_of(motech_vec3(0, 0, 0), motech_vec3(20, 0.4f, 0), 1);
    probe.shape = MOTECH_SHAPE_COMPOUND;
    probe.mesh = tank.shape;
    MoTechOverlap over = {0};
    CHECK(g_api->overlap(world, &probe, &over) == 1 && over.body == tank.floor);
    CHECK(fabsf(over.depth - 0.1f) < 0.01f);
    probe.mesh = 77;
    CHECK(g_api->overlap(world, &probe, &over) == MOTECH_ERR_NOT_FOUND);
    CHECK(g_api->mesh_destroy(world, tank.shape) == MOTECH_ERR_NOT_FOUND); /* it is no mesh */
    CHECK(g_api->body_destroy(world, tank.hull) == MOTECH_OK);
    CHECK(g_api->joint_destroy(world, tank.ring) == MOTECH_ERR_NOT_FOUND);
    run(world, 60); /* the turret falls alone */
    CHECK(state_of(world, tank.turret).position.y < 0.35f);
    g_api->world_destroy(world);
}

/* The push up on the tank that the last step lists, from the prop and from the floor. */
static float listed_push(MoTechPhysicsWorld *world, const Tank *tank, MoTechBodyId prop) {
    const MoTechBodyId under[] = {prop, tank->floor};
    float push = 0;
    for (size_t i = 0; i < 2; i++) {
        const MoTechContact c = contact_of(world, under[i], tank->hull);
        push += c.impulse * (c.body_a == tank->hull ? -c.normal.y : c.normal.y);
        CHECK(c.body_a == 0 ||
              (c.body_a == tank->hull ? c.surface_a : c.surface_b) >= HULL_SURFACE);
    }
    return push;
}

/* A prop under the tank feels the weight of both bodies. In every step the list holds the very push
 * that the momentum of the tank asks for, and the first touch shows the speed of the fall. */
static void test_crush(void) {
    MoTechPhysicsWorld *world = open_world(1, 1, LISTED);
    MoTechBodyDesc body = box_of(motech_vec3(1.5f, 0.2f, 0.9f), motech_vec3(0, 0.2f, 0), PROP_MASS);
    const MoTechBodyId prop = add(world, &body);
    const Tank tank = make_tank(world, 1.2f);
    const float weight = (HULL_MASS + TURRET_MASS) * GRAVITY / 60;
    float before = 0;
    float fastest = 0;
    float listed = 0;
    float owed = 0;
    float worst = 0;
    int heard = 0;
    for (int i = 0; i < 60; i++) {
        run(world, 1);
        const float now = HULL_MASS * state_of(world, tank.hull).velocity.y +
                          TURRET_MASS * state_of(world, tank.turret).velocity.y;
        const float push = listed_push(world, &tank, prop);
        const float want = now - before + weight;
        before = now;
        worst = fmaxf(worst, fabsf(push - want));
        listed += push;
        owed += want;
        fastest = fmaxf(fastest, contact_of(world, prop, tank.hull).speed);
        heard += contact_of(world, prop, tank.hull).body_a != 0 ? 1 : 0;
    }
    (void)printf("crush: %d steps, a push of %.1f listed and %.1f owed, the worst step %.1f off, "
                 "a weight of %.1f\n",
                 heard, (double)listed, (double)owed, (double)worst, (double)weight);
    CHECK(heard > 40);
    CHECK(fastest > 1.5f && fastest < 3.0f); /* it fell 0.3 units */
    CHECK(fabsf(listed - owed) < 0.02f * owed);
    CHECK(worst < 0.25f * weight);
    g_api->world_destroy(world);
}

/* A moved hull tells of the wall that it meets, a sweep of what it struck, and four collision steps
 * add up to one step. */
static void test_ram(uint32_t steps) {
    MoTechPhysicsWorld *world = open_world(1, steps, LISTED);
    MoTechBodyDesc body = box_of(motech_vec3(1, 1, 1), motech_vec3(3, 5, 0), 0);
    const MoTechBodyId wall = add(world, &body);
    body = box_of(motech_vec3(1, 1, 1), motech_vec3(0, 5, 0), 0);
    body.motion = MOTECH_MOTION_MOVED;
    const MoTechBodyId ram = add(world, &body);
    MoTechContact met = {0};
    for (int i = 1; i <= 15; i++) {
        const MoTechPose to = {{0.1f * (float)i, 5, 0}, {0, 0, 0, 1}};
        CHECK(g_api->body_move(world, ram, &to) == MOTECH_OK);
        run(world, 1);
        met = contact_of(world, wall, ram);
        CHECK((met.body_a != 0) == (i >= 11) || i == 10);
    }
    CHECK(fabsf(met.speed - 6.0f) < 0.1f && met.impulse == 0.0f);

    body = box_of(motech_vec3(0.05f, 0.05f, 0.05f), motech_vec3(0, 20, 0), 1);
    body.shape = MOTECH_SHAPE_SPHERE;
    body.velocity = motech_vec3(50, 0, 0);
    body.bounce = 1;
    body.fast = 1;
    const MoTechBodyId shell = add(world, &body);
    body = box_of(motech_vec3(0.02f, 2, 2), motech_vec3(3, 20, 0), 0);
    const MoTechBodyId plate = add(world, &body);
    MoTechContact struck = {0};
    int touches = 0;
    float push = 0;
    for (int i = 0; i < 10; i++) {
        run(world, 1);
        const MoTechContact now = contact_of(world, shell, plate);
        touches += now.body_a != 0 ? 1 : 0;
        push += now.impulse;
        struck = now.speed > struck.speed ? now : struck;
    }
    (void)printf("ram: %" PRIu32 " collision steps, a shell heard in %d steps at %.1f with a push "
                 "of %.1f\n",
                 steps, touches, (double)struck.speed, (double)push);
    CHECK(touches > 0 && struck.speed > 49.0f && struck.speed < 51.0f);
    CHECK(push > 95.0f && push < 105.0f); /* it bounces back as fast as it came */
    g_api->world_destroy(world);
}

/* A pile of boxes, enough awake bodies that a step is shared, with every contact in one digest. */
static uint64_t play_pile(uint32_t threads, uint32_t steps, size_t contacts, uint64_t *hash) {
    MoTechPhysicsWorld *world = open_world(threads, steps, contacts);
    MoTechBodyDesc body = box_of(motech_vec3(20, 0.5f, 20), motech_vec3(0, -0.5f, 0), 0);
    (void)add(world, &body);
    for (uint32_t i = 0; i < MANY; i++) {
        const float x = 0.45f * (float)(i % 4);
        const float z = 0.45f * (float)(i / 4 % 4);
        body = box_of(motech_vec3(0.25f, 0.25f, 0.25f),
                      motech_vec3(x, 0.3f + 0.6f * (float)(i / 16), z), 1.0f + (float)(i % 3));
        (void)add(world, &body);
    }
    uint64_t digest = MOTECH_STATE_HASH_START;
    size_t most = 0;
    static MoTechContact list[LISTED];
    for (int tick = 0; tick < 90; tick++) {
        size_t count = 0;
        run(world, 1);
        CHECK(g_api->contacts(world, list, LISTED, &count) == MOTECH_OK);
        for (size_t i = 0; i < count; i++) {
            const bool after =
                i == 0 || list[i - 1].body_a < list[i].body_a ||
                (list[i - 1].body_a == list[i].body_a && list[i - 1].body_b < list[i].body_b);
            CHECK(after && list[i].body_a < list[i].body_b);
        }
        digest = motech_state_mix(digest, &count, sizeof(count));
        digest = motech_state_mix(digest, list, count * sizeof(list[0]));
        most = count > most ? count : most;
    }
    CHECK(contacts == 0 ? most == 0 : most > MANY);
    *hash = hash_of(world);
    g_api->world_destroy(world);
    return digest;
}

/* The list has the same order and the same bits for every thread count, and does not change what
 * the world does. */
static void test_contact_order(uint32_t steps) {
    uint64_t alone = 0;
    uint64_t shared = 0;
    uint64_t deaf = 0;
    const uint64_t first = play_pile(1, steps, LISTED, &alone);
    CHECK(play_pile(1, steps, LISTED, &shared) == first && alone == shared);
    CHECK(play_pile(THREADS, steps, LISTED, &shared) == first && alone == shared);
    (void)play_pile(1, steps, 0, &deaf);
    CHECK(steps != 1 || deaf == alone);
    (void)printf("contacts: %" PRIu32 " collision steps, digest %016" PRIx64 "\n", steps, first);
}

/* A weld, a slider as a spring and the friction of a hinge. */
static void test_joint_kinds(void) {
    MoTechPhysicsWorld *world = open_world(1, 1, 0);
    MoTechBodyDesc body = box_of(motech_vec3(0.5f, 0.5f, 0.5f), motech_vec3(0, 10, 0), 0);
    const MoTechBodyId post = add(world, &body);
    body = box_of(motech_vec3(0.5f, 0.5f, 0.5f), motech_vec3(1, 10, 0), 10);
    const MoTechBodyId arm = add(world, &body);
    MoTechBodyJointDesc joint = {.kind = MOTECH_BODY_JOINT_FIXED,
                                 .body_a = post,
                                 .body_b = arm,
                                 .frame_a = {{0.5f, 0, 0}, {0, 0, 0, 1}},
                                 .frame_b = {{-0.5f, 0, 0}, {0, 0, 0, 1}}};
    MoTechBodyJointId weld = 0;
    CHECK(g_api->joint_create(world, &joint, &weld) == MOTECH_OK);
    body.position = motech_vec3(0, 8, 0);
    const MoTechBodyId wheel = add(world, &body);
    const float half = 0.70710678f; /* turns x to y */
    joint = (MoTechBodyJointDesc){.kind = MOTECH_BODY_JOINT_SLIDER,
                                  .body_a = post,
                                  .body_b = wheel,
                                  .frame_a = {{0, -2, 0}, {0, 0, half, half}},
                                  .frame_b = {{0, 0, 0}, {0, 0, half, half}},
                                  .min = -1,
                                  .max = 1};
    MoTechBodyJointId strut = 0;
    CHECK(g_api->joint_create(world, &joint, &strut) == MOTECH_OK);
    const MoTechBodyJointDrive spring = {MOTECH_BODY_DRIVE_PLACE, 0, 2, 0.7f, 1.0e6f};
    CHECK(g_api->joint_drive(world, strut, &spring) == MOTECH_OK);
    CHECK(g_api->joint_drive(world, weld, &spring) == MOTECH_ERR_INVALID);
    run(world, 180);
    const MoTechBodyState held = state_of(world, arm);
    CHECK(fabsf(held.position.x - 1) < 0.01f && fabsf(held.position.y - 10) < 0.01f);
    CHECK(joint_of(world, weld).place == 0 && joint_of(world, weld).speed == 0);
    /* a spring of 2 hertz sinks by gravity over the square of its turn rate */
    const float sunk = -GRAVITY / (12.566371f * 12.566371f);
    CHECK(fabsf(joint_of(world, strut).place - sunk) < 0.01f);
    CHECK(g_api->joint_destroy(world, weld) == MOTECH_OK);
    run(world, 30);
    CHECK(state_of(world, arm).position.y < 9.5f); /* it slept, and now it falls */

    MoTechBodyMatter matter = {.mass = 1.0e9f, .friction = 0.5f};
    CHECK(g_api->body_set_matter(world, arm, &matter) == MOTECH_OK);
    CHECK(g_api->body_set_matter(world, wheel, &matter) == MOTECH_ERR_INVALID); /* it is tied */
    joint.body_a = post;
    joint.body_b = arm;
    CHECK(g_api->joint_create(world, &joint, &weld) == MOTECH_ERR_INVALID);
    joint.body_b = post + 1000;
    CHECK(g_api->joint_create(world, &joint, &weld) == MOTECH_ERR_NOT_FOUND);
    g_api->world_destroy(world);
}

/* Gives an altered state the digest that it claims, as a forger would. */
static void seal(uint8_t *state, size_t size) {
    constexpr size_t digest_at = 40;
    const uint64_t zero = 0;
    memcpy(state + digest_at, &zero, sizeof(zero));
    const uint64_t digest = motech_state_mix(MOTECH_STATE_HASH_START, state, size);
    memcpy(state + digest_at, &digest, sizeof(digest));
}

/* Where the engine section of a state keeps the live floats of a moving body, as the place of the
 * first byte, or 0. The place of a body stands right before its rotation and its velocity, and
 * comes before the centers of its sleep spheres, which may hold the same bytes. */
static size_t live_body_at(const uint8_t *state, size_t size, MoTechVec3 position) {
    for (size_t at = 0; at + sizeof(position) <= size; at++) {
        if (memcmp(state + at, &position, sizeof(position)) == 0) {
            return at;
        }
    }
    return 0;
}

/* A forged float that is finite but far past any world, or a rotation that is no unit, is refused
 * before the world changes. */
static void test_forged_numbers(MoTechPhysicsWorld *world, const uint8_t *state, size_t size,
                                MoTechVec3 position) {
    static uint8_t copy[STATE_BYTES];
    /* the floats from the place of a body on: place, rotation, velocity, spin, force, torque, three
     * spheres of a center and a radius, and the time that it has been still */
    static const struct {
        size_t at;
        float value;
    } forged[] = {{0, 3.0e38f},   {0, -1.0e30f}, {6, 1.02f},    {7, 3.0e38f},
                  {10, -3.0e38f}, {13, 1.0e30f}, {16, 1.0e30f}, {19, 3.0e38f},
                  {22, -1.0f},    {22, 1.0e30f}, {31, -1.0f},   {31, NAN}};
    const size_t body = live_body_at(state, size, position);
    CHECK(body != 0);
    const uint64_t live = hash_of(world);
    for (size_t i = 0; i < sizeof(forged) / sizeof(forged[0]); i++) {
        memcpy(copy, state, size);
        memcpy(copy + body + forged[i].at * sizeof(float), &forged[i].value, sizeof(float));
        seal(copy, size);
        CHECK(g_api->state_restore(world, copy, size) == MOTECH_ERR_FORMAT);
        CHECK(hash_of(world) == live);
    }
    /* the byte before the place says that the body is awake, and only a body without velocity and
     * spin may be asleep */
    memcpy(copy, state, size);
    copy[body - 1] = 0;
    seal(copy, size);
    CHECK(g_api->state_restore(world, copy, size) == MOTECH_ERR_FORMAT);
    CHECK(hash_of(world) == live);
}

/* A state with joints, contacts and a compound comes back in a world that lost them, in an empty
 * one with the same content, and never when a forger changed it into something that cannot be. */
static void test_saved(void) {
    static uint8_t state[STATE_BYTES];
    static uint8_t copy[STATE_BYTES];
    MoTechPhysicsWorld *world = open_world(1, 1, LISTED);
    const Tank tank = make_tank(world, 0.55f);
    MoTechBodyJointDrive drive = {MOTECH_BODY_DRIVE_SPEED, 1, 0, 0, 1.0e5f};
    CHECK(g_api->joint_drive(world, tank.ring, &drive) == MOTECH_OK);
    run(world, 20);
    size_t size = 0;
    CHECK(g_api->state_save(world, state, sizeof(state), &size) == MOTECH_OK);
    const uint64_t before = hash_of(world);
    const MoTechVec3 turret_at = state_of(world, tank.turret).position;
    const MoTechContact floor = contact_of(world, tank.floor, tank.hull);
    CHECK(floor.body_a != 0);
    run(world, 40);
    const uint64_t end = hash_of(world);
    test_forged_numbers(world, state, size, turret_at);

    CHECK(g_api->body_destroy(world, tank.turret) == MOTECH_OK);
    drive.target = -3;
    run(world, 5);
    CHECK(g_api->state_restore(world, state, size) == MOTECH_OK);
    CHECK(hash_of(world) == before);
    const MoTechContact again = contact_of(world, tank.floor, tank.hull);
    CHECK(motech_state_mix(1, &again, sizeof(again)) == motech_state_mix(1, &floor, sizeof(floor)));
    CHECK(g_api->joint_drive(world, tank.ring, &drive) == MOTECH_OK);
    run(world, 5);
    CHECK(g_api->state_restore(world, state, size) == MOTECH_OK && hash_of(world) == before);
    run(world, 40);
    CHECK(hash_of(world) == end);

    MoTechPhysicsWorld *twin = open_world(1, 1, LISTED);
    CHECK(g_api->state_restore(twin, state, size) == MOTECH_ERR_FORMAT); /* no compound here */
    const Tank other = make_tank(twin, 3);
    CHECK(other.shape == tank.shape);
    run(twin, 7);
    CHECK(g_api->state_restore(twin, state, size) == MOTECH_OK && hash_of(twin) == before);
    run(twin, 40);
    CHECK(hash_of(twin) == end);
    g_api->world_destroy(twin);
    twin = open_world(1, 1, 0); /* a world that lists none has no room for the contacts */
    CHECK(g_api->state_restore(twin, state, size) == MOTECH_ERR_FULL);
    g_api->world_destroy(twin);

    int refused = 0;
    int taken = 0;
    for (size_t bit = 0; bit < size * 8; bit++) {
        memcpy(copy, state, size);
        copy[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        CHECK(g_api->state_restore(world, copy, size) != MOTECH_OK);
        seal(copy, size);
        if (g_api->state_restore(world, copy, size) == MOTECH_OK) {
            taken++;
            (void)g_api->step(world); /* what it lets in, it can play */
            CHECK(g_api->state_restore(world, state, size) == MOTECH_OK);
        } else {
            refused++;
        }
    }
    CHECK(g_api->state_restore(world, state, size) == MOTECH_OK);
    run(world, 40);
    CHECK(hash_of(world) == end);
    (void)printf("saved: %zu bytes, %d forged bits refused and %d taken\n", size, refused, taken);
    CHECK(refused > 0 && taken > 0);
    g_api->world_destroy(world);
}

/* Bodies at the ends of what a joint takes, torn apart under the strongest drive, stay finite. */
static void test_hostile_joints(void) {
    static const float masses[] = {0.1f, 1.0e6f};
    static const float extents[] = {0.02f, 200.0f};
    for (uint32_t pick = 0; pick < 64; pick++) {
        MoTechPhysicsWorld *world = open_world(1, 1, LISTED);
        const float one = extents[pick >> 2 & 1u];
        const float two = extents[pick >> 3 & 1u];
        MoTechBodyDesc body =
            box_of(motech_vec3(one, one, one), motech_vec3(0, 0, 0), masses[pick & 1u]);
        const MoTechBodyId a = add(world, &body);
        body = box_of(motech_vec3(two, two, two), motech_vec3(30, 5, 0), masses[pick >> 1 & 1u]);
        const MoTechBodyId b = add(world, &body);
        const bool slides = (pick >> 4 & 1u) != 0;
        const float most = slides ? 1000.0f : 1.0f;
        const MoTechBodyJointDesc desc = {.kind = slides ? MOTECH_BODY_JOINT_SLIDER
                                                         : MOTECH_BODY_JOINT_HINGE,
                                          .body_a = a,
                                          .body_b = b,
                                          .frame_a = {{one, 0, 0}, {0, 0, 0, 1}},
                                          .frame_b = {{-two, 0, 0}, {0, 0, 0, 1}},
                                          .min = -most,
                                          .max = most,
                                          .friction = 1.0e12f};
        MoTechBodyJointId joint = 0;
        CHECK(g_api->joint_create(world, &desc, &joint) == MOTECH_OK);
        const bool speeds = (pick >> 5 & 1u) != 0;
        const MoTechBodyJointDrive drive = {speeds ? MOTECH_BODY_DRIVE_SPEED
                                                   : MOTECH_BODY_DRIVE_PLACE,
                                            1.0e4f, 1.0e6f, 1.0e6f, 1.0e12f};
        CHECK(g_api->joint_drive(world, joint, &drive) == MOTECH_OK);
        for (int i = 0; i < 60; i++) {
            const int rc = g_api->step(world);
            CHECK(rc == MOTECH_OK);
        }
        const MoTechBodyState x = state_of(world, a);
        const MoTechBodyState y = state_of(world, b);
        CHECK(isfinite(motech_vec3_length(x.position)) && isfinite(motech_vec3_length(y.position)));
        CHECK(isfinite(joint_of(world, joint).place) && isfinite(joint_of(world, joint).speed));
        g_api->world_destroy(world);
    }
}

/* Content that the engine cannot hold, a bone in a joint, and a full world are refused. */
static void test_refusals(void) {
    MoTechPhysicsWorld *world = open_world(1, 1, LISTED);
    const MoTechVec3 flat[] = {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}, {0.5f, 0, 0.5f}};
    MoTechCompoundPart part = {
        .kind = MOTECH_PART_HULL, .rotation = {0, 0, 0, 1}, .points = flat, .point_count = 5};
    const MoTechCompoundDesc desc = {&part, 1};
    MoTechMeshId id = 0;
    CHECK(g_api->compound_create(world, &desc, &id) == MOTECH_ERR_INVALID);
    part = (MoTechCompoundPart){.kind = MOTECH_PART_BOX,
                                .size = {1, 1, 1},
                                .position = {1.0e7f, 0, 0},
                                .rotation = {0, 0, 0, 1}};
    CHECK(g_api->compound_create(world, &desc, &id) == MOTECH_ERR_INVALID);
    part.position.x = 2; /* one part beside the origin is a compound too */
    CHECK(g_api->compound_create(world, &desc, &id) == MOTECH_OK);
    MoTechBodyDesc body = box_of(motech_vec3(0, 0, 0), motech_vec3(0, 5, 0), 0);
    body.shape = MOTECH_SHAPE_COMPOUND;
    body.mesh = id;
    const MoTechBodyId beside = add(world, &body);
    const MoTechRay ray = {{2, 9, 0}, {0, -1, 0}, 9, 1};
    MoTechRayHit hit = {0};
    CHECK(g_api->raycast(world, &ray, &hit) == 1 && hit.body == beside && hit.surface == 0);
    /* a rotation near the farthest from a unit that the contract allows, past what the engine takes */
    MoTechBodyDesc leaning = box_of(motech_vec3(1, 1, 1), motech_vec3(20, 5, 0), 1);
    leaning.rotation.w = 1.0004f;
    const MoTechBodyId leant = add(world, &leaning);
    run(world, 1);
    CHECK(fabsf(state_of(world, leant).rotation.w - 1.0f) < 1.0e-5f);
    body.mesh = id + 1;
    MoTechBodyId none = 0;
    CHECK(g_api->body_create(world, &body, &none) == MOTECH_ERR_NOT_FOUND);

    const MoTechRagdollJoint hips = {
        .bone = "hips",
        .parent = -1,
        .body = box_of(motech_vec3(0.2f, 0.2f, 0.2f), motech_vec3(9, 5, 0), 5)};
    const MoTechRagdollDesc doll = {&hips, 1};
    MoTechRagdollId rag = 0;
    MoTechBodyId bone = 0;
    CHECK(g_api->ragdoll_create(world, &doll, &rag) == MOTECH_OK);
    CHECK(g_api->ragdoll_bone(world, rag, "hips", &bone) == MOTECH_OK);
    const MoTechBodyJointDesc tie = {.kind = MOTECH_BODY_JOINT_FIXED,
                                     .body_a = beside,
                                     .body_b = bone,
                                     .frame_a = {{0, 0, 0}, {0, 0, 0, 1}},
                                     .frame_b = {{0, 0, 0}, {0, 0, 0, 1}}};
    MoTechBodyJointId joint = 0;
    CHECK(g_api->joint_create(world, &tie, &joint) == MOTECH_ERR_INVALID);
    size_t count = 0;
    CHECK(g_api->contacts(nullptr, nullptr, 0, &count) == MOTECH_ERR_INVALID);
    CHECK(g_api->contacts(world, nullptr, 1, &count) == MOTECH_ERR_INVALID);
    g_api->world_destroy(world);

    MoTechPhysicsConfig old = config_of(1, 1, SIZE_MAX);
    old.table.struct_size = offsetof(MoTechPhysicsConfig, max_contacts); /* a shorter config */
    CHECK(g_api->world_create(g_api->self, &old, &world) == MOTECH_OK);
    run(world, 1);
    CHECK(g_api->contacts(world, nullptr, 0, &count) == MOTECH_OK && count == 0);
    g_api->world_destroy(world);
}

int main(void) {
    MoTechJolt *plugin = nullptr;
    CHECK(motech_jolt_create(&plugin) == MOTECH_OK);
    g_api = motech_jolt_api(plugin);
    if (!g_api) {
        return 1;
    }
    constexpr uint32_t parts =
        MOTECH_PHYSICS_CAP_BODY_JOINTS | MOTECH_PHYSICS_CAP_CONTACTS | MOTECH_PHYSICS_CAP_COMPOUND;
    CHECK((g_api->capabilities & parts) == parts);
    CHECK(motech_physics_api_check(g_api) == MOTECH_OK);
    test_tank();
    test_crush();
    test_ram(1);
    test_ram(4);
    test_contact_order(1);
    test_contact_order(3);
    test_joint_kinds();
    test_saved();
    test_hostile_joints();
    test_refusals();
    motech_jolt_destroy(plugin);
    (void)printf("test_parts: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
