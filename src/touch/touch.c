#include "motech/touch.h"

#include <float.h>
#include <math.h>
#include <string.h>

constexpr uint32_t READY = 1;
/* The share of the surface each zone takes. */
constexpr float HALF = 0.5f;
constexpr float LOWER_START = 0.6f;
constexpr float LANDSCAPE_BUTTONS_X = 0.6f;
constexpr float LANDSCAPE_BUTTONS_Y = 0.5f;
/* A button is this share of its grid cell, centered, so buttons never touch. */
constexpr float BUTTON_FILL = 0.9f;
constexpr float BUTTON_INSET = 0.05f;
constexpr uint32_t NO_BUTTON = MOTECH_TOUCH_BUTTONS;

/** A position in surface units. */
typedef struct Spot {
    float x, y;
} Spot;

/** The raw look delta gathered in one step. */
typedef struct Look {
    float dx, dy;
} Look;

/** True for a finite value above zero. */
static bool positive(float v) {
    return isfinite(v) && v > 0.0f;
}

/** Builds a rectangle. */
static MoTechViewportRect rect_of(float x, float y, float w, float h) {
    MoTechViewportRect r = {x, y, w, h};
    return r;
}

/** A position given as fractions of the surface, in surface units. */
static Spot spot_of(const MoTechTouchLayout *l, float x, float y) {
    Spot p = {x * l->width, y * l->height};
    return p;
}

/** True when the position lies inside the rectangle, left and top edges included. */
static bool inside(MoTechViewportRect r, Spot p) {
    bool across = p.x >= r.x && p.x < r.x + r.w;
    bool down = p.y >= r.y && p.y < r.y + r.h;
    return across && down;
}

/** Lays a two by two button grid against the bottom right corner of the region. */
static void lay_buttons(MoTechViewportRect region, MoTechViewportRect *buttons) {
    float cell = fminf(region.w, region.h) * HALF;
    float left = region.x + region.w - 2.0f * cell;
    float top = region.y + region.h - 2.0f * cell;
    for (size_t row = 0; row < 2; row++) {
        for (size_t col = 0; col < 2; col++) {
            float x = left + (float)col * cell + BUTTON_INSET * cell;
            float y = top + (float)row * cell + BUTTON_INSET * cell;
            buttons[row * 2 + col] = rect_of(x, y, BUTTON_FILL * cell, BUTTON_FILL * cell);
        }
    }
}

int motech_touch_state_init(MoTechTouchState *state) {
    if (!state) {
        return MOTECH_ERR_INVALID;
    }
    memset(state, 0, sizeof(*state));
    state->ready = READY;
    return MOTECH_OK;
}

