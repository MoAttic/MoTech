#include "ref_physics.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech/state.h"
#include "motech/text.h"

#define MAX_BODIES 64
#define MAX_RAGDOLLS 4
#define GENERATION_SHIFT 16
/* How far the squared length of a ray direction may be from 1. */
#define UNIT_SLACK 1.0e-3f

typedef struct Body {
    uint32_t used;
    uint32_t generation;
    MoTechBodyDesc desc; /* its position, rotation and speeds are the live ones */
    MoTechVec3 goal;     /* where a moved body goes in the next step */
    uint32_t moving;
    MoTechRagdollId ragdoll;
    int32_t joint;
    uint32_t resting; /* 1 from a sleeping state until a push or a state wakes it */
    uint32_t spare;   /* keeps the record free of padding */
} Body;

typedef struct Ragdoll {
    uint32_t used;
    uint32_t generation;
    uint32_t joint_count;
    MoTechBodyId bodies[MOTECH_RAGDOLL_MAX_JOINTS];
    char bones[MOTECH_RAGDOLL_MAX_JOINTS][MOTECH_RAGDOLL_BONE_BYTES];
} Ragdoll;

/* Everything that a save copies. */
typedef struct State {
    Body bodies[MAX_BODIES];
    Ragdoll ragdolls[MAX_RAGDOLLS];
    MoTechQuat turns[MAX_BODIES]; /* the rotation that goes with a waiting goal */
} State;

struct MoTechPhysicsWorld {
    MoTechPhysicsConfig config;
    float dt;
    State state;
};

static uint32_t make_id(uint32_t index, uint32_t generation) {
    return (generation << GENERATION_SHIFT) | (index + 1);
}

static Body *body_at(MoTechPhysicsWorld *w, MoTechBodyId id) {
    uint32_t index = (id & 0xffffu) - 1u;
    if (id == 0 || index >= MAX_BODIES) {
        return nullptr;
    }
    Body *b = &w->state.bodies[index];
    return b->used && make_id(index, b->generation) == id ? b : nullptr;
}

/* The body of a bone. A live ragdoll holds live bodies only, so no check is needed. */
static Body *bone_body(MoTechPhysicsWorld *w, MoTechBodyId id) {
    return &w->state.bodies[(id & 0xffffu) - 1u];
}

static Ragdoll *ragdoll_at(MoTechPhysicsWorld *w, MoTechRagdollId id) {
    uint32_t index = (id & 0xffffu) - 1u;
    if (id == 0 || index >= MAX_RAGDOLLS) {
        return nullptr;
    }
    Ragdoll *r = &w->state.ragdolls[index];
    return r->used && make_id(index, r->generation) == id ? r : nullptr;
}

static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/* Shortens a vector to a length. In double no finite float overflows, not even its square. */
static MoTechVec3 clamped(double x, double y, double z, float most) {
    double length = sqrt(x * x + y * y + z * z);
    double scale = length > (double)most ? (double)most / length : 1.0;
    return motech_vec3((float)(x * scale), (float)(y * scale), (float)(z * scale));
}

/* The float math decides the bits of a replay, so double only takes over where float overflows. */
static MoTechVec3 limited(MoTechVec3 v, float most) {
    float length = motech_vec3_length(v);
    if (!isfinite(length)) {
        return clamped((double)v.x, (double)v.y, (double)v.z, most);
    }
    return length > most ? motech_vec3_scale(v, most / length) : v;
}

/* The change of velocity of one impulse, at most the largest kick. */
static MoTechVec3 kick_of(MoTechVec3 impulse, float mass, float most) {
    MoTechVec3 kick = motech_vec3_scale(impulse, 1.0f / mass);
    if (!finite3(kick)) {
        double m = (double)mass;
        return clamped((double)impulse.x / m, (double)impulse.y / m, (double)impulse.z / m, most);
    }
    return limited(kick, most);
}

/* The speeds of a free body stay within the limits of its world. */
static void limit_speeds(const MoTechPhysicsWorld *w, MoTechBodyDesc *desc) {
    if (desc->motion == MOTECH_MOTION_FREE) {
        desc->velocity = limited(desc->velocity, w->config.max_speed);
        desc->spin = limited(desc->spin, w->config.max_spin);
    }
}

