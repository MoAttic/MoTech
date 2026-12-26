#include "motech/ui.h"

#include <float.h>
#include <math.h>

/* A 9 slice cuts each axis into three parts between four lines. */
constexpr int UI_SLICES_PER_AXIS = 3;
constexpr int UI_CUT_LINES = UI_SLICES_PER_AXIS + 1;
constexpr int UI_SLICE_COUNT = UI_SLICES_PER_AXIS * UI_SLICES_PER_AXIS;
constexpr float PERCENT_PER_WHOLE = 100.0f;
constexpr double SMOOTHSTEP_SLOPE_RATIO = 3.0;
/* many small steps may sum to a hair short of an end, which still counts as there */
constexpr double PAGE_ARRIVE_SLACK = 1e-9;
constexpr float HALF = 0.5f;

/** The eased part of a way, flat at both ends. */
static double smoothstep(double x) {
    return x * x * (SMOOTHSTEP_SLOPE_RATIO - 2.0 * x);
}

/** A side or an inset: 0 for one that is not above 0, and never past the largest float. */
static float extent(float v) {
    if (!(v > 0.0f)) {
        return 0.0f;
    }
    return v < FLT_MAX ? v : FLT_MAX;
}

/** An origin that is no finite number counts as 0. */
static float origin(float v) {
    return isfinite(v) ? v : 0.0f;
}

/** The point a length past a finite origin, never past the largest float. */
static float past(float from, float length) {
    return fminf(from + length, FLT_MAX);
}

/** Shrinks two opposite insets together until they fit the room. The sum is taken in double, so
 *  two large insets never add up to infinity. */
static void fit_insets(float *low, float *high, float room) {
    double sum = (double)*low + (double)*high;
    if (sum > (double)room) {
        double scale = (double)room / sum;
        *low = (float)((double)*low * scale);
        *high = (float)((double)*high * scale);
    }
}

void motech_ui_nine_slice(MoTechRect dst, MoTechInsets in, MoTechRect out[UI_SLICE_COUNT]) {
    float w = extent(dst.w);
    float h = extent(dst.h);
    float l = extent(in.left), r = extent(in.right);
    float t = extent(in.top), b = extent(in.bottom);
    fit_insets(&l, &r, w);
    fit_insets(&t, &b, h);
    float x = origin(dst.x);
    float y = origin(dst.y);
    float left_cut = past(x, l), far_x = past(x, w);
    float top_cut = past(y, t), far_y = past(y, h);
    /* rounding must not put the far cut before the near one */
    float xs[UI_CUT_LINES] = {x, left_cut, fmaxf(left_cut, far_x - r), far_x};
    float ys[UI_CUT_LINES] = {y, top_cut, fmaxf(top_cut, far_y - b), far_y};
    for (int row = 0; row < UI_SLICES_PER_AXIS; row++) {
        for (int col = 0; col < UI_SLICES_PER_AXIS; col++) {
            MoTechRect *o = &out[row * UI_SLICES_PER_AXIS + col];
            o->x = xs[col];
            o->y = ys[row];
            o->w = xs[col + 1] - xs[col];
            o->h = ys[row + 1] - ys[row];
        }
    }
}

MoTechRect motech_ui_safe_rect(float width, float height, float percent) {
    float w = extent(width);
    float h = extent(height);
    float limited = extent(percent);
    float p = (limited < MOTECH_UI_MAX_SAFE_PERCENT ? limited : MOTECH_UI_MAX_SAFE_PERCENT) /
              PERCENT_PER_WHOLE;
    MoTechRect r = {w * p, h * p, w * (1.0f - 2.0f * p), h * (1.0f - 2.0f * p)};
    return r;
}

