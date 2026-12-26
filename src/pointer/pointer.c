#include "motech/pointer.h"

#include <float.h>
#include <math.h>

/** Float rounding of a fitted edge, as a fraction of the fitted size, that still counts as inside.
 */
constexpr float EDGE_SLACK = 1e-5f;

/** The rounding of an edge position in steps of the window size, for a fit far thinner than it. */
constexpr float EDGE_STEPS = 2.0f * FLT_EPSILON;

/** True when a fraction of the fitted size is inside it, allowing for the rounding of its edges.
 * A fraction that overflowed is outside, even when the allowance overflowed too. */
static bool on_fit(float f, float fitted, float window) {
    float slack = EDGE_SLACK + EDGE_STEPS * window / fitted;
    return isfinite(f) && f >= -slack && f <= 1.0f + slack;
}

/** Clamps a fraction into 0 to 1. */
static float clamp_unit(float f) {
    if (f < 0.0f) {
        return 0.0f;
    }
    return f > 1.0f ? 1.0f : f;
}

/** True for a finite value above zero. */
static bool positive(float v) {
    return isfinite(v) && v > 0.0f;
}

/** True when both coordinates are finite. */
static bool point_ok(MoTechPointerPoint p) {
    return isfinite(p.x) && isfinite(p.y);
}

/** True when the box kind is one of the named kinds. */
static bool kind_ok(MoTechPointerBoxKind kind) {
    return (int)kind >= (int)MOTECH_POINTER_BUTTON && (int)kind <= (int)MOTECH_POINTER_TAB;
}

/** True when the point is inside the rectangle, left and top edge in, right and bottom edge out. */
static bool contains(MoTechViewportRect r, MoTechPointerPoint p) {
    bool across = p.x >= r.x && p.x < r.x + r.w;
    bool down = p.y >= r.y && p.y < r.y + r.h;
    return across && down;
}

/** True when the box is a slider with a finite track of positive size. */
static bool track_ok(const MoTechPointerBox *box) {
    bool placed =
        box->kind == MOTECH_POINTER_SLIDER && isfinite(box->track.x) && isfinite(box->track.y);
    return placed && positive(box->track.w) && positive(box->track.h);
}

/** The level fraction of a point along a track, held to 0 to 1. */
static float level_at(MoTechViewportRect track, MoTechPointerPoint p) {
    return clamp_unit((p.x - track.x) / track.w);
}

/** True when no two boxes share an id, so a press, a drag and a release name one box. */
static bool ids_unique(const MoTechPointerBox *boxes, size_t count) {
    for (size_t i = 1; i < count; i++) {
        for (size_t k = 0; k < i; k++) {
            if (boxes[k].id == boxes[i].id) {
                return false;
            }
        }
    }
    return true;
}

/** Finds the box with an id, or returns null. */
static const MoTechPointerBox *find_id(const MoTechPointerBox *boxes, size_t count, uint32_t id) {
    for (size_t i = 0; i < count; i++) {
        if (boxes[i].id == id) {
            return &boxes[i];
        }
    }
    return nullptr;
}

int motech_pointer_state_init(MoTechPointerState *state) {
    if (!state) {
        return MOTECH_ERR_INVALID;
    }
    *state = (MoTechPointerState){0};
    return MOTECH_OK;
}

