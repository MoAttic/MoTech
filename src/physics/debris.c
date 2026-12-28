#include "motech/debris.h"

#include <math.h>

/** True when every component is finite. */
static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True when each component of a is below that of b. */
static bool below(MoTechVec3 a, MoTechVec3 b) {
    return a.x < b.x && a.y < b.y && a.z < b.z;
}

/** True when a point lies in the box of the limits, its faces included. */
static bool inside(const MoTechDebrisLimits *limits, MoTechVec3 p) {
    bool in_x = p.x >= limits->low.x && p.x <= limits->high.x;
    bool in_y = p.y >= limits->low.y && p.y <= limits->high.y;
    bool in_plane = in_x && in_y;
    return in_plane && p.z >= limits->low.z && p.z <= limits->high.z;
}

/** True when the body of a throw is free and its push is finite. */
static bool push_ok(const MoTechDebrisThrow *thrown) {
    bool point_bad = thrown->point && !finite3(*thrown->point);
    bool unmoved = thrown->body.motion != MOTECH_MOTION_FREE || !finite3(thrown->impulse);
    return !point_bad && !unmoved;
}

/** True when the box of the limits is finite and not empty and the resting switch is a flag. */
static bool limits_ok(const MoTechDebrisLimits *limits) {
    bool finite = finite3(limits->low) && finite3(limits->high);
    return finite && below(limits->low, limits->high) && limits->cull_resting <= 1;
}

int motech_debris_spawn(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                        const MoTechDebrisThrow *thrown, MoTechBodyId *out) {
    int rc = motech_physics_api_check(api);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!world || !thrown || !out) {
        return MOTECH_ERR_INVALID;
    }
    rc = motech_body_validate(&thrown->body);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!push_ok(thrown)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechBodyId body = 0;
    rc = api->body_create(world, &thrown->body, &body);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = api->body_impulse(world, body, thrown->impulse, thrown->point);
    if (rc != MOTECH_OK) {
        int undone = api->body_destroy(world, body);
        return undone != MOTECH_OK ? undone : rc;
    }
    *out = body;
    return MOTECH_OK;
}

/** Destroys one piece when the limits end it, and tells whether it did. */
static int cull_one(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                    const MoTechDebrisLimits *limits, MoTechBodyId piece, bool *gone) {
    MoTechBodyState state;
    int rc = api->body_state(world, piece, &state);
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool resting = limits->cull_resting && state.resting;
    bool done = !inside(limits, state.position) || resting;
    if (done) {
        rc = api->body_destroy(world, piece);
    }
    *gone = done && rc == MOTECH_OK;
    return rc;
}

int motech_debris_cull(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                       const MoTechDebrisLimits *limits, MoTechBodyId *pieces, size_t *count) {
    int rc = motech_physics_api_check(api);
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool absent = !world || !limits || !pieces;
    if (absent || !count || !limits_ok(limits)) {
        return MOTECH_ERR_INVALID;
    }
    size_t kept = 0;
    for (size_t i = 0; i < *count; i++) {
        bool gone = false;
        if (rc == MOTECH_OK) {
            rc = cull_one(api, world, limits, pieces[i], &gone);
        }
        if (!gone) {
            pieces[kept++] = pieces[i];
        }
    }
    *count = kept;
    return rc;
}
