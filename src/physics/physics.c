#include "motech/physics.h"

#include <math.h>

#include "physics_math.h"

constexpr uint32_t BODIES_MAX = 32768;
constexpr uint32_t THREADS_MAX = 64;
constexpr uint32_t STEPS_MAX = 64;
constexpr uint32_t KNOWN_CAPS = MOTECH_PHYSICS_CAP_SAVE_STATE | MOTECH_PHYSICS_CAP_EQUAL_BITS |
                                MOTECH_PHYSICS_CAP_POSE_DRIVE | MOTECH_PHYSICS_CAP_LEVEL_MESH |
                                MOTECH_PHYSICS_CAP_OWN_CONTACTS | MOTECH_PHYSICS_CAP_BODY_JOINTS |
                                MOTECH_PHYSICS_CAP_CONTACTS | MOTECH_PHYSICS_CAP_COMPOUND |
                                MOTECH_PHYSICS_CAP_RAGDOLL;

/** True when every slot that no capability guards is set. */
static bool slots_set(const MoTechPhysicsApi *api) {
    const bool set[] = {api->world_create,   api->world_destroy, api->step,
                        api->body_create,    api->body_destroy,  api->body_state,
                        api->body_set_state, api->body_set_mask, api->body_move,
                        api->body_impulse,   api->raycast,       api->overlap,
                        api->body_set_matter};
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

/** True when no capability stands without the one it needs. */
static bool needs_met(uint32_t caps) {
    const uint32_t posing = MOTECH_PHYSICS_CAP_POSE_DRIVE | MOTECH_PHYSICS_CAP_OWN_CONTACTS;
    return (caps & posing) == 0 || (caps & MOTECH_PHYSICS_CAP_RAGDOLL) != 0;
}

/** True when each slot of a capability is set with its bit and empty without it. */
static bool caps_match(const MoTechPhysicsApi *api) {
    /* a shorter table ends before this slot */
    const bool contacts =
        MOTECH_TABLE_HAS(api, MoTechPhysicsApi, ragdoll_contacts) && api->ragdoll_contacts;
    const struct {
        uint32_t bit;
        bool set;
    } slots[] = {{MOTECH_PHYSICS_CAP_RAGDOLL, api->ragdoll_create},
                 {MOTECH_PHYSICS_CAP_RAGDOLL, api->ragdoll_destroy},
                 {MOTECH_PHYSICS_CAP_RAGDOLL, api->ragdoll_bone},
                 {MOTECH_PHYSICS_CAP_RAGDOLL, api->ragdoll_pose},
                 {MOTECH_PHYSICS_CAP_POSE_DRIVE, api->ragdoll_drive},
                 {MOTECH_PHYSICS_CAP_LEVEL_MESH, api->mesh_create},
                 {MOTECH_PHYSICS_CAP_LEVEL_MESH, api->mesh_destroy},
                 {MOTECH_PHYSICS_CAP_SAVE_STATE, api->state_save},
                 {MOTECH_PHYSICS_CAP_SAVE_STATE, api->state_restore},
                 {MOTECH_PHYSICS_CAP_SAVE_STATE, api->state_hash},
                 {MOTECH_PHYSICS_CAP_OWN_CONTACTS, contacts}};
    bool match = (api->capabilities & ~KNOWN_CAPS) == 0 && parts_match(api);
    match = match && needs_met(api->capabilities);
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
