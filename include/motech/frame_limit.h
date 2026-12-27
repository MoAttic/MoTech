#ifndef MOTECH_FRAME_LIMIT_H
#define MOTECH_FRAME_LIMIT_H

#include <stddef.h>
#include <stdint.h>

#include "motech/cvar.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The two picture pacing options that every game shares: Sync and Frame Limit. One Frame
 * Limit holds Auto, a numeric cap or Unlimited, so a game MUST NOT add a second unlock toggle. The
 * choices of Frame Limit and Resolution follow the modes a host detected, so no game holds a table
 * of sizes or rates.
 */

/* The archived cvars that hold the saved choices, and the names of their menu rows. */
#define MOTECH_CVAR_R_SYNC "r_sync"             /* "off", "vsync" or "vrr" */
#define MOTECH_CVAR_R_FRAMELIMIT "r_frameLimit" /* "auto", "unlimited" or a number of Hz */
#define MOTECH_SYNC_ROW_LABEL "Sync"
#define MOTECH_FRAME_LIMIT_ROW_LABEL "Frame Limit"

/* The lowest numeric cap, and the highest that millihertz in 32 bits can hold. The second is the
 * range of the number and no ceiling of the pacer. */
constexpr uint32_t MOTECH_FRAME_LIMIT_MIN_HZ = 1;
constexpr uint32_t MOTECH_FRAME_LIMIT_HZ_RANGE = UINT32_MAX / 1000;
/* The cap of Unlimited: the pacer holds no frame back. */
constexpr uint32_t MOTECH_FRAME_LIMIT_UNCAPPED = 0;
/* How far Auto stays under the display refresh with VRR, so the picture stays in the VRR range. */
constexpr uint32_t MOTECH_FRAME_LIMIT_VRR_HEADROOM_HZ = 3;
/* Rates of displays and caps are in millihertz, so that a 59.94 Hz display is exact. */
constexpr uint32_t MOTECH_MILLIHERTZ_PER_HERTZ = 1000;
/* The most bytes of a saved value or a label, with its NUL. */
constexpr size_t MOTECH_FRAME_LIMIT_TEXT_MAX = 16;

/**
 * How a finished picture meets the refresh of the display.
 * @behavior Names no synchronization, vertical sync or a variable refresh rate.
 * @invariant The values are dense from 0.
 */
typedef enum MoTechSyncMode {
    MOTECH_SYNC_OFF = 0,
    MOTECH_SYNC_VSYNC,
    MOTECH_SYNC_VRR,
    MOTECH_SYNC_COUNT
} MoTechSyncMode;

/**
 * The three kinds of a Frame Limit choice.
 * @behavior Follows the display, holds a numeric cap or holds no cap.
 * @invariant The kinds exclude each other. A zero value is Auto.
 */
typedef enum MoTechFrameLimitKind {
    MOTECH_FRAME_LIMIT_AUTO = 0,
    MOTECH_FRAME_LIMIT_FIXED,
    MOTECH_FRAME_LIMIT_UNLIMITED
} MoTechFrameLimitKind;

/**
 * The one Frame Limit choice.
 * @behavior Names the kind, and the cap of a fixed choice.
 * @invariant `hz` is within the numeric range for a fixed choice and 0 for every other kind.
 */
typedef struct MoTechFrameLimit {
    MoTechFrameLimitKind kind;
    uint32_t hz;
} MoTechFrameLimit;

/**
 * The state of the frame pacer of one picture loop.
 * @behavior Holds the time at which the next frame is due.
 * @invariant A zeroed pacer is new and admits its first frame at once.
 */
typedef struct MoTechFramePacer {
    uint64_t due_ns;
    bool started;
} MoTechFramePacer;

/**
 * Reads a saved Sync value.
 * @behavior Accepts exactly "off", "vsync" or "vrr".
 * @invariant Any other text returns MOTECH_ERR_INVALID and leaves `mode` unchanged.
 */
[[nodiscard]] int motech_sync_mode_parse(const char *text, MoTechSyncMode *mode);
/**
 * Names the saved value of a Sync mode.
 * @behavior Returns "off", "vsync" or "vrr", or nullptr for a value outside the modes.
 * @invariant The result is a read only string.
 */
MOTECH_NULLABLE(const char *) motech_sync_mode_key(MoTechSyncMode mode);
/**
 * Names the menu entry of a Sync mode.
 * @behavior Returns "Off", "VSync" or "VRR", or nullptr for a value outside the modes.
 * @invariant The result is a read only string.
 */
MOTECH_NULLABLE(const char *) motech_sync_mode_label(MoTechSyncMode mode);

/**
 * Reads a saved Frame Limit value.
 * @behavior Accepts "auto", "unlimited" or plain decimal digits within the numeric range, with no
 * sign, space or leading zero.
 * @invariant Any other text returns MOTECH_ERR_INVALID and leaves `limit` unchanged.
 */
[[nodiscard]] int motech_frame_limit_parse(const char *text, MoTechFrameLimit *limit);
/**
 * Writes the saved value of a Frame Limit.
 * @behavior Writes the text that motech_frame_limit_parse reads back as the same choice.
 * @invariant An invalid choice returns MOTECH_ERR_INVALID and a short buffer MOTECH_ERR_FULL.
 */
[[nodiscard]] int motech_frame_limit_key(MoTechFrameLimit limit, char *text, size_t size);
/**
 * Writes the menu entry of a Frame Limit.
 * @behavior Writes "Auto", "Unlimited" or the number followed by " Hz".
 * @invariant An invalid choice returns MOTECH_ERR_INVALID and a short buffer MOTECH_ERR_FULL.
 */
