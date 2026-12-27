#include "motech/frame_limit.h"

#include <string.h>

#include "motech/text.h"

/* One second in nanoseconds, times the millihertz of one hertz. */
constexpr uint64_t NS_MILLIHERTZ = 1000000000000u;
constexpr uint32_t DECIMAL = 10;

static const char *const SYNC_KEYS[MOTECH_SYNC_COUNT] = {"off", "vsync", "vrr"};
static const char *const SYNC_LABELS[MOTECH_SYNC_COUNT] = {"Off", "VSync", "VRR"};

/** The words that one spelling of a Frame Limit uses. */
typedef struct Words {
    const char *follow;    /* for Auto */
    const char *unlimited; /* for Unlimited */
    const char *suffix;    /* after a number */
} Words;

static const Words KEYS = {"auto", "unlimited", ""};
static const Words LABELS = {"Auto", "Unlimited", " Hz"};

/** True for a value inside the modes. */
static bool sync_valid(MoTechSyncMode mode) {
    return mode >= MOTECH_SYNC_OFF && mode < MOTECH_SYNC_COUNT;
}

/** True when the number of hertz fits the kind of the choice. */
static bool limit_valid(MoTechFrameLimit limit) {
    switch (limit.kind) {
    case MOTECH_FRAME_LIMIT_AUTO:
    case MOTECH_FRAME_LIMIT_UNLIMITED:
        return limit.hz == 0;
    case MOTECH_FRAME_LIMIT_FIXED: {
        bool enough = limit.hz >= MOTECH_FRAME_LIMIT_MIN_HZ;
        return enough && limit.hz <= MOTECH_FRAME_LIMIT_HZ_RANGE;
    }
    }
    return false;
}

