#include "motech/physics.h"
#include "motech/ragdoll_anatomy.h"

#include <math.h>
#include <string.h>

constexpr float UNIT_TOLERANCE = 1.0e-3f;
constexpr uint32_t BODIES_MAX = 32768;
constexpr uint32_t THREADS_MAX = 64;
constexpr uint32_t STEPS_MAX = 64;
constexpr uint32_t KNOWN_CAPS = MOTECH_PHYSICS_CAP_SAVE_STATE | MOTECH_PHYSICS_CAP_EQUAL_BITS |
                                MOTECH_PHYSICS_CAP_POSE_DRIVE | MOTECH_PHYSICS_CAP_LEVEL_MESH |
                                MOTECH_PHYSICS_CAP_OWN_CONTACTS | MOTECH_PHYSICS_CAP_BODY_JOINTS |
                                MOTECH_PHYSICS_CAP_CONTACTS | MOTECH_PHYSICS_CAP_COMPOUND;

/** True when every component is finite. */
static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True when a value is finite and above 0. */
static bool positive(float v) {
    return isfinite(v) && v > 0.0f;
}

/** True when a value is finite and not below 0. */
static bool not_negative(float v) {
    return isfinite(v) && v >= 0.0f;
}

/** True for a quaternion of length 1. */
static bool unit4(MoTechQuat q) {
    return fabsf(motech_quat_dot(q, q) - 1.0f) <= UNIT_TOLERANCE;
}

/** True when every slot that no capability guards is set. */
static bool slots_set(const MoTechPhysicsApi *api) {
    const bool set[] = {api->world_create,   api->world_destroy,   api->step,
                        api->body_create,    api->body_destroy,    api->body_state,
                        api->body_set_state, api->body_set_mask,   api->body_move,
                        api->body_impulse,   api->raycast,         api->overlap,
                        api->ragdoll_create, api->ragdoll_destroy, api->ragdoll_bone,
                        api->ragdoll_pose,   api->body_set_matter};
    bool all = true;
    for (size_t i = 0; i < sizeof(set) / sizeof(set[0]); i++) {
        all = all && set[i];
    }
    return all;
}

/** True when the slots of parts are set with their bits and empty without them. */
static bool parts_match(const MoTechPhysicsApi *api) {
    constexpr uint32_t parts =
        MOTECH_PHYSICS_CAP_BODY_JOINTS | MOTECH_PHYSICS_CAP_CONTACTS | MOTECH_PHYSICS_CAP_COMPOUND;
    if (!MOTECH_TABLE_HAS(api, MoTechPhysicsApi, compound_destroy)) {
        return (api->capabilities & parts) == 0; /* a shorter table ends before these slots */
    }
    const struct {
        uint32_t bit;
        bool set;
    } slots[] = {{MOTECH_PHYSICS_CAP_BODY_JOINTS, api->joint_create},
                 {MOTECH_PHYSICS_CAP_BODY_JOINTS, api->joint_destroy},
                 {MOTECH_PHYSICS_CAP_BODY_JOINTS, api->joint_drive},
                 {MOTECH_PHYSICS_CAP_BODY_JOINTS, api->joint_state},
                 {MOTECH_PHYSICS_CAP_CONTACTS, api->contacts},
                 {MOTECH_PHYSICS_CAP_COMPOUND, api->compound_create},
                 {MOTECH_PHYSICS_CAP_COMPOUND, api->compound_destroy}};
    bool match = true;
    for (size_t i = 0; i < sizeof(slots) / sizeof(slots[0]); i++) {
        match = match && slots[i].set == ((api->capabilities & slots[i].bit) != 0);
    }
    return match;
}

