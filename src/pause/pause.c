#include "motech/pause.h"

#include <stddef.h>

static_assert(sizeof(MoTechPause) % sizeof(uint64_t) == 0, "a pause is whole 64 bit words");

/** Every reason bit. */
static constexpr uint32_t ALL_REASONS =
    (uint32_t)MOTECH_PAUSE_MENU | (uint32_t)MOTECH_PAUSE_CONSOLE |
    (uint32_t)MOTECH_PAUSE_FOCUS_LOST | (uint32_t)MOTECH_PAUSE_TOGGLE;

/** The reasons that put a screen up. */
static constexpr uint32_t SCREEN_REASONS =
    (uint32_t)MOTECH_PAUSE_MENU | (uint32_t)MOTECH_PAUSE_CONSOLE | (uint32_t)MOTECH_PAUSE_TOGGLE;

/** True for one of the two sessions. */
static bool known_session(uint32_t session) {
    return session == MOTECH_PAUSE_SOLO || session == MOTECH_PAUSE_NETWORKED;
}

/** True for a pause that motech_pause_init started. */
static bool started(const MoTechPause *pause) {
    return pause != nullptr && known_session(pause->session);
}

/** True for exactly one reason bit. */
static bool one_reason(uint32_t reason) {
    return (reason & ALL_REASONS) == reason && reason != 0 && (reason & (reason - 1U)) == 0;
}

/** Moves to new reasons and a new session and counts what that change stops. */
static void change(MoTechPause *pause, uint32_t reasons, uint32_t session) {
    const MoTechPauseOutputs was = motech_pause_outputs(pause);
    pause->reasons = reasons;
    pause->session = session;
    const MoTechPauseOutputs now = motech_pause_outputs(pause);
    if (now.sim_frozen && !was.sim_frozen) {
        pause->step_floor = pause->step_requests;
    }
    if (was.rumble_allowed && !now.rumble_allowed) {
        pause->rumble_cuts++;
    }
}

int motech_pause_init(MoTechPause *pause, MoTechPauseSession session) {
    if (pause == nullptr || !known_session((uint32_t)session)) {
        return MOTECH_ERR_INVALID;
    }
    *pause = (MoTechPause){.session = (uint32_t)session};
    return MOTECH_OK;
}

int motech_pause_set(MoTechPause *pause, MoTechPauseReason reason, bool active) {
    const uint32_t bit = (uint32_t)reason;
    if (!started(pause) || !one_reason(bit)) {
        return MOTECH_ERR_INVALID;
    }
    change(pause, active ? pause->reasons | bit : pause->reasons & ~bit, pause->session);
    return MOTECH_OK;
}

int motech_pause_set_session(MoTechPause *pause, MoTechPauseSession session) {
    if (!started(pause) || !known_session((uint32_t)session)) {
        return MOTECH_ERR_INVALID;
    }
    change(pause, pause->reasons, (uint32_t)session);
    return MOTECH_OK;
}

MoTechPauseOutputs motech_pause_outputs(const MoTechPause *pause) {
    const bool paused = pause->reasons != 0;
    return (MoTechPauseOutputs){
        .ui_overlay_open = (pause->reasons & SCREEN_REASONS) != 0,
        .sim_frozen = paused && pause->session == MOTECH_PAUSE_SOLO,
        .gameplay_audio_hold = paused,
        .rumble_allowed = !paused,
        .capture_release = paused,
    };
}

int motech_pause_step(MoTechPause *pause) {
    if (!started(pause) || !motech_pause_outputs(pause).sim_frozen) {
        return MOTECH_ERR_INVALID;
    }
    pause->step_requests++;
    return MOTECH_OK;
}

bool motech_pause_take_step(const MoTechPause *pause, uint64_t *taken) {
    if (!started(pause) || taken == nullptr || !motech_pause_outputs(pause).sim_frozen) {
        return false;
    }
    if (*taken < pause->step_floor) {
        *taken = pause->step_floor;
    }
    if (*taken >= pause->step_requests) {
        return false;
    }
    ++*taken;
    return true;
}

bool motech_pause_take_rumble_cut(const MoTechPause *pause, uint64_t *seen) {
    if (!started(pause) || seen == nullptr || *seen >= pause->rumble_cuts) {
        return false;
    }
    *seen = pause->rumble_cuts;
    return true;
}