int motech_sync_mode_parse(const char *text, MoTechSyncMode *mode) {
    if (!text || !mode) {
        return MOTECH_ERR_INVALID;
    }
    for (int i = 0; i < MOTECH_SYNC_COUNT; i++) {
        if (strcmp(text, SYNC_KEYS[i]) == 0) {
            *mode = (MoTechSyncMode)i;
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_INVALID;
}

const char *motech_sync_mode_key(MoTechSyncMode mode) {
    return sync_valid(mode) ? SYNC_KEYS[mode] : nullptr;
}

const char *motech_sync_mode_label(MoTechSyncMode mode) {
    return sync_valid(mode) ? SYNC_LABELS[mode] : nullptr;
}

/** Reads a numeric cap: digits only, no leading zero, within the range of the number. */
static int parse_hz(const char *text, uint32_t *hz) {
    if (text[0] == '0' || text[0] == '\0') {
        return MOTECH_ERR_INVALID;
    }
    uint32_t value = 0;
    for (const char *at = text; *at != '\0'; at++) {
        if (*at < '0' || *at > '9') {
            return MOTECH_ERR_INVALID;
        }
        uint32_t digit = (uint32_t)(*at - '0');
        if (value > (MOTECH_FRAME_LIMIT_HZ_RANGE - digit) / DECIMAL) {
            return MOTECH_ERR_INVALID;
        }
        value = value * DECIMAL + digit;
    }
    *hz = value;
    return MOTECH_OK;
}

int motech_frame_limit_parse(const char *text, MoTechFrameLimit *limit) {
    if (!text || !limit) {
        return MOTECH_ERR_INVALID;
    }
    if (strcmp(text, KEYS.follow) == 0) {
        *limit = (MoTechFrameLimit){MOTECH_FRAME_LIMIT_AUTO, 0};
        return MOTECH_OK;
    }
    if (strcmp(text, KEYS.unlimited) == 0) {
        *limit = (MoTechFrameLimit){MOTECH_FRAME_LIMIT_UNLIMITED, 0};
        return MOTECH_OK;
    }
    uint32_t hz = 0;
    int status = parse_hz(text, &hz);
    if (status == MOTECH_OK) {
        *limit = (MoTechFrameLimit){MOTECH_FRAME_LIMIT_FIXED, hz};
    }
    return status;
}

/** Writes a choice in the given words. */
static int write_limit(MoTechFrameLimit limit, const Words *words, char *text, size_t size) {
    if (!text || !limit_valid(limit)) {
        return MOTECH_ERR_INVALID;
    }
    if (limit.kind == MOTECH_FRAME_LIMIT_AUTO) {
        return motech_text_format(text, size, "%s", words->follow);
    }
    if (limit.kind == MOTECH_FRAME_LIMIT_UNLIMITED) {
        return motech_text_format(text, size, "%s", words->unlimited);
    }
    return motech_text_format(text, size, "%u%s", (unsigned)limit.hz, words->suffix);
}

int motech_frame_limit_key(MoTechFrameLimit limit, char *text, size_t size) {
    return write_limit(limit, &KEYS, text, size);
}

int motech_frame_limit_label(MoTechFrameLimit limit, char *text, size_t size) {
    return write_limit(limit, &LABELS, text, size);
}

/** The Auto cap of a display, or 0 when the display gives no usable rate. */
static uint32_t auto_cap(MoTechSyncMode sync, uint32_t display_mhz) {
    uint32_t headroom = 0;
    if (sync == MOTECH_SYNC_VRR) {
        headroom = MOTECH_FRAME_LIMIT_VRR_HEADROOM_HZ * MOTECH_MILLIHERTZ_PER_HERTZ;
    }
    if (display_mhz <= headroom) {
        return 0;
    }
    return display_mhz - headroom;
}

int motech_frame_limit_cap(MoTechSyncMode sync, MoTechFrameLimit limit, uint32_t display_mhz,
                           uint32_t *cap_mhz) {
    bool known = sync_valid(sync) && limit_valid(limit);
    if (!known || !cap_mhz) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t cap = 0;
    switch (limit.kind) {
    case MOTECH_FRAME_LIMIT_AUTO:
        cap = auto_cap(sync, display_mhz);
        if (cap == 0) {
            return MOTECH_ERR_INVALID;
        }
        break;
    case MOTECH_FRAME_LIMIT_FIXED:
        cap = limit.hz * MOTECH_MILLIHERTZ_PER_HERTZ;
        break;
    case MOTECH_FRAME_LIMIT_UNLIMITED:
        cap = MOTECH_FRAME_LIMIT_UNCAPPED;
        break;
    }
    *cap_mhz = cap;
    return MOTECH_OK;
}

int motech_frame_pacer_admit(MoTechFramePacer *pacer, uint64_t now_ns, uint32_t cap_mhz) {
    if (!pacer) {
        return MOTECH_ERR_INVALID;
    }
    if (cap_mhz == MOTECH_FRAME_LIMIT_UNCAPPED) {
        pacer->started = false;
        return 1;
    }
    if (pacer->started && now_ns < pacer->due_ns) {
        return 0;
    }
    /* rounded up, so the grid is never faster than the cap */
    uint64_t interval = (NS_MILLIHERTZ + cap_mhz - 1) / cap_mhz;
    bool anew = !pacer->started || now_ns - pacer->due_ns >= interval;
    pacer->due_ns = (anew ? now_ns : pacer->due_ns) + interval;
    pacer->started = true;
    return 1;
}

/** The cvar validator of the Sync value. */
static bool sync_text_valid(void *user, const char *value) {
    (void)user;
    MoTechSyncMode mode = MOTECH_SYNC_OFF;
    return motech_sync_mode_parse(value, &mode) == MOTECH_OK;
}

/** The cvar validator of the Frame Limit value. */
static bool limit_text_valid(void *user, const char *value) {
    (void)user;
    MoTechFrameLimit limit = {0};
    return motech_frame_limit_parse(value, &limit) == MOTECH_OK;
}

/** Creates one archived cvar and guards its text. */
static int add_cvar(MoTechCvarRegistry *cvars, const char *name, const char *def,
                    MoTechCvarValidateFn valid) {
    if (!motech_cvar_register(cvars, name, def, MOTECH_CVAR_ARCHIVE)) {
        return MOTECH_ERR_NOMEM;
    }
    return motech_cvar_set_validator(cvars, name, valid, nullptr);
}

int motech_frame_limit_register(MoTechCvarRegistry *cvars, MoTechSyncMode sync) {
    if (!cvars || !sync_valid(sync)) {
        return MOTECH_ERR_INVALID;
    }
    int status = add_cvar(cvars, MOTECH_CVAR_R_SYNC, SYNC_KEYS[sync], sync_text_valid);
    if (status != MOTECH_OK) {
        return status;
    }
    return add_cvar(cvars, MOTECH_CVAR_R_FRAMELIMIT, KEYS.unlimited, limit_text_valid);
}

int motech_frame_limit_read(const MoTechCvarRegistry *cvars, MoTechSyncMode *sync,
                            MoTechFrameLimit *limit) {
    if (!cvars || !sync || !limit) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechCvar *mode_cvar = motech_cvar_find(cvars, MOTECH_CVAR_R_SYNC);
    const MoTechCvar *limit_cvar = motech_cvar_find(cvars, MOTECH_CVAR_R_FRAMELIMIT);
    if (!mode_cvar || !limit_cvar) {
        return MOTECH_ERR_NOT_FOUND;
    }
    MoTechSyncMode mode = MOTECH_SYNC_OFF;
    MoTechFrameLimit held = {0};
    int status = motech_sync_mode_parse(mode_cvar->string, &mode);
    if (status == MOTECH_OK) {
        status = motech_frame_limit_parse(limit_cvar->string, &held);
    }
    if (status == MOTECH_OK) {
        *sync = mode;
        *limit = held;
    }
    return status;
}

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

int motech_display_mode_frame_limits(const MoTechDisplayMonitor *monitor, MoTechFrameLimit *choices,
                                     size_t capacity, size_t *count) {
    if (!monitor || !choices || !count) {
        return MOTECH_ERR_INVALID;
    }
    bool listed = monitor->modes || monitor->mode_count == 0;
    if (!listed || !cap_holds(monitor->console_hz)) {
        return MOTECH_ERR_INVALID;
    }
    if (capacity < MOTECH_DISPLAY_MODE_LIMITS_EXTRA ||
        capacity - MOTECH_DISPLAY_MODE_LIMITS_EXTRA < monitor->mode_count) {
        return MOTECH_ERR_FULL;
    }
    MoTechFrameLimit *caps = choices + 1;
    size_t held = 0;
    for (size_t i = 0; i < monitor->mode_count; i++) {
        add_cap(caps, &held, whole_hz(monitor->modes[i].refresh_mhz));
    }
    add_family(caps, &held, whole_hz(monitor->current_mhz));
    add_cap(caps, &held, monitor->console_hz);
    choices[0] = (MoTechFrameLimit){MOTECH_FRAME_LIMIT_AUTO, 0};
    choices[held + 1] = (MoTechFrameLimit){MOTECH_FRAME_LIMIT_UNLIMITED, 0};
    *count = held + 2;
    return MOTECH_OK;
}