static int ref_world_create(void *self, const MoTechPhysicsConfig *config,
                            MoTechPhysicsWorld **out) {
    (void)self;
    int rc = motech_physics_config_check(config);
    if (rc != MOTECH_OK || !out) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    MoTechPhysicsWorld *w = calloc(1, sizeof(*w));
    if (!w) {
        return MOTECH_ERR_NOMEM;
    }
    w->config = *config;
    w->dt = (float)(1.0 / motech_tick_rate_hz(config->tick_rate));
    *out = w;
    return MOTECH_OK;
}

static void ref_world_destroy(MoTechPhysicsWorld *w) {
    free(w);
}

static int ref_step(MoTechPhysicsWorld *w) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    for (int i = 0; i < MAX_BODIES; i++) {
        Body *b = &w->state.bodies[i];
        if (!b->used || b->desc.motion == MOTECH_MOTION_FIXED) {
            continue;
        }
        if (b->desc.motion == MOTECH_MOTION_MOVED) {
            if (b->moving) {
                b->desc.position = b->goal;
                b->desc.rotation = w->state.turns[i];
            }
            b->moving = 0;
            continue;
        }
        if (b->resting) {
            continue;
        }
        MoTechVec3 fall = motech_vec3_scale(w->config.gravity, w->dt);
        b->desc.velocity = limited(motech_vec3_add(b->desc.velocity, fall), w->config.max_speed);
        b->desc.position =
            motech_vec3_add(b->desc.position, motech_vec3_scale(b->desc.velocity, w->dt));
    }
    return MOTECH_OK;
}

static int ref_body_create(MoTechPhysicsWorld *w, const MoTechBodyDesc *desc, MoTechBodyId *out) {
    int rc = motech_body_validate(desc);
    if (!w || rc != MOTECH_OK || !out) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    if (desc->shape != MOTECH_SHAPE_SPHERE) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    for (uint32_t i = 0; i < MAX_BODIES && i < w->config.max_bodies; i++) {
        Body *b = &w->state.bodies[i];
        if (!b->used) {
            uint32_t generation = b->generation;
            memset(b, 0, sizeof(*b));
            b->used = 1;
            b->generation = generation;
            b->desc = *desc;
            limit_speeds(w, &b->desc);
            b->joint = -1;
            *out = make_id(i, generation);
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_FULL;
}

static void drop_body(Body *b) {
    b->used = 0;
    b->generation++;
}

static int ref_body_destroy(MoTechPhysicsWorld *w, MoTechBodyId id) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    Body *b = body_at(w, id);
    if (!b) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (b->ragdoll != 0) {
        return MOTECH_ERR_READONLY;
    }
    drop_body(b);
    return MOTECH_OK;
}

static int ref_body_state(MoTechPhysicsWorld *w, MoTechBodyId id, MoTechBodyState *out) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    const Body *b = body_at(w, id);
    if (!b || !out) {
        return b ? MOTECH_ERR_INVALID : MOTECH_ERR_NOT_FOUND;
    }
    *out = (MoTechBodyState){.position = b->desc.position,
                             .rotation = b->desc.rotation,
                             .velocity = b->desc.velocity,
                             .spin = b->desc.spin,
                             .resting = b->resting};
    return MOTECH_OK;
}

static int ref_body_set_state(MoTechPhysicsWorld *w, MoTechBodyId id, const MoTechBodyState *s) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    Body *b = body_at(w, id);
    if (!b || !s) {
        return b ? MOTECH_ERR_INVALID : MOTECH_ERR_NOT_FOUND;
    }
    MoTechBodyDesc next = b->desc;
    next.position = s->position;
    next.rotation = s->rotation;
    next.velocity = s->velocity;
    next.spin = s->spin;
    if (motech_body_validate(&next) != MOTECH_OK || s->resting > 1) {
        return MOTECH_ERR_INVALID;
    }
    limit_speeds(w, &next);
    b->resting = next.motion == MOTECH_MOTION_FIXED ? 0 : s->resting;
    if (b->resting) {
        next.velocity = motech_vec3(0.0f, 0.0f, 0.0f);
        next.spin = motech_vec3(0.0f, 0.0f, 0.0f);
    }
    b->desc = next;
    b->moving = 0; /* a move that still waits would undo the state that was just set */
    return MOTECH_OK;
}

static int ref_body_set_mask(MoTechPhysicsWorld *w, MoTechBodyId id, uint16_t mask) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    Body *b = body_at(w, id);
    if (!b) {
        return MOTECH_ERR_NOT_FOUND;
    }
    b->desc.mask = mask;
    return MOTECH_OK;
}