/** True when each slot of a capability is set with its bit and empty without it. */
static bool caps_match(const MoTechPhysicsApi *api) {
    /* a shorter table ends before this slot */
    const bool contacts =
        MOTECH_TABLE_HAS(api, MoTechPhysicsApi, ragdoll_contacts) && api->ragdoll_contacts;
    const struct {
        uint32_t bit;
        bool set;
    } slots[] = {{MOTECH_PHYSICS_CAP_POSE_DRIVE, api->ragdoll_drive},
                 {MOTECH_PHYSICS_CAP_LEVEL_MESH, api->mesh_create},
                 {MOTECH_PHYSICS_CAP_LEVEL_MESH, api->mesh_destroy},
                 {MOTECH_PHYSICS_CAP_SAVE_STATE, api->state_save},
                 {MOTECH_PHYSICS_CAP_SAVE_STATE, api->state_restore},
                 {MOTECH_PHYSICS_CAP_SAVE_STATE, api->state_hash},
                 {MOTECH_PHYSICS_CAP_OWN_CONTACTS, contacts}};
    bool match = (api->capabilities & ~KNOWN_CAPS) == 0 && parts_match(api);
    for (size_t i = 0; i < sizeof(slots) / sizeof(slots[0]); i++) {
        match = match && slots[i].set == ((api->capabilities & slots[i].bit) != 0);
    }
    return match;
}

