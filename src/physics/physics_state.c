#include "motech/physics_state.h"

/** Saves the world through its plugin. */
static int save_world(void *self, void *bytes, size_t capacity, size_t *size) {
    const MoTechPhysicsState *state = self;
    return state->api->state_save(state->world, bytes, capacity, size);
}

/** Restores the world through its plugin. */
static int restore_world(void *self, const void *bytes, size_t size) {
    const MoTechPhysicsState *state = self;
    return state->api->state_restore(state->world, bytes, size);
}

/** Digests the world through its plugin. */
static int hash_world(void *self, uint64_t *out) {
    const MoTechPhysicsState *state = self;
    return state->api->state_hash(state->world, out);
}

int motech_physics_state_part(MoTechPhysicsState *state, MoTechStatePart *out) {
    bool unbound = !state || !out || !state->api;
    bool unsized = unbound || !state->world || state->state_bytes == 0;
    if (unsized || state->state_bytes > MOTECH_STATE_PART_MAX_BYTES) {
        return MOTECH_ERR_INVALID;
    }
    if ((state->api->capabilities & MOTECH_PHYSICS_CAP_SAVE_STATE) == 0) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    *out = (MoTechStatePart){.name = "physics",
                             .self = state,
                             .max_bytes = state->state_bytes,
                             .save = save_world,
                             .restore = restore_world,
                             .hash = hash_world};
    return MOTECH_OK;
}