static int ref_body_set_matter(MoTechPhysicsWorld *w, MoTechBodyId id,
                               const MoTechBodyMatter *matter) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    Body *b = body_at(w, id);
    if (!b || !matter) {
        return b ? MOTECH_ERR_INVALID : MOTECH_ERR_NOT_FOUND;
    }
    MoTechBodyDesc next = b->desc;
    next.mass = matter->mass;
    next.friction = matter->friction;
    next.bounce = matter->bounce;
    next.damping = matter->damping;
    next.spin_damping = matter->spin_damping;
    if (motech_body_validate(&next) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    if (b->ragdoll != 0 && next.mass != b->desc.mass) {
        return MOTECH_ERR_READONLY;
    }
    b->desc = next;
    return MOTECH_OK;
}

static int ref_body_move(MoTechPhysicsWorld *w, MoTechBodyId id, const MoTechPose *pose) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    Body *b = body_at(w, id);
    if (!b || !pose || b->desc.motion != MOTECH_MOTION_MOVED) {
        return b ? MOTECH_ERR_INVALID : MOTECH_ERR_NOT_FOUND;
    }
    MoTechBodyDesc next = b->desc;
    next.position = pose->position;
    next.rotation = pose->rotation;
    if (motech_body_validate(&next) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    b->goal = pose->position;
    w->state.turns[b - w->state.bodies] = pose->rotation;
    b->moving = 1;
    return MOTECH_OK;
}

static int ref_body_impulse(MoTechPhysicsWorld *w, MoTechBodyId id, MoTechVec3 impulse,
                            const MoTechVec3 *point) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    Body *b = body_at(w, id);
    if (!b) {
        return MOTECH_ERR_NOT_FOUND;
    }
    /* bodies of the reference never spin, so the point only has to be a place */
    if (b->desc.motion != MOTECH_MOTION_FREE || !finite3(impulse) || (point && !finite3(*point))) {
        return MOTECH_ERR_INVALID;
    }
    MoTechVec3 kick = kick_of(impulse, b->desc.mass, w->config.max_kick);
    b->resting = 0;
    b->desc.velocity = limited(motech_vec3_add(b->desc.velocity, kick), w->config.max_speed);
    return MOTECH_OK;
}

/* The distance to a sphere along a ray, or a negative number on a miss. */
static float ray_sphere(const MoTechRay *ray, const Body *b) {
    MoTechVec3 oc = motech_vec3_sub(ray->origin, b->desc.position);
    float r = b->desc.size.x;
    float p = motech_vec3_dot(oc, ray->direction);
    float disc = p * p - (motech_vec3_dot(oc, oc) - r * r);
    if (!(disc >= 0.0f)) {
        return -1.0f;
    }
    float root = sqrtf(disc);
    return -p - root >= 0.0f ? -p - root : -p + root;
}

static int ref_raycast(MoTechPhysicsWorld *w, const MoTechRay *ray, MoTechRayHit *hit) {
    if (!w || !ray || !hit || !(ray->max_distance > 0.0f) || !isfinite(ray->max_distance) ||
        !finite3(ray->origin) ||
        !(fabsf(motech_vec3_dot(ray->direction, ray->direction) - 1.0f) <= UNIT_SLACK)) {
        return MOTECH_ERR_INVALID;
    }
    float best = ray->max_distance;
    int found = 0;
    for (uint32_t i = 0; i < MAX_BODIES; i++) {
        const Body *b = &w->state.bodies[i];
        if (!b->used || (b->desc.group & ray->mask) == 0) {
            continue;
        }
        float t = ray_sphere(ray, b);
        if (!(t >= 0.0f && t <= best)) {
            continue;
        }
        best = t;
        found = 1;
        MoTechVec3 point = motech_vec3_add(ray->origin, motech_vec3_scale(ray->direction, t));
        *hit = (MoTechRayHit){.body = make_id(i, b->generation),
                              .ragdoll = b->ragdoll,
                              .joint = b->joint,
                              .distance = t,
                              .point = point,
                              .normal =
                                  motech_vec3_normalize(motech_vec3_sub(point, b->desc.position))};
    }
    return found;
}