int motech_physics_api_check(const MoTechPhysicsApi *api) {
    if (!api) {
        return MOTECH_ERR_INVALID;
    }
    int rc =
        motech_table_check(&api->table, MOTECH_TABLE_BYTES_THROUGH(MoTechPhysicsApi, state_hash));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool equal_only = (api->capabilities & MOTECH_PHYSICS_CAP_EQUAL_BITS) != 0 && !api->state_hash;
    return slots_set(api) && caps_match(api) && !equal_only ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

/** True when the bodies, ragdolls, threads and collision steps of a world are in range. */
static bool counts_ok(const MoTechPhysicsConfig *config) {
    bool bodies = config->max_bodies >= 1 && config->max_bodies <= BODIES_MAX;
    bool ragdolls = bodies && config->max_ragdolls <= config->max_bodies;
    bool steps = config->collision_steps >= 1 && config->collision_steps <= STEPS_MAX;
    bool threads = config->threads >= 1 && config->threads <= THREADS_MAX;
    return ragdolls && steps && threads;
}

/** True when the speeds of a world and what counts as rest are in range. */
static bool speeds_ok(const MoTechPhysicsConfig *config) {
    const bool rest = positive(config->rest_speed) && positive(config->rest_seconds);
    const bool turns = positive(config->max_spin) && positive(config->max_kick);
    const bool moves =
        isfinite(config->max_speed) && config->max_speed >= MOTECH_RAGDOLL_ENTRY_SPEED;
    return rest && turns && moves;
}

/** True when a world lists no more contacts than it may. A shorter config has no such list. */
static bool list_size_ok(const MoTechPhysicsConfig *config) {
    return !MOTECH_TABLE_HAS(config, MoTechPhysicsConfig, max_contacts) ||
           config->max_contacts <= MOTECH_CONTACTS_MAX;
}

int motech_physics_config_check(const MoTechPhysicsConfig *config) {
    if (!config) {
        return MOTECH_ERR_INVALID;
    }
    const int rc = motech_table_check(
        &config->table, MOTECH_TABLE_BYTES_THROUGH(MoTechPhysicsConfig, collision_steps));
    if (rc != MOTECH_OK) {
        return rc;
    }
    const bool sized = counts_ok(config) && speeds_ok(config) && list_size_ok(config);
    const bool usable =
        sized && finite3(config->gravity) && motech_tick_rate_valid(config->tick_rate);
    return usable ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** True when the size of a body fits its shape. */
static bool size_ok(const MoTechBodyDesc *desc) {
    bool meshed = desc->shape == MOTECH_SHAPE_MESH || desc->shape == MOTECH_SHAPE_COMPOUND;
    if (meshed != (desc->mesh != 0)) {
        return false;
    }
    switch (desc->shape) {
    case MOTECH_SHAPE_SPHERE:
        return positive(desc->size.x);
    case MOTECH_SHAPE_BOX:
        return positive(desc->size.x) && positive(desc->size.y) && positive(desc->size.z);
    case MOTECH_SHAPE_CAPSULE:
        return positive(desc->size.x) && positive(desc->size.y);
    case MOTECH_SHAPE_MESH:
        return desc->motion == MOTECH_MOTION_FIXED;
    case MOTECH_SHAPE_COMPOUND:
        return true;
    default:
        return false;
    }
}

/** True when the friction, the bounce and both dampings are in range. */
static bool surface_ok(const MoTechBodyDesc *desc) {
    bool contact =
        not_negative(desc->friction) && not_negative(desc->bounce) && desc->bounce <= 1.0f;
    return contact && not_negative(desc->damping) && not_negative(desc->spin_damping);
}

/** True when the size, the place and the motion of a body are finite and its rotation is a unit. */
static bool motion_ok(const MoTechBodyDesc *desc) {
    /* the unused axes of a size are checked too, so no plugin or state hash ever sees a NaN */
    bool place = finite3(desc->size) && finite3(desc->position) && unit4(desc->rotation);
    return place && finite3(desc->velocity) && finite3(desc->spin);
}

int motech_body_validate(const MoTechBodyDesc *desc) {
    bool unknown = !desc || desc->motion < MOTECH_MOTION_FIXED || desc->motion > MOTECH_MOTION_FREE;
    if (unknown || !size_ok(desc)) {
        return MOTECH_ERR_INVALID;
    }
    bool mass = desc->motion == MOTECH_MOTION_FREE ? positive(desc->mass) : desc->mass == 0.0f;
    bool usable = mass && motion_ok(desc) && surface_ok(desc);
    usable = usable && desc->fast <= 1;
    return usable ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** True when a pose holds a finite position and a unit rotation. */
static bool pose_ok(const MoTechPose *pose) {
    return finite3(pose->position) && unit4(pose->rotation);
}

/** True when a bone is the root, or is tied to a bone before it the way its anatomy allows. */
static bool tied_ok(const MoTechRagdollDesc *desc, size_t index) {
    const MoTechRagdollJoint *joint = &desc->joints[index];
    if (index == 0) {
        return joint->parent == -1; /* a single root, listed first */
    }
    return motech_joint_check(desc->joints, index) == MOTECH_OK &&
           not_negative(joint->friction_torque);
}

/** True when the body of a bone is one free shape and starts within the entry speed. */
static bool limb_ok(const MoTechBodyDesc *body) {
    if (motech_body_validate(body) != MOTECH_OK || body->shape == MOTECH_SHAPE_COMPOUND) {
        return false;
    }
    return body->motion == MOTECH_MOTION_FREE &&
           motech_vec3_length(body->velocity) <= MOTECH_RAGDOLL_ENTRY_SPEED + UNIT_TOLERANCE;
}

/** Checks the name of a bone against its length and every earlier name. */
static int name_check(const MoTechRagdollDesc *desc, size_t index) {
    const char *bone = desc->joints[index].bone;
    if (!bone || !*bone || strlen(bone) >= MOTECH_RAGDOLL_BONE_BYTES) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t k = 0; k < index; k++) {
        if (strcmp(desc->joints[k].bone, bone) == 0) {
            return MOTECH_ERR_EXISTS;
        }
    }
    return MOTECH_OK;
}

int motech_ragdoll_validate(const MoTechRagdollDesc *desc) {
    bool jointless = !desc || !desc->joints || desc->joint_count == 0;
    if (jointless || desc->joint_count > MOTECH_RAGDOLL_MAX_JOINTS) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < desc->joint_count; i++) {
        const MoTechRagdollJoint *joint = &desc->joints[i];
        int rc = name_check(desc, i);
        if (rc != MOTECH_OK) {
            return rc;
        }
        if (!tied_ok(desc, i) || !limb_ok(&joint->body)) {
            return MOTECH_ERR_INVALID;
        }
    }
    return MOTECH_OK;
}

int motech_ragdoll_drive_validate(const MoTechRagdollDrive *drive, size_t joint_count) {
    bool mismatched = !drive || !drive->targets || !drive->strengths;
    mismatched = mismatched || drive->joint_count != joint_count || !positive(drive->hertz);
    if (mismatched || !not_negative(drive->damping_ratio) || !positive(drive->max_torque)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < joint_count; i++) {
        float strength = drive->strengths[i];
        if (!unit4(drive->targets[i]) || !not_negative(strength) || strength > 1.0f) {
            return MOTECH_ERR_INVALID;
        }
    }
    return MOTECH_OK;
}

/** The unit vector along a finite one, also when its square leaves the float range. */
static MoTechVec3 direction_of(MoTechVec3 v) {
    float largest = fmaxf(fabsf(v.x), fmaxf(fabsf(v.y), fabsf(v.z)));
    if (!finite3(v) || !(largest > 0.0f)) {
        return motech_vec3(0.0f, 0.0f, 0.0f);
    }
    return motech_vec3_normalize(motech_vec3(v.x / largest, v.y / largest, v.z / largest));
}

/** Shortens a vector to a length and keeps its direction. */
static MoTechVec3 limited(MoTechVec3 v, float most) {
    float length = motech_vec3_length(v);
    if (!isfinite(length)) {
        return motech_vec3_scale(direction_of(v), most);
    }
    return length > most ? motech_vec3_scale(v, most / length) : v;
}

/** The velocity from one position to the next, limited to the entry speed of a ragdoll. */
static MoTechVec3 entry_velocity(MoTechVec3 from, MoTechVec3 to, float per_second) {
    MoTechVec3 velocity = motech_vec3_scale(motech_vec3_sub(to, from), per_second);
    if (finite3(velocity)) {
        return limited(velocity, MOTECH_RAGDOLL_ENTRY_SPEED);
    }
    /* far beyond the limit, so only the direction counts, taken from halves that cannot overflow */
    MoTechVec3 half = motech_vec3_sub(motech_vec3_scale(to, 0.5f), motech_vec3_scale(from, 0.5f));
    return motech_vec3_scale(direction_of(half), MOTECH_RAGDOLL_ENTRY_SPEED);
}

/** The spin that turns one rotation into another within one tick. The sine of the half angle
 * stands in for the half angle, so no processor rounds it in its own way. */
static MoTechVec3 spin_between(MoTechQuat from, MoTechQuat to, float per_second) {
    MoTechQuat turn = motech_quat_mul(to, motech_quat_inverse(from));
    float scale = (turn.w < 0.0f ? -2.0f : 2.0f) * per_second;
    return motech_vec3_scale(motech_vec3(turn.x, turn.y, turn.z), scale);
}

/** True when both poses of every joint of an entry are finite. */
static bool poses_ok(const MoTechRagdollEntry *entry) {
    for (size_t i = 0; i < entry->joint_count; i++) {
        if (!pose_ok(&entry->previous[i]) || !pose_ok(&entry->current[i])) {
            return false;
        }
    }
    return true;
}

int motech_ragdoll_enter(const MoTechRagdollEntry *entry, MoTechRagdollJoint *joints,
                         size_t joint_count) {
    bool absent = !entry || !joints || !entry->previous;
    bool mismatched = absent || !entry->current || joint_count == 0;
    mismatched = mismatched || entry->joint_count != joint_count ||
                 !motech_tick_rate_valid(entry->tick_rate);
    if (mismatched || !positive(entry->max_spin) || !poses_ok(entry)) {
        return MOTECH_ERR_INVALID;
    }
    float per_second = (float)motech_tick_rate_hz(entry->tick_rate);
    for (size_t i = 0; i < joint_count; i++) {
        const MoTechPose *from = &entry->previous[i];
        const MoTechPose *to = &entry->current[i];
        MoTechBodyDesc *body = &joints[i].body;
        body->position = to->position;
        body->rotation = to->rotation;
        body->velocity = entry_velocity(from->position, to->position, per_second);
        body->spin =
            limited(spin_between(from->rotation, to->rotation, per_second), entry->max_spin);
    }
    return MOTECH_OK;
}

/** Writes a ray with a direction of unit length, and refuses one that is not finite or has none. */
static bool unit_ray(const MoTechRay *ray, MoTechRay *unit) {
    if (!finite3(ray->origin) || !positive(ray->max_distance)) {
        return false;
    }
    *unit = *ray;
    unit->direction = motech_vec3_normalize(ray->direction);
    if (!(fabsf(motech_vec3_length(unit->direction) - 1.0f) <= UNIT_TOLERANCE)) {
        unit->direction = direction_of(ray->direction); /* too long or short to square */
    }
    return motech_vec3_length(unit->direction) != 0.0f;
}

int motech_physics_hit_impulse(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                               const MoTechRay *ray, float magnitude, MoTechRayHit *hit) {
    bool unusable = !api || !api->raycast || !api->body_impulse;
    bool absent = unusable || !world || !ray;
    if (absent || !isfinite(magnitude)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechRay unit;
    if (!unit_ray(ray, &unit)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechRayHit local;
    MoTechRayHit *h = hit ? hit : &local;
    int result = api->raycast(world, &unit, h);
    if (result <= 0) {
        return result;
    }
    int rc =
        api->body_impulse(world, h->body, motech_vec3_scale(unit.direction, magnitude), &h->point);
    return rc == MOTECH_OK ? 1 : rc;
}

/** True when every value of a blast is in range, and its strongest push is finite. */
static bool blast_ok(const MoTechBlast *blast) {
    bool aimed =
        finite3(blast->center) && fabsf(motech_vec3_length(blast->up) - 1.0f) <= UNIT_TOLERANCE;
    bool sized = aimed && positive(blast->radius) && positive(blast->impulse);
    bool lifted = sized && not_negative(blast->lift) && positive(blast->max_impulse);
    return lifted && isfinite(blast->impulse * (1.0f + blast->lift));
}

/** Tells whether a blast reaches a place, and writes the push it gives there. */
static bool blast_reaches(const MoTechBlast *blast, MoTechVec3 place, MoTechVec3 *push) {
    MoTechVec3 offset = motech_vec3_sub(place, blast->center);
    float distance = motech_vec3_length(offset);
    if (!(distance < blast->radius)) { /* also when the offset leaves the float range */
        return false;
    }
    float strength = blast->impulse * (1.0f - distance / blast->radius);
    MoTechVec3 away = distance > 0.0f ? direction_of(offset) : blast->up;
    MoTechVec3 lifted = motech_vec3_add(away, motech_vec3_scale(blast->up, blast->lift));
    *push = limited(motech_vec3_scale(lifted, strength), blast->max_impulse);
    return true;
}

/** True when a list of bodies is there and no longer than the largest world. */
static bool list_ok(const MoTechBodyId *bodies, size_t count) {
    if (count > BODIES_MAX) {
        return false;
    }
    return count == 0 || bodies;
}

/** Reads every body of a list and returns the first refusal, so a list with a dead id is found. */
static int bodies_alive(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                        const MoTechBodyId *bodies, size_t count) {
    int rc = MOTECH_OK;
    for (size_t i = 0; i < count && rc == MOTECH_OK; i++) {
        MoTechBodyState state;
        rc = api->body_state(world, bodies[i], &state);
    }
    return rc;
}

/** Pushes one body when the blast reaches it, and counts it. */
static int blast_body(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                      const MoTechBlast *blast, MoTechBodyId body, int *reached) {
    MoTechBodyState state;
    int rc = api->body_state(world, body, &state);
    MoTechVec3 push;
    if (rc != MOTECH_OK || !blast_reaches(blast, state.position, &push)) {
        return rc;
    }
    (*reached)++;
    return api->body_impulse(world, body, push, nullptr);
}

int motech_physics_blast_impulse(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                                 const MoTechBlast *blast, const MoTechBodyId *bodies,
                                 size_t count) {
    bool unbound = !api || !api->body_state || !api->body_impulse;
    bool refused = unbound || !world || !blast;
    if (refused || !blast_ok(blast) || !list_ok(bodies, count)) {
        return MOTECH_ERR_INVALID;
    }
    int rc = bodies_alive(api, world, bodies, count); /* a list with a dead id pushes nobody */
    int reached = 0;
    for (size_t i = 0; i < count && rc == MOTECH_OK; i++) {
        rc = blast_body(api, world, blast, bodies[i], &reached);
    }
    return rc == MOTECH_OK ? reached : rc;
}
