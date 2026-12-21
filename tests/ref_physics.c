#include "ref_physics.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_BODIES 256
#define MAX_RAGDOLLS 16
#define BONE_NAME_LEN 32

typedef struct Body {
    int used;
    MoTechBodyDesc desc;
    MoTechVec3 velocity;
    MoTechRagdollId ragdoll;
    int32_t joint;
} Body;

typedef struct Ragdoll {
    int used;
    size_t joint_count;
    MoTechBodyId bodies[MOTECH_RAGDOLL_MAX_JOINTS];
    char bones[MOTECH_RAGDOLL_MAX_JOINTS][BONE_NAME_LEN];
} Ragdoll;

struct RefWorld {
    MoTechVec3 gravity;
    Body bodies[MAX_BODIES];
    Ragdoll ragdolls[MAX_RAGDOLLS];
};

static Body *body_at(RefWorld *w, MoTechBodyId id) {
    return id >= 1 && id <= MAX_BODIES && w->bodies[id - 1].used ? &w->bodies[id - 1] : nullptr;
}

static void ref_set_gravity(void *self, MoTechVec3 g) {
    ((RefWorld *)self)->gravity = g;
}

static void ref_step(void *self, double dt) {
    RefWorld *w = (RefWorld *)self;
    for (int i = 0; i < MAX_BODIES; i++) {
        Body *b = &w->bodies[i];
        if (!b->used || b->desc.mass <= 0.0f) {
            continue;
        }
        b->velocity = motech_vec3_add(b->velocity, motech_vec3_scale(w->gravity, (float)dt));
        b->desc.position =
            motech_vec3_add(b->desc.position, motech_vec3_scale(b->velocity, (float)dt));
    }
}

static MoTechBodyId ref_body_create(void *self, const MoTechBodyDesc *desc) {
    RefWorld *w = (RefWorld *)self;
    if (!desc || desc->shape != MOTECH_SHAPE_SPHERE || !(desc->size.x > 0.0f) ||
        !(desc->mass >= 0.0f)) {
        return 0;
    }
    for (int i = 0; i < MAX_BODIES; i++) {
        if (!w->bodies[i].used) {
            memset(&w->bodies[i], 0, sizeof(Body));
            w->bodies[i].used = 1;
            w->bodies[i].desc = *desc;
            w->bodies[i].joint = -1;
            return (MoTechBodyId)(i + 1);
        }
    }
    return 0;
}

static int ref_body_destroy(void *self, MoTechBodyId id) {
    Body *b = body_at((RefWorld *)self, id);
    if (!b) {
        return MOTECH_ERR_NOT_FOUND;
    }
    b->used = 0;
    return MOTECH_OK;
}

static int ref_body_state(void *self, MoTechBodyId id, MoTechBodyState *out) {
    Body *b = body_at((RefWorld *)self, id);
    if (!b || !out) {
        return MOTECH_ERR_NOT_FOUND;
    }
    out->position = b->desc.position;
    out->velocity = b->velocity;
    return MOTECH_OK;
}

static int ref_body_impulse(void *self, MoTechBodyId id, MoTechVec3 impulse) {
    Body *b = body_at((RefWorld *)self, id);
    if (!b) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (b->desc.mass <= 0.0f) {
        return MOTECH_OK; /* static bodies ignore impulses */
    }
    b->velocity = motech_vec3_add(b->velocity, motech_vec3_scale(impulse, 1.0f / b->desc.mass));
    return MOTECH_OK;
}

