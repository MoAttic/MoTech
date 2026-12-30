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
constexpr uint32_t NO_ZONE = MOTECH_TOUCH_MAX_ZONES;

static_assert(MOTECH_TOUCH_MOVE_Y == MOTECH_TOUCH_MOVE_X + 1, "a stick writes y on the next code");

/** A position in surface units. */
typedef struct Spot {
    float x, y;
} Spot;

/** The raw motion that one drag gathered in one step. */
typedef struct Drag {
    float dx, dy;
} Drag;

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

/** Appends a zone to a layout with room for it. */
static void add_zone(MoTechTouchLayout *l, MoTechTouchZoneKind kind, uint32_t code,
                     MoTechViewportRect rect) {
    l->zones[l->zone_count++] = (MoTechTouchZone){.kind = kind, .code = code, .rect = rect};
}

/** Lays a two by two button grid against the bottom right corner of the region. */
static void add_buttons(MoTechTouchLayout *l, MoTechViewportRect region) {
    float cell = fminf(region.w, region.h) * HALF;
    float left = region.x + region.w - 2.0f * cell;
    float top = region.y + region.h - 2.0f * cell;
    for (uint32_t b = 0; b < MOTECH_TOUCH_BUTTONS; b++) {
        const uint32_t column = b % 2;
        const uint32_t row = b / 2;
        float x = left + (float)column * cell + BUTTON_INSET * cell;
        float y = top + (float)row * cell + BUTTON_INSET * cell;
        add_zone(l, MOTECH_TOUCH_ZONE_BUTTON, MOTECH_TOUCH_BUTTON_0 + b,
                 rect_of(x, y, BUTTON_FILL * cell, BUTTON_FILL * cell));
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
    MoTechTouchLayout l = {.width = width, .height = height};
    float lower = (1.0f - LOWER_START) * height;
    switch (orientation) {
    case MOTECH_VIEWPORT_PORTRAIT:
        add_zone(&l, MOTECH_TOUCH_ZONE_STICK, MOTECH_TOUCH_MOVE_X,
                 rect_of(0.0f, LOWER_START * height, HALF * width, lower));
        add_zone(&l, MOTECH_TOUCH_ZONE_DRAG, MOTECH_TOUCH_LOOK,
                 rect_of(0.0f, 0.0f, width, LOWER_START * height));
        add_buttons(&l, rect_of(HALF * width, LOWER_START * height, HALF * width, lower));
        break;
    case MOTECH_VIEWPORT_LANDSCAPE:
    case MOTECH_VIEWPORT_SQUARE:
        add_zone(&l, MOTECH_TOUCH_ZONE_STICK, MOTECH_TOUCH_MOVE_X,
                 rect_of(0.0f, 0.0f, HALF * width, height));
        add_zone(&l, MOTECH_TOUCH_ZONE_DRAG, MOTECH_TOUCH_LOOK,
                 rect_of(HALF * width, 0.0f, HALF * width, height));
        add_buttons(&l, rect_of(LANDSCAPE_BUTTONS_X * width, LANDSCAPE_BUTTONS_Y * height,
                                (1.0f - LANDSCAPE_BUTTONS_X) * width,
                                (1.0f - LANDSCAPE_BUTTONS_Y) * height));
        break;
    default:
        return MOTECH_ERR_INVALID;
    }
    *out = l;
    return MOTECH_OK;
}

/** The last event code of a zone. A stick has two. */
static uint32_t last_code(const MoTechTouchZone *zone) {
    return zone->kind == MOTECH_TOUCH_ZONE_STICK ? zone->code + 1 : zone->code;
}

/** True for a finite rectangle whose size is not negative. */
static bool rect_ok(MoTechViewportRect r) {
    bool placed = isfinite(r.x) && isfinite(r.y);
    bool sized = isfinite(r.w) && isfinite(r.h);
    bool not_negative = r.w >= 0.0f && r.h >= 0.0f;
    return placed && sized && not_negative;
}

/** True for a zone of a known kind with its codes and its place in order. */
static bool zone_ok(const MoTechTouchZone *zone) {
    bool known = zone->kind >= MOTECH_TOUCH_ZONE_STICK && zone->kind <= MOTECH_TOUCH_ZONE_BUTTON;
    bool coded = zone->code != 0 && last_code(zone) != 0;
    return known && coded && rect_ok(zone->rect);
}

/** True when every zone is in order and no two share a code. */
static bool zones_ok(const MoTechTouchLayout *l) {
    if (l->zone_count > MOTECH_TOUCH_MAX_ZONES) {
        return false;
    }
    for (uint32_t i = 0; i < l->zone_count; i++) {
        const MoTechTouchZone *zone = &l->zones[i];
        if (!zone_ok(zone)) {
            return false;
        }
        for (uint32_t j = 0; j < i; j++) {
            const MoTechTouchZone *other = &l->zones[j];
            if (zone->code <= last_code(other) && other->code <= last_code(zone)) {
                return false;
            }
        }
    }
    return true;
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

/** The first finger that a zone of this kind and code owns, or null. */
static const MoTechTouchFinger *owned_by(const MoTechTouchState *s, uint32_t kind, uint32_t code) {
    for (size_t i = 0; i < s->count; i++) {
        if (s->fingers[i].kind == kind && s->fingers[i].code == code) {
            return &s->fingers[i];
        }
    }
    return nullptr;
}

/** The place in the list of the zone that owns a finger, or NO_ZONE. */
static uint32_t zone_of(const MoTechTouchLayout *l, const MoTechTouchFinger *f) {
    for (uint32_t i = 0; i < l->zone_count; i++) {
        if (l->zones[i].kind == f->kind && l->zones[i].code == f->code) {
            return i;
        }
    }
    return NO_ZONE;
}

/** The first zone of a kind under a position that no finger holds, or NO_ZONE. */
static uint32_t free_zone_at(const MoTechTouchState *s, const MoTechTouchLayout *l,
                             MoTechTouchZoneKind kind, Spot p) {
    for (uint32_t i = 0; i < l->zone_count; i++) {
        const MoTechTouchZone *zone = &l->zones[i];
        bool here = zone->kind == kind && inside(zone->rect, p);
        if (here && !owned_by(s, kind, zone->code)) {
            return i;
        }
    }
    return NO_ZONE;
}

/** The first drag under a position, else the first drag of the list, else NO_ZONE. */
static uint32_t drag_at(const MoTechTouchLayout *l, Spot p) {
    uint32_t first = NO_ZONE;
    for (uint32_t i = 0; i < l->zone_count; i++) {
        if (l->zones[i].kind != MOTECH_TOUCH_ZONE_DRAG) {
            continue;
        }
        if (inside(l->zones[i].rect, p)) {
            return i;
        }
        if (first == NO_ZONE) {
            first = i;
        }
    }
    return first;
}

/** Gives a finger to a zone of the list, or to none for NO_ZONE. */
static void give(MoTechTouchFinger *f, const MoTechTouchLayout *l, uint32_t zone) {
    f->kind = 0;
    f->code = 0;
    if (zone != NO_ZONE) {
        f->kind = l->zones[zone].kind;
        f->code = l->zones[zone].code;
    }
}

/** Takes each finger from a zone that is no longer in the list. */
static void leave_lost_zones(MoTechTouchState *s, const MoTechTouchLayout *l) {
    for (size_t i = 0; i < s->count; i++) {
        give(&s->fingers[i], l, zone_of(l, &s->fingers[i]));
    }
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

/** Tracks a new finger and gives it a button, a stick or a drag. */
static void claim(MoTechTouchState *s, const MoTechTouchLayout *l, const MoTechTouchPoint *point) {
    Spot p = spot_of(l, point->x, point->y);
    uint32_t zone = free_zone_at(s, l, MOTECH_TOUCH_ZONE_BUTTON, p);
    if (zone == NO_ZONE) {
        zone = free_zone_at(s, l, MOTECH_TOUCH_ZONE_STICK, p);
    }
    if (zone == NO_ZONE) {
        zone = drag_at(l, p);
    }
    MoTechTouchFinger f = {.id = point->id, .x = p.x, .y = p.y, .fx = point->x, .fy = point->y};
    give(&f, l, zone);
    s->fingers[s->count++] = f;
}

/** Adds a finite delta to a finite sum, holding the result inside the float range. */
static float add_held(float sum, float delta) {
    return fmaxf(-FLT_MAX, fminf(FLT_MAX, sum + delta));
}

/** Moves a tracked finger. One that holds no stick or button drags, or enters a free button. */
static void follow(MoTechTouchState *s, const MoTechTouchLayout *l, MoTechTouchFinger *f,
                   const MoTechTouchPoint *point, Drag *drags) {
    Spot p = spot_of(l, point->x, point->y);
    if (f->kind != MOTECH_TOUCH_ZONE_STICK && f->kind != MOTECH_TOUCH_ZONE_BUTTON) {
        uint32_t button = free_zone_at(s, l, MOTECH_TOUCH_ZONE_BUTTON, p);
        uint32_t zone = zone_of(l, f);
        Spot was = spot_of(l, f->fx, f->fy);
        /* Entering means the finger was outside the button on the step before. */
        if (button != NO_ZONE && !inside(l->zones[button].rect, was)) {
            give(f, l, button);
        } else if (zone != NO_ZONE) {
            drags[zone].dx = add_held(drags[zone].dx, (point->x - f->fx) * l->width);
            drags[zone].dy = add_held(drags[zone].dy, (point->y - f->fy) * l->height);
        }
    }
    f->x = p.x;
    f->y = p.y;
    f->fx = point->x;
    f->fy = point->y;
}

/** Applies the frame to the tracked fingers and gathers the motion of each drag. */
static void track(MoTechTouchState *s, const MoTechTouchLayout *l, const MoTechTouchFrame *frame,
                  Drag *drags) {
    drop_lifted(s, frame);
    leave_lost_zones(s, l);
    for (size_t i = 0; i < frame->count; i++) {
        const MoTechTouchPoint *p = &frame->points[i];
        if (!p->down) {
            continue;
        }
        MoTechTouchFinger *f = find_finger(s, p->id);
        if (f) {
            follow(s, l, f, p, drags);
        } else {
            claim(s, l, p);
        }
    }
}

/** Limits a value to -1 to 1. No number, as from a stick zone of no size, reads as centered. */
static float unit_clamp(float v) {
    if (isnan(v)) {
        return 0.0f;
    }
    return fmaxf(-1.0f, fminf(1.0f, v));
}

/** Appends an event with a value on the touch device. */
static void put_value(MoTechTouchEvents *out, uint32_t type, uint32_t code, float value) {
    out->items[out->count++] = (MoTechInputEvent){
        .type = type, .device = MOTECH_DEVICE_TOUCH, .code = code, .value = value};
}

/** Appends both axes of a stick. */
static void put_stick(MoTechTouchEvents *out, uint32_t code, Spot value) {
    put_value(out, MOTECH_INPUT_AXIS, code, value.x);
    put_value(out, MOTECH_INPUT_AXIS, code + 1, value.y);
}

/** Where a finger pushes a stick, from -1 to 1 on each axis. */
static Spot stick_value(const MoTechTouchLayout *l, MoTechViewportRect r,
                        const MoTechTouchFinger *f) {
    float radius = fminf(r.w, r.h) * HALF;
    Spot at = spot_of(l, f->fx, f->fy);
    return (Spot){.x = unit_clamp((at.x - (r.x + r.w * HALF)) / radius),
                  .y = unit_clamp(-(at.y - (r.y + r.h * HALF)) / radius)};
}

/** Appends the motion of a drag that moved. */
static void put_drag(MoTechTouchEvents *out, uint32_t code, Drag drag) {
    if (drag.dx != 0.0f || drag.dy != 0.0f) {
        out->items[out->count++] = (MoTechInputEvent){.type = MOTECH_INPUT_MOTION,
                                                      .device = MOTECH_DEVICE_TOUCH,
                                                      .code = code,
                                                      .dx = drag.dx,
                                                      .dy = drag.dy};
    }
}

/** Appends the release of every stick and button that was held and is no longer in the list. */
static void emit_lost(const MoTechTouchState *before, const MoTechTouchLayout *l,
                      MoTechTouchEvents *out) {
    for (size_t i = 0; i < before->count; i++) {
        const MoTechTouchFinger *f = &before->fingers[i];
        if (zone_of(l, f) != NO_ZONE) {
            continue;
        }
        if (f->kind == MOTECH_TOUCH_ZONE_STICK) {
            put_stick(out, f->code, (Spot){0.0f, 0.0f});
        } else if (f->kind == MOTECH_TOUCH_ZONE_BUTTON) {
            put_value(out, MOTECH_INPUT_BUTTON, f->code, 0.0f);
        }
    }
}

/** Appends the events of each zone in the order of the list. */
static void emit_zones(const MoTechTouchState *before, const MoTechTouchState *after,
                       const MoTechTouchLayout *l, const Drag *drags, MoTechTouchEvents *out) {
    for (uint32_t i = 0; i < l->zone_count; i++) {
        const MoTechTouchZone *zone = &l->zones[i];
        const MoTechTouchFinger *was = owned_by(before, zone->kind, zone->code);
        const MoTechTouchFinger *now = owned_by(after, zone->kind, zone->code);
        if (zone->kind == MOTECH_TOUCH_ZONE_DRAG) {
            put_drag(out, zone->code, drags[i]);
        } else if (zone->kind == MOTECH_TOUCH_ZONE_STICK && now) {
            put_stick(out, zone->code, stick_value(l, zone->rect, now));
        } else if (zone->kind == MOTECH_TOUCH_ZONE_STICK && was) {
            put_stick(out, zone->code, (Spot){0.0f, 0.0f});
        } else if ((was == nullptr) != (now == nullptr)) {
            put_value(out, MOTECH_INPUT_BUTTON, zone->code, now ? 1.0f : 0.0f);
        }
    }
}

/** Checks what a step reads: a ready state, a layout in order and the points of a frame. */
static int step_check(const MoTechTouchState *state, const MoTechTouchLayout *layout,
                      const MoTechTouchFrame *frame) {
    bool missing = frame->count > 0 && !frame->points;
    bool sized = positive(layout->width) && positive(layout->height);
    if (missing || state->ready != READY) {
        return MOTECH_ERR_INVALID;
    }
    if (!sized || !zones_ok(layout)) {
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
    Drag drags[MOTECH_TOUCH_MAX_ZONES] = {0};
    track(&next, layout, frame, drags);
    MoTechTouchEvents events = {0};
    emit_lost(state, layout, &events);
    emit_zones(state, &next, layout, drags, &events);
    *out = events;
    *state = next;
    return MOTECH_OK;
}