static int ref_overlap(MoTechPhysicsWorld *w, const MoTechBodyDesc *shape, MoTechOverlap *out) {
    if (!w || motech_body_validate(shape) != MOTECH_OK || !out) {
        return MOTECH_ERR_INVALID;
    }
    float deepest = 0.0f;
    for (uint32_t i = 0; i < MAX_BODIES; i++) {
        const Body *b = &w->state.bodies[i];
        if (!b->used || b->desc.motion == MOTECH_MOTION_FREE ||
            (b->desc.group & shape->mask) == 0 || (shape->group & b->desc.mask) == 0) {
            continue;
        }
        MoTechVec3 away = motech_vec3_sub(shape->position, b->desc.position);
        float depth = b->desc.size.x + shape->size.x - motech_vec3_length(away);
        if (depth > deepest) {
            deepest = depth;
            *out = (MoTechOverlap){make_id(i, b->generation), depth, motech_vec3_normalize(away)};
        }
    }
    return deepest > 0.0f ? 1 : 0;
}

static void drop_ragdoll(MoTechPhysicsWorld *w, Ragdoll *r) {
    for (uint32_t j = 0; j < r->joint_count; j++) {
        drop_body(bone_body(w, r->bodies[j]));
    }
    r->used = 0;
    r->generation++;
}

/* Tells whether every bone of a ragdoll can be built. */
static int ragdoll_fits(const MoTechPhysicsWorld *w, const MoTechRagdollDesc *desc) {
    size_t room = 0;
    for (uint32_t i = 0; i < MAX_BODIES && i < w->config.max_bodies; i++) {
        room += w->state.bodies[i].used ? 0 : 1;
    }
    for (size_t j = 0; j < desc->joint_count; j++) {
        if (desc->joints[j].body.shape != MOTECH_SHAPE_SPHERE) {
            return MOTECH_ERR_UNSUPPORTED;
        }
    }
    return desc->joint_count <= room ? MOTECH_OK : MOTECH_ERR_FULL;
}

static int ref_ragdoll_create(MoTechPhysicsWorld *w, const MoTechRagdollDesc *desc,
                              MoTechRagdollId *out) {
    int rc = motech_ragdoll_validate(desc);
    if (!w || rc != MOTECH_OK || !out) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    uint32_t index = 0;
    while (index < MAX_RAGDOLLS && w->state.ragdolls[index].used) {
        index++;
    }
    if (index >= MAX_RAGDOLLS || index >= w->config.max_ragdolls) {
        return MOTECH_ERR_FULL;
    }
    rc = ragdoll_fits(w, desc);
    if (rc != MOTECH_OK) {
        return rc;
    }
    Ragdoll *r = &w->state.ragdolls[index];
    MoTechRagdollId id = make_id(index, r->generation);
    for (uint32_t j = 0; j < desc->joint_count; j++) {
        rc = ref_body_create(w, &desc->joints[j].body, &r->bodies[j]);
        if (rc != MOTECH_OK) {
            return rc;
        }
        Body *b = bone_body(w, r->bodies[j]);
        b->ragdoll = id;
        b->joint = (int32_t)j;
        rc = motech_text_format(r->bones[j], sizeof(r->bones[j]), "%s", desc->joints[j].bone);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    r->used = 1;
    r->joint_count = (uint32_t)desc->joint_count;
    *out = id;
    return MOTECH_OK;
}

static int ref_ragdoll_destroy(MoTechPhysicsWorld *w, MoTechRagdollId id) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    Ragdoll *r = ragdoll_at(w, id);
    if (!r) {
        return MOTECH_ERR_NOT_FOUND;
    }
    drop_ragdoll(w, r);
    return MOTECH_OK;
}