int motech_pointer_map(MoTechPointerSurface surface, MoTechPointerPoint window,
                       MoTechPointerPoint *out) {
    bool sized = positive(surface.target_w) && positive(surface.target_h);
    if (!out || !point_ok(window) || !sized) {
        return MOTECH_ERR_INVALID;
    }
    MoTechViewportRect fit = {0, 0, 0, 0};
    if (motech_viewport_fit(surface.window_w, surface.window_h, surface.target_w / surface.target_h,
                            &fit) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    float u = (window.x - fit.x) / fit.w;
    float v = (window.y - fit.y) / fit.h;
    if (!on_fit(u, fit.w, surface.window_w) || !on_fit(v, fit.h, surface.window_h)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    out->x = clamp_unit(u) * surface.target_w;
    out->y = clamp_unit(v) * surface.target_h;
    return MOTECH_OK;
}

int motech_pointer_hit(const MoTechPointerBox *boxes, size_t count, MoTechPointerPoint point,
                       size_t *out) {
    bool missing = !boxes && count > 0;
    bool unset = missing || !out;
    if (unset || !point_ok(point) || !ids_unique(boxes, count)) {
        return MOTECH_ERR_INVALID;
    }
    bool found = false;
    size_t best = 0;
    for (size_t i = 0; i < count; i++) {
        if (!kind_ok(boxes[i].kind)) {
            return MOTECH_ERR_INVALID;
        }
        if (boxes[i].focusable && contains(boxes[i].rect, point)) {
            found = true;
            best = i;
        }
    }
    if (!found) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = best;
    return MOTECH_OK;
}

/** One step in flight: the state, the boxes, the event and the gesture being built. */
typedef struct Step {
    MoTechPointerState *state;
    const MoTechPointerBox *boxes;
    size_t count;
    const MoTechPointerEvent *event;
    MoTechPointerGesture gesture;
} Step;

/** Finds the box under the event point. Returns null when none, with the status in rc. */
static const MoTechPointerBox *box_under(const Step *s, int *rc) {
    size_t at = 0;
    *rc = motech_pointer_hit(s->boxes, s->count, s->event->point, &at);
    if (*rc != MOTECH_OK) {
        return nullptr;
    }
    return &s->boxes[at];
}

/** A miss is a quiet no gesture, any other refusal passes through. */
static int quiet_miss(int rc) {
    return rc == MOTECH_ERR_NOT_FOUND ? MOTECH_OK : rc;
}

/** A press on a slider: on its track it sets the level and starts a drag. */
static int press_slider(Step *s, const MoTechPointerBox *box) {
    if (!track_ok(box)) {
        return MOTECH_ERR_INVALID;
    }
    if (contains(box->track, s->event->point)) {
        s->state->dragging = true;
        s->state->press_id = box->id;
        s->gesture = (MoTechPointerGesture){MOTECH_GESTURE_SET_LEVEL, box->id,
                                            level_at(box->track, s->event->point), 0};
    }
    return MOTECH_OK;
}

/** A press: slider level, stepper or tab turn, or the start of a button press. */
static int on_press(Step *s) {
    s->state->pressed = false;
    s->state->dragging = false;
    if (s->event->button != MOTECH_POINTER_PRIMARY) {
        return MOTECH_OK;
    }
    int rc = MOTECH_OK;
    const MoTechPointerBox *box = box_under(s, &rc);
    if (!box) {
        return quiet_miss(rc);
    }
    switch (box->kind) {
    case MOTECH_POINTER_SLIDER:
        return press_slider(s, box);
    case MOTECH_POINTER_STEPPER:
    case MOTECH_POINTER_TAB: {
        bool left = s->event->point.x < box->rect.x + box->rect.w * 0.5f;
        s->gesture = (MoTechPointerGesture){MOTECH_GESTURE_TURN, box->id, 0.0f, left ? -1 : 1};
        return MOTECH_OK;
    }
    case MOTECH_POINTER_BUTTON:
    default:
        s->state->pressed = true;
        s->state->press_id = box->id;
        return MOTECH_OK;
    }
}

/** A move while a slider is dragged: sets the level from the point. */
static int on_drag(Step *s) {
    const MoTechPointerBox *box = find_id(s->boxes, s->count, s->state->press_id);
    if (!box) {
        s->state->dragging = false;
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!track_ok(box)) {
        return MOTECH_ERR_INVALID;
    }
    s->gesture = (MoTechPointerGesture){MOTECH_GESTURE_SET_LEVEL, box->id,
                                        level_at(box->track, s->event->point), 0};
    return MOTECH_OK;
}

/** A move: drags a slider or hovers the box under the pointer. */
static int on_move(Step *s) {
    if (s->state->dragging) {
        return on_drag(s);
    }
    int rc = MOTECH_OK;
    const MoTechPointerBox *box = box_under(s, &rc);
    if (!box) {
        return quiet_miss(rc);
    }
    s->gesture = (MoTechPointerGesture){MOTECH_GESTURE_HOVER, box->id, 0.0f, 0};
    return MOTECH_OK;
}

/** A release: ends a drag and activates a button released on the box it was pressed on. */
static int on_release(Step *s) {
    if (s->event->button != MOTECH_POINTER_PRIMARY) {
        return MOTECH_OK;
    }
    bool was_pressed = s->state->pressed;
    uint32_t id = s->state->press_id;
    s->state->pressed = false;
    s->state->dragging = false;
    if (!was_pressed) {
        return MOTECH_OK;
    }
    int rc = MOTECH_OK;
    const MoTechPointerBox *box = box_under(s, &rc);
    if (!box) {
        return quiet_miss(rc);
    }
    if (box->id == id) {
        s->gesture = (MoTechPointerGesture){MOTECH_GESTURE_ACTIVATE, id, 0.0f, 0};
    }
    return MOTECH_OK;
}

/** A wheel: turns the box under the pointer by the sign of the wheel. */
static int on_wheel(Step *s) {
    int rc = MOTECH_OK;
    const MoTechPointerBox *box = box_under(s, &rc);
    if (!box) {
        return quiet_miss(rc);
    }
    s->gesture = (MoTechPointerGesture){MOTECH_GESTURE_WHEEL_TURN, box->id, 0.0f,
                                        s->event->wheel < 0 ? -1 : 1};
    return MOTECH_OK;
}

/** Routes the event to the handler of its kind. */
static int dispatch(Step *s) {
    switch (s->event->kind) {
    case MOTECH_POINTER_MOVE:
        return on_move(s);
    case MOTECH_POINTER_PRESS:
        return on_press(s);
    case MOTECH_POINTER_RELEASE:
        return on_release(s);
    case MOTECH_POINTER_WHEEL:
        return on_wheel(s);
    case MOTECH_POINTER_BACK:
        s->gesture = (MoTechPointerGesture){MOTECH_GESTURE_BACK, 0, 0.0f, 0};
        return MOTECH_OK;
    default:
        return MOTECH_ERR_INVALID;
    }
}

/** True when the event has a serial, known kind and button, a finite point and a wheel when due. */
static bool event_ok(const MoTechPointerEvent *e) {
    bool kind =
        (int)e->kind >= (int)MOTECH_POINTER_MOVE && (int)e->kind <= (int)MOTECH_POINTER_BACK;
    bool button = (int)e->button >= (int)MOTECH_POINTER_PRIMARY &&
                  (int)e->button <= (int)MOTECH_POINTER_MIDDLE;
    bool point = e->kind == MOTECH_POINTER_BACK || point_ok(e->point);
    bool wheel = e->kind != MOTECH_POINTER_WHEEL || e->wheel != 0;
    bool named = e->serial != 0 && kind && button;
    return named && point && wheel;
}

int motech_pointer_step(MoTechPointerState *state, const MoTechPointerBox *boxes, size_t count,
                        const MoTechPointerEvent *event, MoTechPointerGesture *out) {
    bool missing = !boxes && count > 0;
    bool unset = !state || missing || !event;
    if (unset || !out) {
        return MOTECH_ERR_INVALID;
    }
    if (!event_ok(event) || !ids_unique(boxes, count)) {
        return MOTECH_ERR_INVALID;
    }
    if (event->serial <= state->last_serial) {
        return MOTECH_ERR_EXISTS;
    }
    /* The handlers work on a copy, so a refused event leaves a pending press or drag as it was. */
    MoTechPointerState next = *state;
    Step s = {&next, boxes, count, event, {MOTECH_GESTURE_NONE, 0, 0.0f, 0}};
    int rc = dispatch(&s);
    if (rc == MOTECH_ERR_INVALID) {
        return rc;
    }
    next.last_serial = event->serial;
    *state = next;
    if (rc == MOTECH_OK) {
        *out = s.gesture;
    }
    return rc;
}