void motech_ui_layout_compute(MoTechUiLayout *layout, float width, float height, float safe_percent,
                              float max_aspect) {
    MoTechRect screen = {0.0f, 0.0f, extent(width), extent(height)};
    layout->screen = screen;
    layout->safe = motech_ui_safe_rect(width, height, safe_percent);
    layout->center = layout->safe;
    if (max_aspect > 0.0f && layout->safe.h > 0.0f) {
        float limit = layout->safe.h * max_aspect;
        if (layout->safe.w > limit) {
            layout->center.x = layout->safe.x + (layout->safe.w - limit) * 0.5f;
            layout->center.w = limit;
        }
    }
}

MoTechRect motech_ui_anchor_rect(const MoTechUiLayout *layout, MoTechAnchor anchor,
                                 MoTechUiBox box) {
    const float w = box.w, h = box.h, off_x = box.off_x, off_y = box.off_y;
    const MoTechRect *s = &layout->safe;
    MoTechRect r = {0.0f, 0.0f, w, h};
    switch (anchor) {
    case MOTECH_ANCHOR_TOP_LEFT:
        r.x = s->x + off_x;
        r.y = s->y + off_y;
        break;
    case MOTECH_ANCHOR_TOP_RIGHT:
        r.x = s->x + s->w - w - off_x;
        r.y = s->y + off_y;
        break;
    case MOTECH_ANCHOR_BOTTOM_LEFT:
        r.x = s->x + off_x;
        r.y = s->y + s->h - h - off_y;
        break;
    case MOTECH_ANCHOR_BOTTOM_RIGHT:
        r.x = s->x + s->w - w - off_x;
        r.y = s->y + s->h - h - off_y;
        break;
    case MOTECH_ANCHOR_CENTER:
        r.x = layout->center.x + (layout->center.w - w) * 0.5f + off_x;
        r.y = layout->center.y + (layout->center.h - h) * 0.5f + off_y;
        break;
    }
    return r;
}

/** Narrows the next value. A part under half a float step would round away on every call and stall
 *  short of the target for ever, so it takes one float step instead. */
static float moved(float current, float target, double next) {
    float result = (float)next;
    return result == current && next != (double)current ? nextafterf(current, target) : result;
}

float motech_ui_approach(float current, float target, float rate, double dt) {
    bool stalled = !(dt > 0.0) || !(rate > 0.0f);
    if (stalled || current == target || isnan(target)) {
        return current;
    }
    double step = (double)rate * dt;
    double dist = (double)target - (double)current;
    /* an endless step arrives even from a NaN, whose distance no step compares with */
    if (step > DBL_MAX || step >= fabs(dist)) {
        return target;
    }
    return moved(current, target, (double)current + (dist > 0.0 ? step : -step));
}

float motech_ui_smooth(float current, float target, float rate, double dt) {
    bool stalled = !(dt > 0.0) || !(rate > 0.0f);
    if (stalled || current == target || isnan(target)) {
        return current;
    }
    double k = -expm1(-(double)rate * dt);
    if (k >= 1.0) {
        return target;
    }
    /* a part of an infinite way is no number */
    if (!(k > 0.0) || isinf(current)) {
        return current;
    }
    return moved(current, target, (double)current + ((double)target - (double)current) * k);
}

void motech_ui_transition_start(MoTechUiTransition *t, float from, float to, float duration) {
    t->from = from;
    t->to = to;
    t->duration = duration;
    t->elapsed = 0.0;
}

void motech_ui_transition_advance(MoTechUiTransition *t, double dt) {
    if (!(dt > 0.0) || motech_ui_transition_done(t)) {
        return;
    }
    double e = t->elapsed + dt;
    t->elapsed = e >= (double)t->duration ? (double)t->duration : e;
}

bool motech_ui_transition_done(const MoTechUiTransition *t) {
    return !(t->duration > 0.0f) || t->elapsed >= (double)t->duration;
}