int motech_touch_layout(float width, float height, MoTechViewportOrientation orientation,
                        MoTechTouchLayout *out) {
    if (!out || !positive(width) || !positive(height)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechTouchLayout l;
    memset(&l, 0, sizeof(l));
    l.width = width;
    l.height = height;
    switch (orientation) {
    case MOTECH_VIEWPORT_PORTRAIT:
        l.stick = rect_of(0.0f, LOWER_START * height, HALF * width, (1.0f - LOWER_START) * height);
        l.look = rect_of(0.0f, 0.0f, width, LOWER_START * height);
        lay_buttons(rect_of(HALF * width, LOWER_START * height, HALF * width,
                            (1.0f - LOWER_START) * height),
                    l.buttons);
        break;
    case MOTECH_VIEWPORT_LANDSCAPE:
    case MOTECH_VIEWPORT_SQUARE:
        l.stick = rect_of(0.0f, 0.0f, HALF * width, height);
        l.look = rect_of(HALF * width, 0.0f, HALF * width, height);
        lay_buttons(rect_of(LANDSCAPE_BUTTONS_X * width, LANDSCAPE_BUTTONS_Y * height,
                            (1.0f - LANDSCAPE_BUTTONS_X) * width,
                            (1.0f - LANDSCAPE_BUTTONS_Y) * height),
                    l.buttons);
        break;
    default:
        return MOTECH_ERR_INVALID;
    }
    *out = l;
    return MOTECH_OK;
}

/** True for a finger inside the 0 to 1 square. */
static bool point_ok(const MoTechTouchPoint *p) {
    bool across = isfinite(p->x) && p->x >= 0.0f && p->x <= 1.0f;
    bool down = isfinite(p->y) && p->y >= 0.0f && p->y <= 1.0f;
    return across && down;
}

/** True when every finger is on the surface and no id repeats. */
static bool points_ok(const MoTechTouchFrame *frame) {
    for (size_t i = 0; i < frame->count; i++) {
        if (!point_ok(&frame->points[i])) {
            return false;
        }
        for (size_t j = 0; j < i; j++) {
            if (frame->points[j].id == frame->points[i].id) {
                return false;
            }
        }
    }
    return true;
}

/** True when the frame holds a finger with this id that is down. */
static bool is_down(const MoTechTouchFrame *frame, uint32_t id) {
    for (size_t i = 0; i < frame->count; i++) {
        if (frame->points[i].id == id && frame->points[i].down) {
            return true;
        }
    }
    return false;
}

/** The tracked finger with this id, or null. */
static MoTechTouchFinger *find_finger(MoTechTouchState *s, uint32_t id) {
    for (size_t i = 0; i < s->count; i++) {
        if (s->fingers[i].id == id) {
            return &s->fingers[i];
        }
    }
    return nullptr;
}

/** The finger that owns the stick, or null. */
static const MoTechTouchFinger *stick_owner(const MoTechTouchState *s) {
    for (size_t i = 0; i < s->count; i++) {
        if (s->fingers[i].role == MOTECH_TOUCH_ROLE_STICK) {
            return &s->fingers[i];
        }
    }
    return nullptr;
}

/** True while a finger holds the button. */
static bool button_taken(const MoTechTouchState *s, uint32_t button) {
    for (size_t i = 0; i < s->count; i++) {
        if (s->fingers[i].role == MOTECH_TOUCH_ROLE_BUTTON && s->fingers[i].button == button) {
            return true;
        }
    }
    return false;
}

/** The free button under a position, or NO_BUTTON. */
static uint32_t free_button_at(const MoTechTouchState *s, const MoTechTouchLayout *l, Spot p) {
    for (uint32_t b = 0; b < MOTECH_TOUCH_BUTTONS; b++) {
        if (inside(l->buttons[b], p) && !button_taken(s, b)) {
            return b;
        }
    }
    return NO_BUTTON;
}

/** Forgets every finger that is not down in the frame. */
static void drop_lifted(MoTechTouchState *s, const MoTechTouchFrame *frame) {
    size_t kept = 0;
    for (size_t i = 0; i < s->count; i++) {
        if (is_down(frame, s->fingers[i].id)) {
            s->fingers[kept++] = s->fingers[i];
        }
    }
    s->count = kept;
}

/** Tracks a new finger and gives it a button, the stick or look. */
static void claim(MoTechTouchState *s, const MoTechTouchLayout *l, const MoTechTouchPoint *point) {
    Spot p = spot_of(l, point->x, point->y);
    MoTechTouchFinger f = {point->id, MOTECH_TOUCH_ROLE_LOOK, 0, p.x, p.y, point->x, point->y};
    uint32_t b = free_button_at(s, l, p);
    if (b != NO_BUTTON) {
        f.role = MOTECH_TOUCH_ROLE_BUTTON;
        f.button = b;
    } else if (!stick_owner(s) && inside(l->stick, p)) {
        f.role = MOTECH_TOUCH_ROLE_STICK;
    }
    s->fingers[s->count++] = f;
}

/** Adds a finite delta to a finite sum, holding the result inside the float range. */
static float add_held(float sum, float delta) {
    return fmaxf(-FLT_MAX, fminf(FLT_MAX, sum + delta));
}

/** Moves a tracked finger. A look finger adds its delta to the look, or enters a free button. */
static void follow(MoTechTouchState *s, const MoTechTouchLayout *l, MoTechTouchFinger *f,
                   const MoTechTouchPoint *point, Look *look) {
    Spot p = spot_of(l, point->x, point->y);
    if (f->role == MOTECH_TOUCH_ROLE_LOOK) {
        uint32_t b = free_button_at(s, l, p);
        Spot was = spot_of(l, f->fx, f->fy);
        /* Entering means the finger was outside the button on the step before. */
        if (b != NO_BUTTON && !inside(l->buttons[b], was)) {
            f->role = MOTECH_TOUCH_ROLE_BUTTON;
            f->button = b;
        } else {
            look->dx = add_held(look->dx, (point->x - f->fx) * l->width);
            look->dy = add_held(look->dy, (point->y - f->fy) * l->height);
        }
    }
    f->x = p.x;
    f->y = p.y;
    f->fx = point->x;
    f->fy = point->y;
}

/** Applies the frame to the tracked fingers and gathers the look delta. */
static Look track(MoTechTouchState *s, const MoTechTouchLayout *l, const MoTechTouchFrame *frame) {
    Look look = {0.0f, 0.0f};
    drop_lifted(s, frame);
    for (size_t i = 0; i < frame->count; i++) {
        const MoTechTouchPoint *p = &frame->points[i];
        if (!p->down) {
            continue;
        }
        MoTechTouchFinger *f = find_finger(s, p->id);
        if (f) {
            follow(s, l, f, p, &look);
        } else {
            claim(s, l, p);
        }
    }
    return look;
}

/** Limits a value to -1 to 1. No number, as from a stick zone of no size, reads as centered. */
static float unit_clamp(float v) {
    if (isnan(v)) {
        return 0.0f;
    }
    return fmaxf(-1.0f, fminf(1.0f, v));
}

/** Builds an event on the touch device. */
static MoTechInputEvent make_event(uint32_t type, uint32_t code, float value, Look delta) {
    MoTechInputEvent e = {type, MOTECH_DEVICE_TOUCH, code, value, delta.dx, delta.dy};
    return e;
}

/** Appends the stick axes while the stick is held, and zeros on the step it lifts. */
static void emit_stick(const MoTechTouchState *before, const MoTechTouchState *after,
                       const MoTechTouchLayout *l, MoTechTouchEvents *out) {
    const MoTechTouchFinger *owner = stick_owner(after);
    if (!owner && !stick_owner(before)) {
        return;
    }
    float mx = 0.0f;
    float my = 0.0f;
    if (owner) {
        float radius = fminf(l->stick.w, l->stick.h) * HALF;
        Spot at = spot_of(l, owner->fx, owner->fy);
        mx = unit_clamp((at.x - (l->stick.x + l->stick.w * HALF)) / radius);
        my = unit_clamp(-(at.y - (l->stick.y + l->stick.h * HALF)) / radius);
    }
    Look none = {0.0f, 0.0f};
    out->items[out->count++] = make_event(MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_X, mx, none);
    out->items[out->count++] = make_event(MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_Y, my, none);
}

/** Appends one button event for each button whose held state changed. */
static void emit_buttons(const MoTechTouchState *before, const MoTechTouchState *after,
                         MoTechTouchEvents *out) {
    Look none = {0.0f, 0.0f};
    for (uint32_t b = 0; b < MOTECH_TOUCH_BUTTONS; b++) {
        bool was = button_taken(before, b);
        bool now = button_taken(after, b);
        if (was != now) {
            out->items[out->count++] =
                make_event(MOTECH_INPUT_BUTTON, MOTECH_TOUCH_BUTTON_0 + b, now ? 1.0f : 0.0f, none);
        }
    }
}

/** Checks what a step reads: a ready state, a layout with an area and the points of a frame. */
static int step_check(const MoTechTouchState *state, const MoTechTouchLayout *layout,
                      const MoTechTouchFrame *frame) {
    bool missing = frame->count > 0 && !frame->points;
    bool sized = positive(layout->width) && positive(layout->height);
    if (missing || state->ready != READY || !sized) {
        return MOTECH_ERR_INVALID;
    }
    if (frame->count > MOTECH_TOUCH_MAX_FINGERS) {
        return MOTECH_ERR_FULL;
    }
    return points_ok(frame) ? MOTECH_OK : MOTECH_ERR_INVALID;
}

int motech_touch_step(MoTechTouchState *state, const MoTechTouchLayout *layout,
                      const MoTechTouchFrame *frame, MoTechTouchEvents *out) {
    bool unset = !state || !layout || !frame;
    if (unset || !out) {
        return MOTECH_ERR_INVALID;
    }
    int rc = step_check(state, layout, frame);
    if (rc != MOTECH_OK) {
        return rc;
    }

    MoTechTouchState next = *state;
    Look look = track(&next, layout, frame);
    MoTechTouchEvents events;
    memset(&events, 0, sizeof(events));
    emit_stick(state, &next, layout, &events);
    if (look.dx != 0.0f || look.dy != 0.0f) {
        events.items[events.count++] =
            make_event(MOTECH_INPUT_MOTION, MOTECH_TOUCH_LOOK, 0.0f, look);
    }
    emit_buttons(state, &next, &events);
    *out = events;
    *state = next;
    return MOTECH_OK;
}
