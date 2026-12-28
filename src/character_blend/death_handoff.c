#include "motech/death_handoff.h"

#include "motech/ragdoll_profile.h"
#include "motech/status.h"

/**
 * Whether the seconds of a mark are in range.
 * @behavior Returns true from 0 to MOTECH_PHYSICS_SECONDS_MOST.
 * @invariant Returns false for a NaN.
 */
static bool release_in_range(double seconds) {
    return seconds >= 0.0 && seconds <= MOTECH_PHYSICS_SECONDS_MOST;
}

int motech_death_profile_check(const MoTechDeathProfile *profile) {
    if (!profile) {
        return MOTECH_ERR_INVALID;
    }
    if (!profile->marks && profile->mark_count > 0) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < profile->mark_count; i++) {
        const MoTechDeathMark *mark = &profile->marks[i];
        const bool rises = i == 0 || mark->clip > profile->marks[i - 1].clip;
        if (!release_in_range(mark->release_seconds) || !rises) {
            return MOTECH_ERR_INVALID;
        }
    }
    return MOTECH_OK;
}

int motech_death_release_seconds(const MoTechDeathProfile *profile, uint32_t clip,
                                 double *seconds) {
    if (!seconds || motech_death_profile_check(profile) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    double found = MOTECH_DEATH_RELEASE_SECONDS;
    for (size_t i = 0; i < profile->mark_count; i++) {
        if (profile->marks[i].clip == clip) {
            found = profile->marks[i].release_seconds;
            break;
        }
    }
    *seconds = found;
    return MOTECH_OK;
}

int motech_death_release_ticks(const MoTechDeathProfile *profile, uint32_t clip,
                               MoTechTickRate rate, uint32_t *ticks) {
    double seconds = 0.0;
    if (!ticks || !motech_tick_rate_valid(rate) ||
        motech_death_release_seconds(profile, clip, &seconds) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    if (seconds > 0.0) {
        return motech_physics_seconds_to_ticks(rate, seconds, ticks);
    }
    *ticks = 0;
    return MOTECH_OK;
}

int motech_death_stage(const MoTechDeathProfile *profile, uint32_t clip, MoTechTickRate rate,
                       uint32_t dead_ticks, MoTechDeathStage *stage) {
    uint32_t release = 0;
    if (!stage || motech_death_release_ticks(profile, clip, rate, &release) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    if (dead_ticks < release) {
        *stage = MOTECH_DEATH_CLIP;
    } else if (dead_ticks == release) {
        *stage = MOTECH_DEATH_RELEASE;
    } else {
        *stage = MOTECH_DEATH_RAGDOLL;
    }
    return MOTECH_OK;
}
