#ifndef MOTECH_JOLT_PEOPLE_H
#define MOTECH_JOLT_PEOPLE_H

#include <math.h>
#include <string.h>

#include "motech/physics.h"
#include "motech/ragdoll_anatomy.h"

/* The person and the level that the plugin test drops and the bench measures. */

constexpr size_t BONES = 11;

/* A rotation whose x axis is `x` and whose y axis is `y`. Both are unit and perpendicular. */
static inline MoTechQuat basis(MoTechVec3 x, MoTechVec3 y) {
    MoTechVec3 z = motech_vec3_cross(x, y);
    float trace = x.x + y.y + z.z;
    if (trace > 0.0f) {
        return motech_quat_normalize(motech_quat(y.z - z.y, z.x - x.z, x.y - y.x, trace + 1.0f));
    }
    if (x.x > y.y && x.x > z.z) {
        return motech_quat_normalize(
            motech_quat(1.0f + x.x - y.y - z.z, y.x + x.y, z.x + x.z, y.z - z.y));
    }
    if (y.y > z.z) {
        return motech_quat_normalize(
            motech_quat(y.x + x.y, 1.0f + y.y - x.x - z.z, z.y + y.z, z.x - x.z));
    }
    return motech_quat_normalize(
        motech_quat(z.x + x.z, z.y + y.z, 1.0f + z.z - x.x - y.y, x.y - y.x));
}

/* A unit vector perpendicular to `axis`. */
static inline MoTechVec3 beside(MoTechVec3 axis) {
    MoTechVec3 pick = fabsf(axis.y) > 0.9f ? motech_vec3(1, 0, 0) : motech_vec3(0, 1, 0);
    float along = motech_vec3_dot(pick, axis);
    return motech_vec3_normalize(motech_vec3_sub(pick, motech_vec3_scale(axis, along)));
}

/* One limb as a capsule between two points. */
typedef struct Limb {
    const char *name;
    int32_t parent;
    MoTechVec3 from;
    MoTechVec3 to;
    float radius;
    float mass;
    MoTechVec3 anchor;
    uint32_t anatomy;
} Limb;

/* 11 capsules and 73 kg, standing with its arms out, x to its left, y up, z to its front. */
static const Limb PERSON[BONES] = {
    {"hips", -1, {-0.07f, 1, 0}, {0.07f, 1, 0}, 0.13f, 12, {0, 0, 0}, 0},
    {"chest", 0, {0, 1.22f, 0}, {0, 1.42f, 0}, 0.15f, 22, {0, 1.12f, 0}, MOTECH_ANATOMY_SPINE},
    {"head", 1, {0, 1.62f, 0}, {0, 1.7f, 0}, 0.1f, 5.5f, {0, 1.54f, 0}, MOTECH_ANATOMY_NECK},
    {"arm_l",
     1,
     {0.24f, 1.42f, 0},
     {0.44f, 1.42f, 0},
     0.05f,
     5.5f,
     {0.2f, 1.42f, 0},
     MOTECH_ANATOMY_SHOULDER},
    {"hand_l",
     3,
     {0.52f, 1.42f, 0},
     {0.8f, 1.42f, 0},
     0.045f,
     2,
     {0.48f, 1.42f, 0},
     MOTECH_ANATOMY_ELBOW},
    {"arm_r",
     1,
     {-0.24f, 1.42f, 0},
     {-0.44f, 1.42f, 0},
     0.05f,
     5.5f,
     {-0.2f, 1.42f, 0},
     MOTECH_ANATOMY_SHOULDER},
    {"hand_r",
     5,
     {-0.52f, 1.42f, 0},
     {-0.8f, 1.42f, 0},
     0.045f,
     2,
     {-0.48f, 1.42f, 0},
     MOTECH_ANATOMY_ELBOW},
    {"leg_l",
     0,
     {0.09f, 0.87f, 0},
     {0.09f, 0.55f, 0},
     0.075f,
     8,
     {0.09f, 0.92f, 0},
     MOTECH_ANATOMY_HIP},
    {"foot_l",
     7,
     {0.09f, 0.45f, 0},
     {0.09f, 0.08f, 0},
     0.06f,
     4.5f,
     {0.09f, 0.5f, 0},
     MOTECH_ANATOMY_KNEE},
    {"leg_r",
     0,
     {-0.09f, 0.87f, 0},
     {-0.09f, 0.55f, 0},
     0.075f,
     8,
     {-0.09f, 0.92f, 0},
     MOTECH_ANATOMY_HIP},
    {"foot_r",
     9,
     {-0.09f, 0.45f, 0},
     {-0.09f, 0.08f, 0},
     0.06f,
     4.5f,
     {-0.09f, 0.5f, 0},
     MOTECH_ANATOMY_KNEE},
};

