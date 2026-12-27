#include "motech/display_mode.h"

/** True when the first size sorts before the second. */
static bool size_before(MoTechDisplaySize a, MoTechDisplaySize b) {
    return a.width != b.width ? a.width < b.width : a.height < b.height;
}

/** Puts a size in its place of a rising list that holds each size once. */
static void add_size(MoTechDisplaySize *sizes, size_t *count, MoTechDisplaySize size) {
    size_t at = 0;
    while (at < *count && size_before(sizes[at], size)) {
        at++;
    }
    if (at < *count && !size_before(size, sizes[at])) {
        return;
    }
    for (size_t i = *count; i > at; i--) {
        sizes[i] = sizes[i - 1];
    }
    sizes[at] = size;
    (*count)++;
}

int motech_display_mode_sizes(const MoTechDisplayMode *modes, size_t mode_count,
                              MoTechDisplaySize *sizes, size_t capacity, size_t *count) {
    if (!modes || !sizes || !count) {
        return MOTECH_ERR_INVALID;
    }
    if (capacity < mode_count) {
        return MOTECH_ERR_FULL;
    }
    for (size_t i = 0; i < mode_count; i++) {
        if (modes[i].width == 0 || modes[i].height == 0) {
            return MOTECH_ERR_INVALID;
        }
    }
    size_t held = 0;
    for (size_t i = 0; i < mode_count; i++) {
        add_size(sizes, &held, (MoTechDisplaySize){modes[i].width, modes[i].height});
    }
    *count = held;
    return MOTECH_OK;
}

/** The nearest whole hertz of a rate. */
static uint32_t whole_hz(uint32_t mhz) {
    uint32_t half = MOTECH_MILLIHERTZ_PER_HERTZ / 2;
    uint32_t up = mhz % MOTECH_MILLIHERTZ_PER_HERTZ >= half ? 1 : 0;
    return mhz / MOTECH_MILLIHERTZ_PER_HERTZ + up;
}

/** True for a rate that a numeric cap can hold. */
static bool cap_holds(uint32_t hz) {
    return hz >= MOTECH_FRAME_LIMIT_MIN_HZ && hz <= MOTECH_FRAME_LIMIT_HZ_RANGE;
}

/** Puts a cap in its place of the rising caps, once. A rate that no cap holds adds none. */
static void add_cap(MoTechFrameLimit *caps, size_t *count, uint32_t hz) {
    if (!cap_holds(hz)) {
        return;
    }
    size_t at = 0;
    while (at < *count && caps[at].hz < hz) {
        at++;
    }
    if (at < *count && caps[at].hz == hz) {
        return;
    }
    for (size_t i = *count; i > at; i--) {
        caps[i] = caps[i - 1];
    }
    caps[at] = (MoTechFrameLimit){MOTECH_FRAME_LIMIT_FIXED, hz};
    (*count)++;
}

/** Adds the current rate with its whole divisors and multiples. */
static void add_family(MoTechFrameLimit *caps, size_t *count, uint32_t hz) {
    add_cap(caps, count, hz);
    for (uint32_t factor = 2; factor <= MOTECH_DISPLAY_MODE_FACTOR_MAX; factor++) {
        if (hz % factor == 0) {
            add_cap(caps, count, hz / factor);
        }
        if (hz <= MOTECH_FRAME_LIMIT_HZ_RANGE / factor) {
            add_cap(caps, count, hz * factor);
        }
    }
}

int motech_display_mode_frame_limits(const MoTechDisplayMode *modes, size_t mode_count,
                                     uint32_t current_mhz, uint32_t console_hz,
                                     MoTechFrameLimit *choices, size_t capacity, size_t *count) {
    bool listed = modes || mode_count == 0;
    if (!listed || !cap_holds(console_hz) || !choices || !count) {
        return MOTECH_ERR_INVALID;
    }
    if (capacity < MOTECH_DISPLAY_MODE_LIMITS_EXTRA ||
        capacity - MOTECH_DISPLAY_MODE_LIMITS_EXTRA < mode_count) {
        return MOTECH_ERR_FULL;
    }
    MoTechFrameLimit *caps = choices + 1;
    size_t held = 0;
    for (size_t i = 0; i < mode_count; i++) {
        add_cap(caps, &held, whole_hz(modes[i].refresh_mhz));
    }
    add_family(caps, &held, whole_hz(current_mhz));
    add_cap(caps, &held, console_hz);
    choices[0] = (MoTechFrameLimit){MOTECH_FRAME_LIMIT_AUTO, 0};
    choices[held + 1] = (MoTechFrameLimit){MOTECH_FRAME_LIMIT_UNLIMITED, 0};
    *count = held + 2;
    return MOTECH_OK;
}