static int ref_ragdoll_bone(MoTechPhysicsWorld *w, MoTechRagdollId id, const char *bone,
                            MoTechBodyId *out) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    const Ragdoll *r = ragdoll_at(w, id);
    if (!r || !bone || !out) {
        return r ? MOTECH_ERR_INVALID : MOTECH_ERR_NOT_FOUND;
    }
    for (uint32_t j = 0; j < r->joint_count; j++) {
        if (strcmp(r->bones[j], bone) == 0) {
            *out = r->bodies[j];
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

static int ref_ragdoll_pose(MoTechPhysicsWorld *w, MoTechRagdollId id, MoTechPose *out,
                            size_t joint_count) {
    if (!w) {
        return MOTECH_ERR_INVALID;
    }
    const Ragdoll *r = ragdoll_at(w, id);
    if (!r || !out || joint_count != r->joint_count) {
        return r ? MOTECH_ERR_INVALID : MOTECH_ERR_NOT_FOUND;
    }
    for (uint32_t j = 0; j < r->joint_count; j++) {
        const Body *b = bone_body(w, r->bodies[j]);
        out[j] = (MoTechPose){b->desc.position, b->desc.rotation};
    }
    return MOTECH_OK;
}

static int ref_state_save(MoTechPhysicsWorld *w, void *state, size_t capacity, size_t *size) {
    if (!w || !state || !size) {
        return MOTECH_ERR_INVALID;
    }
    if (capacity < sizeof(State) || w->config.state_bytes < sizeof(State)) {
        return MOTECH_ERR_FULL;
    }
    memcpy(state, &w->state, sizeof(State));
    *size = sizeof(State);
    return MOTECH_OK;
}

/* Tells whether every ragdoll of a saved state stays inside its arrays. */
static bool state_fits(const State *s) {
    for (uint32_t i = 0; i < MAX_RAGDOLLS; i++) {
        const Ragdoll *r = &s->ragdolls[i];
        if (!r->used) {
            continue;
        }
        if (r->joint_count > MOTECH_RAGDOLL_MAX_JOINTS) {
            return false;
        }
        for (uint32_t j = 0; j < r->joint_count; j++) {
            if ((r->bodies[j] & 0xffffu) - 1u >= MAX_BODIES ||
                !memchr(r->bones[j], 0, sizeof(r->bones[j]))) {
                return false;
            }
        }
    }
    return true;
}

static int ref_state_restore(MoTechPhysicsWorld *w, const void *state, size_t size) {
    if (!w || !state) {
        return MOTECH_ERR_INVALID;
    }
    State next;
    if (size != sizeof(next)) {
        return MOTECH_ERR_FORMAT;
    }
    memcpy(&next, state, sizeof(next));
    if (!state_fits(&next)) {
        return MOTECH_ERR_FORMAT;
    }
    w->state = next;
    return MOTECH_OK;
}

static_assert(sizeof(Body) == 7 * sizeof(uint32_t) + sizeof(MoTechBodyDesc) + sizeof(MoTechVec3),
              "a body has no padding, so its bytes are its value");

static int ref_state_hash(MoTechPhysicsWorld *w, uint64_t *out) {
    if (!w || !out) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t h = MOTECH_STATE_HASH_START;
    for (uint32_t i = 0; i < MAX_BODIES; i++) {
        const Body *b = &w->state.bodies[i];
        h = motech_state_mix(h, b->used ? (const void *)b : (const void *)&b->generation,
                             b->used ? offsetof(Body, resting) : sizeof(b->generation));
        if (b->used && b->resting) { /* an awake body hashes as one that never slept */
            h = motech_state_mix(h, &b->resting, sizeof(b->resting));
        }
        if (b->used && b->moving) {
            h = motech_state_mix(h, &w->state.turns[i], sizeof(w->state.turns[i]));
        }
    }
    for (uint32_t i = 0; i < MAX_RAGDOLLS; i++) {
        const Ragdoll *r = &w->state.ragdolls[i];
        h = motech_state_mix(h, &r->generation, sizeof(r->generation));
        if (r->used) {
            h = motech_state_mix(h, r->bodies, r->joint_count * sizeof(r->bodies[0]));
        }
    }
    *out = h;
    return MOTECH_OK;
}

const MoTechPhysicsApi *ref_physics_api(void) {
    static const MoTechPhysicsApi api = {
        .table = MOTECH_TABLE_HEADER(MoTechPhysicsApi),
        .capabilities = MOTECH_PHYSICS_CAP_SAVE_STATE,
        .world_create = ref_world_create,
        .world_destroy = ref_world_destroy,
        .step = ref_step,
        .body_create = ref_body_create,
        .body_destroy = ref_body_destroy,
        .body_state = ref_body_state,
        .body_set_state = ref_body_set_state,
        .body_set_mask = ref_body_set_mask,
        .body_set_matter = ref_body_set_matter,
        .body_move = ref_body_move,
        .body_impulse = ref_body_impulse,
        .raycast = ref_raycast,
        .overlap = ref_overlap,
        .ragdoll_create = ref_ragdoll_create,
        .ragdoll_destroy = ref_ragdoll_destroy,
        .ragdoll_bone = ref_ragdoll_bone,
        .ragdoll_pose = ref_ragdoll_pose,
        .state_save = ref_state_save,
        .state_restore = ref_state_restore,
        .state_hash = ref_state_hash,
    };
    return &api;
}