float motech_ui_transition_value(const MoTechUiTransition *t) {
    if (motech_ui_transition_done(t)) {
        return t->to;
    }
    /* an infinite start leaves no way to take a part of, so it holds until the end */
    if (isinf(t->from)) {
        return t->from;
    }
    double eased = smoothstep(t->elapsed / (double)t->duration);
    /* no part yet, as at the start or with an endless duration, never takes 0 of an endless way */
    if (!(eased > 0.0)) {
        return t->from;
    }
    /* in double, since the way between two floats may not fit a float */
    return (float)((double)t->from + ((double)t->to - (double)t->from) * eased);
}

/** A shown amount kept in 0 to 1, with a NaN as 0. */
static float unit(float v) {
    if (!(v > 0.0f)) {
        return 0.0f;
    }
    return v < 1.0f ? v : 1.0f;
}

/** A page duration is a finite number of seconds that is not negative. */
static bool duration_valid(double seconds) {
    return seconds >= 0.0 && seconds <= DBL_MAX;
}

/** Ends a moving phase that has reached its end or takes no time. */
static void settle(MoTechUiPage *page) {
    bool arrived = page->progress >= 1.0 - PAGE_ARRIVE_SLACK || !(page->enter_seconds > 0.0);
    bool departed = page->progress <= PAGE_ARRIVE_SLACK || !(page->exit_seconds > 0.0);
    if (page->phase == MOTECH_UI_ENTER && arrived) {
        page->phase = MOTECH_UI_OPEN;
        page->progress = 1.0;
    } else if (page->phase == MOTECH_UI_EXIT && departed) {
        page->phase = MOTECH_UI_CLOSED;
        page->progress = 0.0;
    }
}

int motech_ui_page_init(MoTechUiPage *page, double enter_seconds, double exit_seconds) {
    if (!duration_valid(enter_seconds) || !duration_valid(exit_seconds)) {
        return MOTECH_ERR_INVALID;
    }
    *page = (MoTechUiPage){MOTECH_UI_CLOSED, enter_seconds, exit_seconds, 0.0};
    return MOTECH_OK;
}

void motech_ui_page_open(MoTechUiPage *page) {
    if (page->phase != MOTECH_UI_OPEN) {
        page->phase = MOTECH_UI_ENTER;
        settle(page);
    }
}

void motech_ui_page_close(MoTechUiPage *page) {
    if (page->phase != MOTECH_UI_CLOSED) {
        page->phase = MOTECH_UI_EXIT;
        settle(page);
    }
}

int motech_ui_page_advance(MoTechUiPage *page, double dt) {
    if (!(dt >= 0.0)) {
        return MOTECH_ERR_INVALID;
    }
    if (page->phase == MOTECH_UI_ENTER) {
        page->progress = fmin(page->progress + dt / page->enter_seconds, 1.0);
    } else if (page->phase == MOTECH_UI_EXIT) {
        page->progress = fmax(page->progress - dt / page->exit_seconds, 0.0);
    }
    settle(page);
    return MOTECH_OK;
}

float motech_ui_page_value(const MoTechUiPage *page) {
    return (float)smoothstep(page->progress);
}

/** Finds the entry of an id, or returns the count. */
static size_t stack_find(const MoTechUiStack *stack, uint32_t id) {
    size_t at = 0;
    while (at < stack->count && stack->entries[at].id != id) {
        at++;
    }
    return at;
}

/** Drops the shut entries and keeps the order of the rest. */
static void stack_compact(MoTechUiStack *stack) {
    size_t kept = 0;
    for (size_t i = 0; i < stack->count; i++) {
        if (stack->entries[i].page.phase != MOTECH_UI_CLOSED) {
            stack->entries[kept++] = stack->entries[i];
        }
    }
    stack->count = kept;
}