/* The direction of a limb from its start to its end. */
static inline MoTechVec3 way_of(const Limb *limb) {
    return motech_vec3_normalize(motech_vec3_sub(limb->to, limb->from));
}

/* Ties a limb of a person to its parent the way its anatomy says. */
static inline bool people_tie(MoTechRagdollJoint out[BONES], size_t index) {
    const Limb *limb = &PERSON[index];
    const MoTechBodyDesc *upper = &out[limb->parent].body;
    const MoTechTrunk trunk = {{limb->anchor.x < 0 ? -1.0f : 1.0f, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    MoTechJointPlace place = {.anatomy = limb->anatomy,
                              .parent = {upper->position, upper->rotation},
                              .child = {out[index].body.position, out[index].body.rotation},
                              .pivot = limb->anchor,
                              .bone = way_of(limb)};
    return motech_joint_stance(&trunk, way_of(&PERSON[limb->parent]), &place) == MOTECH_OK &&
           motech_joint_bind(&place, &out[index]) == MOTECH_OK;
}

/* A person whose feet stand at `at`, falling with `velocity`. */
static inline bool people_make(MoTechRagdollJoint out[BONES], MoTechVec3 at, MoTechVec3 velocity) {
    bool good = true;
    for (size_t i = 0; i < BONES; i++) {
        const Limb *limb = &PERSON[i];
        MoTechVec3 along = motech_vec3_sub(limb->to, limb->from);
        MoTechVec3 up = motech_vec3_normalize(along);
        MoTechVec3 middle = motech_vec3_scale(motech_vec3_add(limb->from, limb->to), 0.5f);
        out[i] = (MoTechRagdollJoint){
            .bone = limb->name,
            .parent = limb->parent,
            .friction_torque = 3.0f,
            .body = {.shape = MOTECH_SHAPE_CAPSULE,
                     .motion = MOTECH_MOTION_FREE,
                     .size = {limb->radius, motech_vec3_length(along) / 2, 0},
                     .position = middle,
                     .rotation = basis(beside(up), up),
                     .velocity = velocity,
                     .mass = limb->mass,
                     .friction = 0.5f,
                     .damping = 0.1f,
                     .spin_damping = 1.0f,
                     .group = 1,
                     .mask = 1,
                     .fast = 1},
        };
        if (limb->parent >= 0) {
            good = people_tie(out, i) && good;
        }
    }
    for (size_t i = 0; i < BONES; i++) {
        out[i].body.position = motech_vec3_add(out[i].body.position, at);
    }
    return good;
}

/* A floor of 20 by 20 metres in one metre squares, and a step in the middle. */
static inline bool people_add_level(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world) {
    constexpr uint32_t SIDE = 20;
    constexpr uint32_t ROW = SIDE + 1;
    constexpr float HALF = 10.0f;
    static MoTechVec3 corners[ROW * ROW];
    static uint32_t indices[SIDE * SIDE * 6];
    static uint16_t surfaces[SIDE * SIDE * 2];
    for (uint32_t i = 0; i < ROW * ROW; i++) {
        uint32_t row = i / ROW;
        corners[i] = motech_vec3((float)(i % ROW) - HALF, 0, (float)row - HALF);
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < SIDE * SIDE; i++) {
        uint32_t a = i / SIDE * ROW + i % SIDE;
        const uint32_t square[] = {a, a + ROW, a + 1, a + 1, a + ROW, a + ROW + 1};
        memcpy(&indices[n], square, sizeof(square));
        n += 6;
    }
    MoTechLevelMesh mesh = {corners, indices, surfaces, ROW * ROW, SIDE * SIDE * 2};
    MoTechMeshId id = 0;
    if (api->mesh_create(world, &mesh, &id) != MOTECH_OK) {
        return false;
    }
    MoTechBodyDesc floor = {.shape = MOTECH_SHAPE_MESH,
                            .motion = MOTECH_MOTION_FIXED,
                            .mesh = id,
                            .rotation = {0, 0, 0, 1},
                            .friction = 0.5f,
                            .group = 1,
                            .mask = 1};
    MoTechBodyDesc step = floor;
    step.shape = MOTECH_SHAPE_BOX;
    step.mesh = 0;
    step.size = motech_vec3(0.5f, 0.15f, 0.5f);
    step.position = motech_vec3(0.4f, 0.15f, 0);
    MoTechBodyId body = 0;
    return api->body_create(world, &floor, &body) == MOTECH_OK &&
           api->body_create(world, &step, &body) == MOTECH_OK;
}

#endif
