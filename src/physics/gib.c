#include "motech/gib.h"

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
static bool inside(const MoTechGibLimits *limits, MoTechVec3 p) {
    bool in_x = p.x >= limits->low.x && p.x <= limits->high.x;
    bool in_y = p.y >= limits->low.y && p.y <= limits->high.y;
    bool in_plane = in_x && in_y;
    return in_plane && p.z >= limits->low.z && p.z <= limits->high.z;
}

int motech_gib_spawn(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                     const MoTechGibThrow *thrown, MoTechBodyId *out) {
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
    bool point_bad = thrown->point && !finite3(*thrown->point);
    if (thrown->body.motion != MOTECH_MOTION_FREE || !finite3(thrown->impulse) || point_bad) {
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

/** Destroys one gib when the limits end it, and tells whether it did. */
static int cull_one(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                    const MoTechGibLimits *limits, MoTechBodyId gib, bool *gone) {
    MoTechBodyState state;
    int rc = api->body_state(world, gib, &state);
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool resting = limits->cull_resting && state.resting;
    bool done = !inside(limits, state.position) || resting;
    if (done) {
        rc = api->body_destroy(world, gib);
    }
    *gone = done && rc == MOTECH_OK;
    return rc;
}

int motech_gib_cull(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                    const MoTechGibLimits *limits, MoTechBodyId *gibs, size_t *count) {
    int rc = motech_physics_api_check(api);
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool absent = !world || !limits || !gibs;
    bool unbounded = absent || !count || !finite3(limits->low);
    unbounded = unbounded || !finite3(limits->high) || !below(limits->low, limits->high);
    if (unbounded || limits->cull_resting > 1) {
        return MOTECH_ERR_INVALID;
    }
    size_t kept = 0;
    for (size_t i = 0; i < *count; i++) {
        bool gone = false;
        if (rc == MOTECH_OK) {
            rc = cull_one(api, world, limits, gibs[i], &gone);
        }
        if (!gone) {
            gibs[kept++] = gibs[i];
        }
    }
    *count = kept;
    return rc;
}
