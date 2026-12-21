#ifndef MOTECH_UI_H
#define MOTECH_UI_H

#include "motech/status.h"

MOTECH_EXTERN_C_BEGIN

typedef struct MoTechRect {
    float x, y, w, h;
} MoTechRect;

typedef struct MoTechInsets {
    float left, top, right, bottom;
} MoTechInsets;

/*
 * 9 slice. Fills out[9] row by row: top left, top, top right, left, center,
 * right, bottom left, bottom, bottom right. Insets that do not fit shrink
 * together. The same call splits a source texture rect.
 */
void motech_ui_nine_slice(MoTechRect dst, MoTechInsets insets, MoTechRect out[9]);

#define MOTECH_UI_MAX_SAFE_PERCENT 15.0f

/* Safe zone: `percent` (clamped to 0..15) of each dimension is cut from every side. */
MoTechRect motech_ui_safe_rect(float width, float height, float percent);

typedef enum MoTechAnchor {
    MOTECH_ANCHOR_TOP_LEFT = 0,
    MOTECH_ANCHOR_TOP_RIGHT,
    MOTECH_ANCHOR_BOTTOM_LEFT,
    MOTECH_ANCHOR_BOTTOM_RIGHT,
    MOTECH_ANCHOR_CENTER
} MoTechAnchor;

typedef struct MoTechUiLayout {
    MoTechRect screen;
    MoTechRect safe;   /* corners anchor to this */
    MoTechRect center; /* centered in safe, at most max_aspect wide */
} MoTechUiLayout;

/* max_aspect <= 0 disables the center limit. Ultrawide screens keep the center column narrow. */
void motech_ui_layout_compute(MoTechUiLayout *layout, float width, float height, float safe_percent,
                              float max_aspect);

/* Offsets move the element inward from its corner. For the center they move right and down. */
MoTechRect motech_ui_anchor_rect(const MoTechUiLayout *layout, MoTechAnchor anchor, float w,
                                 float h, float off_x, float off_y);

/*
 * Transition helpers take any delta time. A zero or negative dt changes nothing,
 * an infinite dt arrives at the target, and splitting dt in parts gives the same
 * result as one step, so the result does not depend on the refresh rate.
 */
float motech_ui_approach(float current, float target, float rate, double dt);
float motech_ui_smooth(float current, float target, float rate, double dt);

typedef struct MoTechUiTransition {
    float from, to, duration, elapsed;
} MoTechUiTransition;

void motech_ui_transition_start(MoTechUiTransition *t, float from, float to, float duration);
void motech_ui_transition_advance(MoTechUiTransition *t, double dt);
/* Eased with smoothstep. */
float motech_ui_transition_value(const MoTechUiTransition *t);
int motech_ui_transition_done(const MoTechUiTransition *t);

MOTECH_EXTERN_C_END

#endif