static int ref_raycast(void *self, MoTechVec3 origin, MoTechVec3 dir, float max_distance,
                       MoTechRayHit *hit) {
    RefWorld *w = (RefWorld *)self;
    float best = max_distance;
    int found = 0;
    for (int i = 0; i < MAX_BODIES; i++) {
        const Body *b = &w->bodies[i];
        if (!b->used) {
            continue;
        }
        MoTechVec3 oc = motech_vec3_add(origin, motech_vec3_scale(b->desc.position, -1.0f));
        float r = b->desc.size.x;
        float p = motech_vec3_dot(oc, dir);
        float c = motech_vec3_dot(oc, oc) - r * r;
        float disc = p * p - c;
        if (disc < 0.0f) {
            continue;
        }
        float root = sqrtf(disc);
        float t = -p - root;
        if (t < 0.0f) {
            t = -p + root;
        }
        if (t < 0.0f || t > best) {
            continue;
        }
        best = t;
        found = 1;
        hit->body = (MoTechBodyId)(i + 1);
        hit->ragdoll = b->ragdoll;
        hit->joint = b->joint;
        hit->distance = t;
        hit->point = motech_vec3_add(origin, motech_vec3_scale(dir, t));
    }
    return found;
}

static MoTechRagdollId ref_ragdoll_create(void *self, const MoTechRagdollDesc *desc) {
    RefWorld *w = (RefWorld *)self;
    if (motech_ragdoll_validate(desc) != MOTECH_OK) {
        return 0;
    }
    for (int i = 0; i < MAX_RAGDOLLS; i++) {
        Ragdoll *r = &w->ragdolls[i];
        if (r->used) {
            continue;
        }
        memset(r, 0, sizeof(Ragdoll));
        for (size_t j = 0; j < desc->joint_count; j++) {
            MoTechBodyId id = ref_body_create(self, &desc->joints[j].body);
            if (!id || strlen(desc->joints[j].bone) >= BONE_NAME_LEN) {
                for (size_t k = 0; k < j; k++) {
                    ref_body_destroy(self, r->bodies[k]);
                }
                if (id) {
                    ref_body_destroy(self, id);
                }
                return 0;
            }
            r->bodies[j] = id;
            (void)snprintf(r->bones[j], sizeof(r->bones[j]), "%s", desc->joints[j].bone);
            w->bodies[id - 1].ragdoll = (MoTechRagdollId)(i + 1);
            w->bodies[id - 1].joint = (int32_t)j;
        }
        r->used = 1;
        r->joint_count = desc->joint_count;
        return (MoTechRagdollId)(i + 1);
    }
    return 0;
}

static int ref_ragdoll_destroy(void *self, MoTechRagdollId id) {
    RefWorld *w = (RefWorld *)self;
    if (id < 1 || id > MAX_RAGDOLLS || !w->ragdolls[id - 1].used) {
        return MOTECH_ERR_NOT_FOUND;
    }
    Ragdoll *r = &w->ragdolls[id - 1];
    for (size_t j = 0; j < r->joint_count; j++) {
        ref_body_destroy(self, r->bodies[j]);
    }
    r->used = 0;
    return MOTECH_OK;
}

static MoTechBodyId ref_ragdoll_bone(void *self, MoTechRagdollId id, const char *bone) {
    RefWorld *w = (RefWorld *)self;
    if (id < 1 || id > MAX_RAGDOLLS || !w->ragdolls[id - 1].used || !bone) {
        return 0;
    }
    Ragdoll *r = &w->ragdolls[id - 1];
    for (size_t j = 0; j < r->joint_count; j++) {
        if (strcmp(r->bones[j], bone) == 0) {
            return r->bodies[j];
        }
    }
    return 0;
}

RefWorld *ref_physics_create(void) {
    return (RefWorld *)calloc(1, sizeof(RefWorld));
}

void ref_physics_destroy(RefWorld *world) {
    free(world);
}

void ref_physics_api(RefWorld *world, MoTechPhysicsApi *out) {
    out->self = world;
    out->set_gravity = ref_set_gravity;
    out->step = ref_step;
    out->body_create = ref_body_create;
    out->body_destroy = ref_body_destroy;
    out->body_state = ref_body_state;
    out->body_impulse = ref_body_impulse;
    out->raycast = ref_raycast;
    out->ragdoll_create = ref_ragdoll_create;
    out->ragdoll_destroy = ref_ragdoll_destroy;
    out->ragdoll_bone = ref_ragdoll_bone;
}
