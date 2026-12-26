#ifndef MOTECH_UI_SCREEN_H
#define MOTECH_UI_SCREEN_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"
#include "motech/ui.h"
#include "motech/ui_region.h"

/**
 * @module Declarative screen types: each states its 9 rect frame, its content slots, its page
 * durations and its enter and exit sound cues. Borders, paddings and content sizes are fractions of
 * the shorter side of the frame, so a wider or taller surface never changes a shape. A caller MUST
 * check the status of a call before it reads an output.
 */

/** Most content slots of one screen type. */
#define MOTECH_UI_SCREEN_MAX_SLOTS 64
/** Largest border of a frame, so two opposite borders always fit its shorter side. */
#define MOTECH_UI_SCREEN_MAX_BORDER 0.5f
/** The cue id of silence. */
#define MOTECH_UI_SCREEN_SILENT 0u

/**
 * What a screen type frames with its nine parts.
 * @behavior SURFACE frames the whole surface, SAFE the safe rectangle and COLUMN the center column
 * of at most max_aspect.
 * @invariant MOTECH_UI_FRAMING_SURFACE is 0.
 */
typedef enum MoTechUiFraming {
    MOTECH_UI_FRAMING_SURFACE = 0,
    MOTECH_UI_FRAMING_SAFE,
    MOTECH_UI_FRAMING_COLUMN
} MoTechUiFraming;

/**
 * One content slot of a screen type.
 * @behavior Names the region that bounds and anchors the content, the padding inside the region and
 * the policy and natural size of the content.
 * @invariant The policy is never MOTECH_UI_REGION_STRETCH.
 */
typedef struct MoTechUiScreenSlot {
    uint32_t id;
    MoTechUiRegion region;
    MoTechInsets pad;
    MoTechUiRegionContent content;
} MoTechUiScreenSlot;

/**
 * A screen type. It knows nothing of what a game shows in it.
 * @behavior Holds the frame, the slots, the page durations in seconds and the two sound cue ids.
 * @invariant The type is constant data that owns nothing. safe_percent is 0 for SURFACE framing and
 * max_aspect is above 0 for COLUMN framing only. A cue id of 0 is silence.
 */
typedef struct MoTechUiScreenType {
    MoTechUiFraming framing;
    float safe_percent, max_aspect;
    MoTechInsets borders;
    const MoTechUiScreenSlot *slots MOTECH_COUNTED_BY(slot_count);
    size_t slot_count;
    double enter_seconds, exit_seconds;
    uint32_t enter_cue, exit_cue;
} MoTechUiScreenType;

/**
 * A screen type resolved on a surface.
 * @behavior Holds the frame, its shorter side and its nine parts in the order of MoTechUiRegion.
 * @invariant unit is the length that the fractions of the type count in.
 */
typedef struct MoTechUiScreenLayout {
    MoTechRect frame;
    float unit;
    MoTechRect cells[MOTECH_UI_REGION_COUNT];
} MoTechUiScreenLayout;

/**
 * Tests a declaration.
 * @behavior Returns MOTECH_OK for a type that every call here accepts.
 * @invariant MOTECH_ERR_INVALID for a null type, an unknown framing or region, framing values that
 * do not match the framing, a safe percent above MOTECH_UI_MAX_SAFE_PERCENT, a border outside 0 to
 * MOTECH_UI_SCREEN_MAX_BORDER, a negative or unbounded padding or duration, a content size that is
 * not finite and positive, a STRETCH or unknown policy, a repeated slot id, too many slots or
 * counted slots that are missing.
 */
[[nodiscard]] int motech_ui_screen_check(const MoTechUiScreenType *type);

/**
 * Cuts the frame of a screen type on a surface.
 * @behavior Writes the frame, its unit and the nine parts that the borders cut from it.
 * @invariant Leaves out unchanged on failure: MOTECH_ERR_INVALID for a type that
 * motech_ui_screen_check refuses, a size that is not finite and positive or a null out. Corners
 * keep the shape of their borders on every surface.
 */
[[nodiscard]] int motech_ui_screen_resolve(const MoTechUiScreenType *type, float width,
                                           float height, MoTechUiScreenLayout *out);

/**
 * Places the content of one slot.
 * @behavior Writes the run that the slot's policy puts in its padded region.
 * @invariant Leaves out unchanged on failure: MOTECH_ERR_NOT_FOUND for an unknown id and the
 * refusals of motech_ui_screen_check and motech_ui_region_place.
 */
[[nodiscard]] int motech_ui_screen_slot(const MoTechUiScreenType *type,
                                        const MoTechUiScreenLayout *layout, uint32_t id,
                                        MoTechUiRegionSlots *out);

/**
 * Reads the cue of a phase change, for pages that a caller moves itself or through a stack.
 * @behavior Returns the enter cue when a page turns toward shown and the exit cue when it turns
 * toward shut.
 * @invariant A change that keeps the direction, such as ENTER to OPEN or EXIT to CLOSED, returns
 * MOTECH_UI_SCREEN_SILENT, as does a silent type on every change.
 */
[[nodiscard]] uint32_t motech_ui_screen_cue(const MoTechUiScreenType *type, MoTechUiPhase before,
                                            MoTechUiPhase after);

/**
 * Opens a page of a screen type and reports its cue. Set the page up with the durations of the
 * type.
 * @behavior Does motech_ui_page_open and returns the cue to play.
 * @invariant Returns MOTECH_UI_SCREEN_SILENT for a page that was already entering or open.
 */
[[nodiscard]] uint32_t motech_ui_screen_open(const MoTechUiScreenType *type, MoTechUiPage *page);

/**
 * Closes a page of a screen type and reports its cue.
 * @behavior Does motech_ui_page_close and returns the cue to play.
 * @invariant Returns MOTECH_UI_SCREEN_SILENT for a page that was already exiting or shut.
 */
[[nodiscard]] uint32_t motech_ui_screen_close(const MoTechUiScreenType *type, MoTechUiPage *page);

#endif