[[nodiscard]] int motech_frame_limit_label(MoTechFrameLimit limit, char *text, size_t size);

/**
 * Turns the two options into the frame cap of the picture.
 * @behavior Auto gives the refresh of the active display, less the headroom with VRR. A numeric cap
 * gives that number with every Sync mode. Unlimited gives MOTECH_FRAME_LIMIT_UNCAPPED. All rates
 * are in millihertz.
 * @invariant `display_mhz` is read for Auto only. Auto without a refresh rate, or with VRR on a
 * display at or under the headroom, returns MOTECH_ERR_INVALID, as do an invalid mode or choice
 * and a null `cap_mhz`. A refused call writes nothing.
 */
[[nodiscard]] int motech_frame_limit_cap(MoTechSyncMode sync, MoTechFrameLimit limit,
                                         uint32_t display_mhz, uint32_t *cap_mhz);

/**
 * Decides whether the picture loop draws a frame now.
 * @behavior Returns 1 when a frame is due and 0 when it is early. Frames keep an even grid at the
 * cap. A loop that falls a whole frame behind starts a new grid and draws no burst to catch up.
 * @invariant By any time, the frames admitted since a grid began never outnumber the cap, so no
 * extra frame queues behind the display. `now_ns` MUST come from a monotonic clock. A cap of
 * MOTECH_FRAME_LIMIT_UNCAPPED admits every call and ends the grid. A null pacer returns
 * MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_frame_pacer_admit(MoTechFramePacer *pacer, uint64_t now_ns,
                                           uint32_t cap_mhz);

/**
 * Creates the two archived cvars of the options.
 * @behavior Registers r_sync with the mode that the game names and r_frameLimit with "unlimited",
 * so only the Sync mode paces the display until a player sets a cap. Makes both refuse any text
 * that does not parse. A cvar that exists keeps its value.
 * @invariant A null registry, an invalid mode or a held value that does not parse returns an error.
 */
[[nodiscard]] int motech_frame_limit_register(MoTechCvarRegistry *cvars, MoTechSyncMode sync);
/**
 * Reads the two options from their cvars.
 * @behavior Writes the Sync mode and the Frame Limit that are in force.
 * @invariant A missing cvar returns MOTECH_ERR_NOT_FOUND. A refused call writes nothing.
 */
[[nodiscard]] int motech_frame_limit_read(const MoTechCvarRegistry *cvars, MoTechSyncMode *sync,
                                          MoTechFrameLimit *limit);

/* The most that a current rate is divided or multiplied by. */
constexpr uint32_t MOTECH_DISPLAY_MODE_FACTOR_MAX = 4;
/* The Frame Limit choices that can exist beyond one for each detected mode: Auto, Unlimited, the
 * current rate, the console rate and each divisor and multiple of the current rate. */
constexpr size_t MOTECH_DISPLAY_MODE_LIMITS_EXTRA =
    4 + 2 * (size_t)(MOTECH_DISPLAY_MODE_FACTOR_MAX - 1);

/**
 * One mode that the host detected on the active monitor.
 * @behavior Holds a size in the units of the host and a refresh rate in millihertz.
 * @invariant The size is never 0. A rate of 0 means the host does not know it.
 */
typedef struct MoTechDisplayMode {
    uint32_t width;
    uint32_t height;
    uint32_t refresh_mhz;
} MoTechDisplayMode;

/**
 * One size of the Resolution option.
 * @behavior Holds a width and a height in the units of the host.
 * @invariant Neither is 0.
 */
typedef struct MoTechDisplaySize {
    uint32_t width;
    uint32_t height;
} MoTechDisplaySize;

/**
 * Lists the unique sizes of the detected modes.
 * @behavior Writes each size once, rising by width and then by height.
 * @invariant `capacity` MUST be `mode_count` or more, else MOTECH_ERR_FULL. A null pointer or a
 * mode with a size of 0 returns MOTECH_ERR_INVALID. A refused call writes nothing.
 */
[[nodiscard]] int motech_display_mode_sizes(const MoTechDisplayMode *modes, size_t mode_count,
                                            MoTechDisplaySize *sizes, size_t capacity,
                                            size_t *count);
/**
 * The active monitor as a host detected it, and the console that the game comes from.
 * @behavior Holds the detected modes, the current refresh rate in millihertz and the field rate of
 * the console in hertz.
 * @invariant `modes` may be null when `mode_count` is 0. A `current_mhz` of 0 means unknown.
 */
typedef struct MoTechDisplayMonitor {
    const MoTechDisplayMode *modes;
    size_t mode_count;
    uint32_t current_mhz;
    uint32_t console_hz;
} MoTechDisplayMonitor;

/**
 * Lists the Frame Limit choices of the active monitor.
 * @behavior Writes Auto, then rising numeric caps, then Unlimited. The caps are each detected rate,
 * the current rate, its whole divisors and multiples up to the factor and the console rate, each
 * once and in whole hertz. Auto follows the current rate, or stays under it with VRR.
 * @invariant `capacity` MUST be the mode count plus MOTECH_DISPLAY_MODE_LIMITS_EXTRA or more, else
 * MOTECH_ERR_FULL. A current rate of 0 adds no cap of its own. A console rate of 0 or above the
 * numeric range, or a null pointer, returns MOTECH_ERR_INVALID. A refused call writes nothing.
 */
[[nodiscard]] int motech_display_mode_frame_limits(const MoTechDisplayMonitor *monitor,
                                                   MoTechFrameLimit *choices, size_t capacity,
                                                   size_t *count);

#endif