int motech_ui_stack_push(MoTechUiStack *stack, uint32_t id, double enter_seconds,
                         double exit_seconds) {
    MoTechUiStackEntry top = {.id = id};
    int status = motech_ui_page_init(&top.page, enter_seconds, exit_seconds);
    if (status != MOTECH_OK) {
        return status;
    }
    size_t at = stack_find(stack, id);
    if (at < stack->count) {
        if (stack->entries[at].page.phase != MOTECH_UI_EXIT) {
            return MOTECH_ERR_EXISTS;
        }
        /* the page turns back from where it is and moves to the top */
        top.page.progress = stack->entries[at].page.progress;
        stack->entries[at].page.phase = MOTECH_UI_CLOSED;
        stack_compact(stack);
    } else if (stack->count == MOTECH_UI_STACK_MAX) {
        return MOTECH_ERR_FULL;
    }
    motech_ui_page_open(&top.page);
    stack->entries[stack->count++] = top;
    return MOTECH_OK;
}

int motech_ui_stack_pop(MoTechUiStack *stack) {
    for (size_t i = stack->count; i-- > 0;) {
        if (stack->entries[i].page.phase != MOTECH_UI_EXIT) {
            motech_ui_page_close(&stack->entries[i].page);
            stack_compact(stack);
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

void motech_ui_stack_close(MoTechUiStack *stack) {
    for (size_t i = 0; i < stack->count; i++) {
        motech_ui_page_close(&stack->entries[i].page);
    }
    stack_compact(stack);
}

int motech_ui_stack_advance(MoTechUiStack *stack, double dt) {
    if (!(dt >= 0.0)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < stack->count; i++) {
        int status = motech_ui_page_advance(&stack->entries[i].page, dt);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    stack_compact(stack);
    return MOTECH_OK;
}

float motech_ui_stack_cover(const MoTechUiStack *stack, size_t index) {
    float cover = 0.0f;
    if (index < stack->count) {
        for (size_t i = index + 1; i < stack->count; i++) {
            cover = fmaxf(cover, motech_ui_page_value(&stack->entries[i].page));
        }
    }
    return cover;
}

MoTechRect motech_ui_slide_rect(MoTechRect rest, MoTechRect screen, MoTechUiEdge edge,
                                float shown) {
    float away = 1.0f - unit(shown);
    MoTechRect r = rest;
    switch (edge) {
    case MOTECH_UI_EDGE_LEFT:
        r.x -= (rest.x + rest.w - screen.x) * away;
        break;
    case MOTECH_UI_EDGE_RIGHT:
        r.x += (screen.x + screen.w - rest.x) * away;
        break;
    case MOTECH_UI_EDGE_TOP:
        r.y -= (rest.y + rest.h - screen.y) * away;
        break;
    case MOTECH_UI_EDGE_BOTTOM:
        r.y += (screen.y + screen.h - rest.y) * away;
        break;
    }
    return r;
}

void motech_ui_door_rects(MoTechRect area, MoTechUiDoors doors, float open, MoTechRect out[2]) {
    bool upright = doors == MOTECH_UI_DOORS_UPRIGHT;
    MoTechRect half = area;
    half.w = upright ? area.w : area.w * HALF;
    half.h = upright ? area.h * HALF : area.h;
    float step_x = upright ? 0.0f : half.w;
    float step_y = upright ? half.h : 0.0f;
    float part = unit(open);
    out[0] = (MoTechRect){half.x - step_x * part, half.y - step_y * part, half.w, half.h};
    out[1] = (MoTechRect){half.x + step_x * (1.0f + part), half.y + step_y * (1.0f + part), half.w,
                          half.h};
}

MoTechRect motech_ui_expand_rect(MoTechRect rest, float across, float down) {
    float w = rest.w * unit(across);
    float h = rest.h * unit(down);
    return (MoTechRect){rest.x + (rest.w - w) * HALF, rest.y + (rest.h - h) * HALF, w, h};
}

float motech_ui_stage(float value, float from, float to) {
    float v = unit(value);
    if (!(to > from)) {
        return v >= to ? 1.0f : 0.0f;
    }
    return unit((v - from) / (to - from));
}
