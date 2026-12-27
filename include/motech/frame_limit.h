#ifndef MOTECH_FRAME_LIMIT_H
#define MOTECH_FRAME_LIMIT_H

#include <stddef.h>
#include <stdint.h>

#include "motech/cvar.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The two picture pacing options that every game shares: Sync and Frame Limit. One Frame
 * Limit holds Auto, a numeric cap or Unlimited, so a game MUST NOT add a second unlock toggle.
 */

/* The archived cvars that hold the saved choices, and the names of their menu rows. */
#define MOTECH_CVAR_R_SYNC "r_sync"             /* "off", "vsync" or "vrr" */
#define MOTECH_CVAR_R_FRAMELIMIT "r_frameLimit" /* "auto", "unlimited" or a number of Hz */
#define MOTECH_SYNC_ROW_LABEL "Sync"
#define MOTECH_FRAME_LIMIT_ROW_LABEL "Frame Limit"

/* The lowest and highest numeric cap. The highest is also the ceiling of Auto and Unlimited. */
constexpr uint32_t MOTECH_FRAME_LIMIT_MIN_HZ = 1;
constexpr uint32_t MOTECH_FRAME_LIMIT_MAX_HZ = 2000;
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
 * @behavior Follows the display, holds a numeric cap or lifts the cap to the engine ceiling.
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
 * Counts the entries of the Frame Limit selector.
 * @behavior Returns the number of listed choices: Auto, the common numeric caps and Unlimited.
 * @invariant A saved numeric cap outside the list stays valid.
 */
size_t motech_frame_limit_choice_count(void);
/**
 * Reads one entry of the Frame Limit selector.
 * @behavior Writes the choice at the index, from Auto first through rising caps to Unlimited.
 * @invariant An index past the end returns MOTECH_ERR_NOT_FOUND and writes nothing.
 */
[[nodiscard]] int motech_frame_limit_choice(size_t index, MoTechFrameLimit *limit);

/**
 * Turns the two options into the frame cap of the picture.
 * @behavior Auto gives the refresh of the active display, less the headroom with VRR, and never
 * more than the ceiling. A numeric cap gives that number with every Sync mode. Unlimited gives the
 * ceiling. All rates are in millihertz.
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
 * extra frame queues behind the display. `now_ns` MUST come from a monotonic clock. A null pacer
 * or a cap of 0 returns MOTECH_ERR_INVALID.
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

#endif
