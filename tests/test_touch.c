#include <float.h>

#include "check.h"
#include "matrix.h"
#include "motech/touch.h"
#include "weird.h"

constexpr size_t ORIENTATIONS = 2;
constexpr double EPS = 1e-4;
constexpr float MIN_STEP_SIZE = 200.0f;
/* The places of the zones in the ready made list. */
constexpr size_t STICK = 0;
constexpr size_t LOOK = 1;
constexpr size_t BUTTONS = 2;

static MoTechViewportOrientation orientation_at(size_t i) {
    return i == 0 ? MOTECH_VIEWPORT_LANDSCAPE : MOTECH_VIEWPORT_PORTRAIT;
}

static bool rect_inside_surface(MoTechViewportRect r, float w, float h) {
    return r.x >= 0.0f && r.y >= 0.0f && r.w > 0.0f && r.h > 0.0f &&
           r.x + r.w <= w * (1.0f + 1e-6f) && r.y + r.h <= h * (1.0f + 1e-6f);
}

static bool rects_apart(MoTechViewportRect a, MoTechViewportRect b) {
    return a.x + a.w <= b.x * (1.0f + 1e-6f) || b.x + b.w <= a.x * (1.0f + 1e-6f) ||
           a.y + a.h <= b.y * (1.0f + 1e-6f) || b.y + b.h <= a.y * (1.0f + 1e-6f);
}

static void check_layout(float w, float h, MoTechViewportOrientation o) {
    MoTechTouchLayout l;
    CHECK_EQ(motech_touch_layout(w, h, o, &l), MOTECH_OK);
    CHECK_EQ(l.width, w);
    CHECK_EQ(l.height, h);
    CHECK_EQ(l.zone_count, BUTTONS + MOTECH_TOUCH_BUTTONS);
    CHECK(rect_inside_surface(l.zones[STICK].rect, w, h));
    CHECK(rect_inside_surface(l.zones[LOOK].rect, w, h));
    CHECK(rects_apart(l.zones[STICK].rect, l.zones[LOOK].rect));
    for (size_t i = 0; i < MOTECH_TOUCH_BUTTONS; i++) {
        CHECK(rect_inside_surface(l.zones[BUTTONS + i].rect, w, h));
        CHECK(rects_apart(l.zones[BUTTONS + i].rect, l.zones[STICK].rect));
        for (size_t j = 0; j < i; j++) {
            CHECK(rects_apart(l.zones[BUTTONS + i].rect, l.zones[BUTTONS + j].rect));
        }
    }
}

static void test_layout(void) {
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        for (size_t o = 0; o < ORIENTATIONS; o++) {
            check_layout((float)MATRIX_SIZES[i].width, (float)MATRIX_SIZES[i].height,
                         orientation_at(o));
        }
        check_layout((float)MATRIX_SIZES[i].width, (float)MATRIX_SIZES[i].height,
                     MOTECH_VIEWPORT_SQUARE);
    }
    for (unsigned s = 0; s < 40; s++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(s, &w, &h);
        for (size_t o = 0; o < ORIENTATIONS; o++) {
            check_layout(w, h, orientation_at(o));
        }
    }

    MoTechTouchLayout l;
    memset(&l, 0x5a, sizeof(l));
    l.width = 42.0f;
    CHECK_EQ(motech_touch_layout(0.0f, 100.0f, MOTECH_VIEWPORT_LANDSCAPE, &l), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_touch_layout(100.0f, -1.0f, MOTECH_VIEWPORT_LANDSCAPE, &l), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_touch_layout((float)INFINITY, 100.0f, MOTECH_VIEWPORT_LANDSCAPE, &l),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_touch_layout(100.0f, (float)NAN, MOTECH_VIEWPORT_LANDSCAPE, &l),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_touch_layout(100.0f, 100.0f, (MoTechViewportOrientation)77, &l),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_touch_layout(100.0f, 100.0f, MOTECH_VIEWPORT_LANDSCAPE, nullptr),
             MOTECH_ERR_INVALID);
    CHECK_EQ(l.width, 42.0f);
}

typedef struct Rig {
    MoTechTouchState state;
    MoTechTouchLayout layout;
    MoTechTouchEvents out;
    size_t n; /* the event count of the last step */
} Rig;

static void rig_init(Rig *r, float w, float h, MoTechViewportOrientation o) {
    CHECK_EQ(motech_touch_state_init(&r->state), MOTECH_OK);
    CHECK_EQ(motech_touch_layout(w, h, o, &r->layout), MOTECH_OK);
    r->n = 0;
}

/* A finger at a surface position, given in surface units. */
static MoTechTouchPoint at(const Rig *r, uint32_t id, double x, double y) {
    MoTechTouchPoint p = {id, (float)(x / wd(r->layout.width)), (float)(y / wd(r->layout.height)),
                          true};
    return p;
}

static int step(Rig *r, const MoTechTouchPoint *p, size_t count) {
    MoTechTouchFrame frame = {p, count};
    int status = motech_touch_step(&r->state, &r->layout, &frame, &r->out);
    r->n = r->out.count;
    return status;
}

static const MoTechInputEvent *find(const Rig *r, uint32_t type, uint32_t code) {
    for (size_t i = 0; i < r->n; i++) {
        if (r->out.items[i].type == type && r->out.items[i].code == code) {
            return &r->out.items[i];
        }
    }
    return nullptr;
}

/* The value of an event that must be present. NAN fails every comparison when it is not. */
static float value_of(const Rig *r, uint32_t type, uint32_t code) {
    const MoTechInputEvent *event = find(r, type, code);
    CHECK(event != nullptr);
    return event ? event->value : NAN;
}

static double cx(MoTechViewportRect r) {
    return wd(r.x) + wd(r.w) / 2.0;
}

static double cy(MoTechViewportRect r) {
    return wd(r.y) + wd(r.h) / 2.0;
}

static double clamp1(double v) {
    return fmax(-1.0, fmin(1.0, v));
}

static void check_stick(const Rig *r, double x, double y) {
    MoTechViewportRect z = r->layout.zones[STICK].rect;
    double radius = fmin(wd(z.w), wd(z.h)) / 2.0;
    const MoTechInputEvent *mx = find(r, MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_X);
    const MoTechInputEvent *my = find(r, MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_Y);
    CHECK(mx != nullptr);
    CHECK(my != nullptr);
    if (mx && my) {
        CHECK_EQ(mx->device, (uint32_t)MOTECH_DEVICE_TOUCH);
        CHECK_NEAR(mx->value, clamp1((x - cx(z)) / radius), EPS);
        CHECK_NEAR(my->value, clamp1(-(y - cy(z)) / radius), EPS);
    }
}

static void test_stick(float w, float h, MoTechViewportOrientation o) {
    Rig r;
    rig_init(&r, w, h, o);
    MoTechViewportRect z = r.layout.zones[STICK].rect;
    double radius = fmin(wd(z.w), wd(z.h)) / 2.0;
    MoTechTouchPoint p[2];

    p[0] = at(&r, 7, cx(z), cy(z));
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 2U);
    check_stick(&r, cx(z), cy(z));

    /* right and up read positive, at half the radius */
    p[0] = at(&r, 7, cx(z) + radius / 2.0, cy(z) - radius / 4.0);
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    check_stick(&r, cx(z) + radius / 2.0, cy(z) - radius / 4.0);
    CHECK_NEAR(value_of(&r, MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_X), 0.5, 1e-3);
    CHECK_NEAR(value_of(&r, MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_Y), 0.25, 1e-3);

    /* the stick finger owns the stick even when it leaves the zone, and the value is clamped */
    p[0] = at(&r, 7, wd(w) * 0.999, wd(h) * 0.001);
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    check_stick(&r, wd(w) * 0.999, wd(h) * 0.001);

    /* a second finger in the stick zone owns look, never the stick */
    p[0] = at(&r, 7, cx(z), cy(z));
    p[1] = at(&r, 8, cx(z) + 3.0, cy(z) + 5.0);
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    CHECK(find(&r, MOTECH_INPUT_MOTION, MOTECH_TOUCH_LOOK) == nullptr);
    p[1] = at(&r, 8, cx(z) + 13.0, cy(z) - 7.0);
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    const MoTechInputEvent *look = find(&r, MOTECH_INPUT_MOTION, MOTECH_TOUCH_LOOK);
    CHECK(look != nullptr);
    if (look) {
        CHECK_REL(look->dx, 10.0, 1e-3);
        CHECK_REL(look->dy, -12.0, 1e-3);
    }
    check_stick(&r, cx(z), cy(z));

    /* the stick finger lifts: both axes return to zero, the look finger stays */
    p[0] = at(&r, 8, cx(z) + 13.0, cy(z) - 7.0);
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 2U);
    CHECK_EQ(value_of(&r, MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_X), 0.0f);
    CHECK_EQ(value_of(&r, MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_Y), 0.0f);
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 0U);

    /* the stick is free again, and a finger whose down flag is false has lifted */
    p[0] = at(&r, 9, cx(z), cy(z));
    p[1] = at(&r, 8, cx(z), cy(z));
    p[1].down = false;
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    CHECK_EQ(r.n, 2U);
    CHECK(find(&r, MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_X) != nullptr);
    p[0].down = false;
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 2U);
    CHECK_EQ(step(&r, nullptr, 0), MOTECH_OK);
    CHECK_EQ(r.n, 0U);
}

static void test_look(float w, float h, MoTechViewportOrientation o) {
    Rig r;
    rig_init(&r, w, h, o);
    MoTechViewportRect z = r.layout.zones[LOOK].rect;
    double x = wd(z.x) + wd(z.w) * 0.5;
    double y = wd(z.y) + wd(z.h) * 0.1;
    MoTechTouchPoint p[2];

    /* a first finger in the look zone owns look, and its first sample has no delta */
    p[0] = at(&r, 1, x, y);
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 0U);
    p[0] = at(&r, 1, x + wd(w) * 0.01, y + wd(h) * 0.02);
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 1U);
    const MoTechInputEvent *look = find(&r, MOTECH_INPUT_MOTION, MOTECH_TOUCH_LOOK);
    CHECK(look != nullptr);
    if (look) {
        CHECK_EQ(look->device, (uint32_t)MOTECH_DEVICE_TOUCH);
        CHECK_REL(look->dx, wd(w) * 0.01, 1e-3);
        CHECK_REL(look->dy, wd(h) * 0.02, 1e-3);
    }
    /* a held finger that does not move writes nothing */
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 0U);

    /* two look fingers add their deltas */
    p[1] = at(&r, 2, x, y);
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    CHECK_EQ(r.n, 0U);
    p[0] = at(&r, 1, x + wd(w) * 0.01 + 4.0, y + wd(h) * 0.02);
    p[1] = at(&r, 2, x + 6.0, y - 2.0);
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    look = find(&r, MOTECH_INPUT_MOTION, MOTECH_TOUCH_LOOK);
    CHECK(look != nullptr);
    if (look) {
        CHECK_NEAR(look->dx, 10.0, 1e-2 + wd(w) * 1e-6);
        CHECK_NEAR(look->dy, -2.0, 1e-2 + wd(h) * 1e-6);
    }
}

static void test_buttons(float w, float h, MoTechViewportOrientation o) {
    Rig r;
    rig_init(&r, w, h, o);
    MoTechTouchPoint p[3];
    for (uint32_t b = 0; b < MOTECH_TOUCH_BUTTONS; b++) {
        MoTechViewportRect z = r.layout.zones[BUTTONS + b].rect;
        p[0] = at(&r, 100 + b, cx(z), cy(z));
        CHECK_EQ(step(&r, p, 1), MOTECH_OK);
        CHECK_EQ(r.n, 1U);
        const MoTechInputEvent *e = find(&r, MOTECH_INPUT_BUTTON, MOTECH_TOUCH_BUTTON_0 + b);
        CHECK(e != nullptr);
        if (e) {
            CHECK_EQ(e->device, (uint32_t)MOTECH_DEVICE_TOUCH);
            CHECK_EQ(e->value, 1.0f);
        }
        /* held and sliding inside writes nothing, and sliding out keeps the press */
        CHECK_EQ(step(&r, p, 1), MOTECH_OK);
        CHECK_EQ(r.n, 0U);
        p[0] = at(&r, 100 + b, wd(w) * 0.001, wd(h) * 0.001);
        CHECK_EQ(step(&r, p, 1), MOTECH_OK);
        CHECK_EQ(r.n, 0U);
        /* a second finger on the same pressed button owns look, not the button */
        p[1] = at(&r, 200 + b, cx(z), cy(z));
        CHECK_EQ(step(&r, p, 2), MOTECH_OK);
        CHECK_EQ(r.n, 0U);
        /* the button releases when its own finger lifts */
        p[0] = p[1];
        CHECK_EQ(step(&r, p, 1), MOTECH_OK);
        CHECK_EQ(r.n, 1U);
        e = find(&r, MOTECH_INPUT_BUTTON, MOTECH_TOUCH_BUTTON_0 + b);
        CHECK(e != nullptr);
        if (e) {
            CHECK_EQ(e->value, 0.0f);
        }
        CHECK_EQ(step(&r, nullptr, 0), MOTECH_OK);
        CHECK_EQ(r.n, 0U);
    }

    /* all four buttons at once, then a look finger sliding into a free button */
    for (uint32_t b = 0; b < MOTECH_TOUCH_BUTTONS; b++) {
        MoTechTouchPoint all[MOTECH_TOUCH_BUTTONS];
        for (uint32_t k = 0; k <= b; k++) {
            all[k] = at(&r, 300 + k, cx(r.layout.zones[BUTTONS + k].rect),
                        cy(r.layout.zones[BUTTONS + k].rect));
        }
        CHECK_EQ(step(&r, all, b + 1), MOTECH_OK);
        CHECK_EQ(r.n, 1U);
        CHECK(find(&r, MOTECH_INPUT_BUTTON, MOTECH_TOUCH_BUTTON_0 + b) != nullptr);
    }
    CHECK_EQ(step(&r, nullptr, 0), MOTECH_OK);
    CHECK_EQ(r.n, MOTECH_TOUCH_BUTTONS);

    MoTechViewportRect z = r.layout.zones[BUTTONS + 2].rect;
    double lx = wd(r.layout.zones[LOOK].rect.x) + wd(r.layout.zones[LOOK].rect.w) * 0.5;
    double ly = wd(r.layout.zones[LOOK].rect.y) + wd(r.layout.zones[LOOK].rect.h) * 0.1;
    p[0] = at(&r, 400, lx, ly);
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    p[0] = at(&r, 400, cx(z), cy(z));
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 1U);
    CHECK(find(&r, MOTECH_INPUT_BUTTON, MOTECH_TOUCH_BUTTON_2) != nullptr);
    CHECK_EQ(step(&r, nullptr, 0), MOTECH_OK);
    CHECK_EQ(r.n, 1U);
    CHECK_EQ(value_of(&r, MOTECH_INPUT_BUTTON, MOTECH_TOUCH_BUTTON_2), 0.0f);
}

static void test_first_finger_wins(void) {
    Rig r;
    rig_init(&r, WEIRD_MID_W, WEIRD_MID_H, MOTECH_VIEWPORT_LANDSCAPE);
    MoTechViewportRect z = r.layout.zones[STICK].rect;
    MoTechTouchPoint p[2];
    p[0] = at(&r, 5, cx(z) - 10.0, cy(z));
    p[1] = at(&r, 4, cx(z) + 10.0, cy(z));
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    double radius = fmin(wd(z.w), wd(z.h)) / 2.0;
    const MoTechInputEvent *mx = find(&r, MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_X);
    CHECK(mx != nullptr);
    if (mx) {
        CHECK_NEAR(mx->value, -10.0 / radius, 1e-3);
    }
}

static void test_errors(void) {
    Rig r;
    rig_init(&r, WEIRD_MID_W, WEIRD_MID_H, MOTECH_VIEWPORT_LANDSCAPE);
    MoTechTouchPoint p[MOTECH_TOUCH_MAX_FINGERS + 1];
    for (size_t i = 0; i < MOTECH_TOUCH_MAX_FINGERS + 1; i++) {
        p[i] = at(&r, (uint32_t)i, 10.0, 10.0);
    }
    p[0] = at(&r, 1, cx(r.layout.zones[STICK].rect), cy(r.layout.zones[STICK].rect));
    CHECK_EQ(step(&r, p, 1), MOTECH_OK);
    MoTechTouchFinger saved = r.state.fingers[0];
    CHECK_EQ(r.state.count, 1U);
    r.out.count = 99;
    MoTechTouchEvents *out = &r.out;

    p[1] = p[0];
    CHECK_EQ(step(&r, p, 2), MOTECH_ERR_INVALID);
    p[1] = at(&r, 2, 1.0, 1.0);
    p[1].x = 1.5f;
    CHECK_EQ(step(&r, p, 2), MOTECH_ERR_INVALID);
    p[1].x = -0.1f;
    CHECK_EQ(step(&r, p, 2), MOTECH_ERR_INVALID);
    p[1].x = (float)NAN;
    CHECK_EQ(step(&r, p, 2), MOTECH_ERR_INVALID);
    p[1].x = 0.5f;
    p[1].y = (float)INFINITY;
    CHECK_EQ(step(&r, p, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(step(&r, p, MOTECH_TOUCH_MAX_FINGERS + 1), MOTECH_ERR_FULL);
    CHECK_EQ(step(&r, nullptr, 1), MOTECH_ERR_INVALID);
    MoTechTouchFrame one = {p, 1};
    CHECK_EQ(motech_touch_step(&r.state, &r.layout, &one, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_touch_step(&r.state, &r.layout, nullptr, out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_touch_step(&r.state, nullptr, &one, out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_touch_step(nullptr, &r.layout, &one, out), MOTECH_ERR_INVALID);
    MoTechTouchLayout bad = r.layout;
    bad.width = 0.0f;
    CHECK_EQ(motech_touch_step(&r.state, &bad, &one, out), MOTECH_ERR_INVALID);
    CHECK_EQ(r.out.count, 99U);
    CHECK_EQ(r.state.count, 1U);
    CHECK_EQ(r.state.fingers[0].id, saved.id);
    CHECK_EQ(r.state.fingers[0].kind, saved.kind);
    CHECK_EQ(r.state.fingers[0].code, saved.code);
    CHECK_EQ(r.state.fingers[0].x, saved.x);
    CHECK_EQ(r.state.fingers[0].y, saved.y);

    /* a state that was never initialized is refused, and a null state cannot be initialized */
    MoTechTouchState raw;
    memset(&raw, 0, sizeof(raw));
    CHECK_EQ(motech_touch_step(&raw, &r.layout, &one, out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_touch_state_init(nullptr), MOTECH_ERR_INVALID);

    /* ten fingers is the limit and works: one stick, four buttons, five look */
    Rig t;
    rig_init(&t, WEIRD_MAX_W, WEIRD_MAX_H, MOTECH_VIEWPORT_PORTRAIT);
    MoTechTouchPoint ten[MOTECH_TOUCH_MAX_FINGERS];
    ten[0] = at(&t, 0, cx(t.layout.zones[STICK].rect), cy(t.layout.zones[STICK].rect));
    for (uint32_t b = 0; b < MOTECH_TOUCH_BUTTONS; b++) {
        ten[1 + b] = at(&t, 1 + b, cx(t.layout.zones[BUTTONS + b].rect),
                        cy(t.layout.zones[BUTTONS + b].rect));
    }
    for (uint32_t k = 5; k < MOTECH_TOUCH_MAX_FINGERS; k++) {
        ten[k] = at(&t, k, wd(WEIRD_MAX_W) * 0.5, wd(WEIRD_MAX_H) * 0.1);
    }
    CHECK_EQ(step(&t, ten, MOTECH_TOUCH_MAX_FINGERS), MOTECH_OK);
    CHECK_EQ(t.n, 2U + MOTECH_TOUCH_BUTTONS);
    CHECK_EQ(step(&t, nullptr, 0), MOTECH_OK);
    CHECK_EQ(t.n, 2U + MOTECH_TOUCH_BUTTONS);
    CHECK_EQ(t.state.count, 0U);
}

/* A finger at fixed fractions of the surface. */
static MoTechTouchPoint finger(uint32_t id, double fx, double fy) {
    MoTechTouchPoint p = {id, (float)fx, (float)fy, true};
    return p;
}

/* A resize or rotation with fingers held still moves nothing, later motion uses the new size. */
static void test_resize(void) {
    Rig r;
    rig_init(&r, WEIRD_MID_W, WEIRD_MID_H, MOTECH_VIEWPORT_LANDSCAPE);
    MoTechTouchPoint p = finger(1, 0.75, 0.2);
    CHECK_EQ(step(&r, &p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 0U);
    static const float SIZES[][2] = {
        {WEIRD_MAX_W, WEIRD_MAX_H}, {WEIRD_TALL_W, WEIRD_TALL_H}, {WEIRD_MID_W, WEIRD_MID_H}};
    for (size_t i = 0; i < sizeof SIZES / sizeof SIZES[0]; i++) {
        float w = SIZES[i][0];
        float h = SIZES[i][1];
        MoTechViewportOrientation o = w > h ? MOTECH_VIEWPORT_LANDSCAPE : MOTECH_VIEWPORT_PORTRAIT;
        CHECK_EQ(motech_touch_layout(w, h, o, &r.layout), MOTECH_OK);
        CHECK_EQ(step(&r, &p, 1), MOTECH_OK);
        CHECK_EQ(r.n, 0U);
    }
    CHECK_EQ(motech_touch_layout(WEIRD_MAX_W, WEIRD_MAX_H, MOTECH_VIEWPORT_LANDSCAPE, &r.layout),
             MOTECH_OK);
    p = finger(1, 0.85, 0.3);
    CHECK_EQ(step(&r, &p, 1), MOTECH_OK);
    const MoTechInputEvent *look = find(&r, MOTECH_INPUT_MOTION, MOTECH_TOUCH_LOOK);
    CHECK(look != nullptr);
    if (look) {
        CHECK_REL(look->dx, 0.1 * wd(WEIRD_MAX_W), 1e-5);
        CHECK_REL(look->dy, 0.1 * wd(WEIRD_MAX_H), 1e-5);
    }
}

/* One second of a look drag and a stick push at a rate: the total does not depend on the rate. */
static void check_touch_rate(float w, float h, int hz) {
    Rig r;
    rig_init(&r, w, h, w > h ? MOTECH_VIEWPORT_LANDSCAPE : MOTECH_VIEWPORT_PORTRAIT);
    MoTechViewportRect z = r.layout.zones[STICK].rect;
    MoTechTouchPoint p[2];
    p[0] = at(&r, 1, cx(z), cy(z));
    p[1] = finger(2, 0.55, 0.1);
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    double dx = 0.0;
    double dy = 0.0;
    double radius = fmin(wd(z.w), wd(z.h)) / 2.0;
    for (int i = 1; i <= hz; i++) {
        double t = (double)i / (double)hz;
        p[0] = at(&r, 1, cx(z) + radius * t, cy(z));
        p[1] = finger(2, 0.55 + 0.3 * t, 0.1 + 0.2 * t);
        CHECK_EQ(step(&r, p, 2), MOTECH_OK);
        const MoTechInputEvent *look = find(&r, MOTECH_INPUT_MOTION, MOTECH_TOUCH_LOOK);
        CHECK(look != nullptr);
        if (look) {
            dx += wd(look->dx);
            dy += wd(look->dy);
        }
        check_stick(&r, cx(z) + radius * t, cy(z));
    }
    CHECK_REL(dx, 0.3 * wd(w), 1e-4);
    CHECK_REL(dy, 0.2 * wd(h), 1e-4);
}

static void test_rates(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        check_touch_rate(w, h, (int)WEIRD_HZ_LOW);
        check_touch_rate(w, h, (int)WEIRD_HZ_HIGH);
    }
}

/* The edges of the surface are legal finger positions and one float step past them is not. */
static void test_surface_edges(void) {
    Rig r;
    rig_init(&r, WEIRD_MAX_W, WEIRD_MAX_H, MOTECH_VIEWPORT_LANDSCAPE);
    MoTechTouchPoint p[2] = {finger(0, 0.0, 0.0), finger(UINT32_MAX, 1.0, 1.0)};
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    CHECK_EQ(r.state.count, 2U);
    p[1].x = nextafterf(1.0f, 2.0f);
    CHECK_EQ(step(&r, p, 2), MOTECH_ERR_INVALID);
    p[1].x = 1.0f;
    p[1].y = nextafterf(0.0f, -1.0f);
    CHECK_EQ(step(&r, p, 2), MOTECH_ERR_INVALID);
}

/* A held stick on a surface shrunk until its zone has no size reads centered, not fully pushed. */
static void test_stick_of_no_size(void) {
    Rig r;
    rig_init(&r, WEIRD_MID_W, WEIRD_MID_H, MOTECH_VIEWPORT_LANDSCAPE);
    MoTechTouchPoint p = finger(1, 0.25, 0.5);
    CHECK_EQ(step(&r, &p, 1), MOTECH_OK);
    CHECK_EQ(motech_touch_layout(FLT_TRUE_MIN, FLT_TRUE_MIN, MOTECH_VIEWPORT_SQUARE, &r.layout),
             MOTECH_OK);
    CHECK_EQ(step(&r, &p, 1), MOTECH_OK);
    CHECK_EQ(value_of(&r, MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_X), 0.0f);
    CHECK_EQ(value_of(&r, MOTECH_INPUT_AXIS, MOTECH_TOUCH_MOVE_Y), 0.0f);
}

/* The zone edges of the largest surfaces are sums of fractions, and none leaves the float range. */
static void test_largest_layout(void) {
    static const MoTechViewportOrientation KINDS[] = {
        MOTECH_VIEWPORT_LANDSCAPE, MOTECH_VIEWPORT_PORTRAIT, MOTECH_VIEWPORT_SQUARE};
    for (size_t o = 0; o < sizeof KINDS / sizeof KINDS[0]; o++) {
        MoTechTouchLayout l;
        CHECK_EQ(motech_touch_layout(FLT_MAX, FLT_MAX, KINDS[o], &l), MOTECH_OK);
        for (size_t i = 0; i < l.zone_count; i++) {
            MoTechViewportRect z = l.zones[i].rect;
            CHECK(z.w > 0.0f && z.h > 0.0f);
            CHECK(isfinite(z.x + z.w) && isfinite(z.y + z.h));
        }
    }
}

/* Every look finger crossing the largest surface at once sums to the float limit, not infinity. */
static void test_look_sum_held(void) {
    Rig r;
    rig_init(&r, FLT_MAX, FLT_MAX, MOTECH_VIEWPORT_LANDSCAPE);
    static const double ENDS[][2] = {{0.9, 0.4}, {0.0, 0.0}, {0.9, 0.4}};
    MoTechTouchPoint p[MOTECH_TOUCH_MAX_FINGERS];
    for (size_t s = 0; s < sizeof ENDS / sizeof ENDS[0]; s++) {
        for (uint32_t i = 0; i < MOTECH_TOUCH_MAX_FINGERS; i++) {
            p[i] = finger(i, ENDS[s][0], ENDS[s][1]);
        }
        CHECK_EQ(step(&r, p, MOTECH_TOUCH_MAX_FINGERS), MOTECH_OK);
        if (s == 0) {
            continue;
        }
        const MoTechInputEvent *look = find(&r, MOTECH_INPUT_MOTION, MOTECH_TOUCH_LOOK);
        CHECK(look != nullptr);
        if (look) {
            float limit = s == 1 ? -FLT_MAX : FLT_MAX;
            CHECK_EQ(look->dx, limit);
            CHECK_EQ(look->dy, limit);
        }
    }
}

/* One event at its place in the order of a step. */
static void check_event(const Rig *r, size_t i, uint32_t type, uint32_t code, double value) {
    CHECK(i < r->n);
    if (i < r->n) {
        const MoTechInputEvent *e = &r->out.items[i];
        CHECK_EQ(e->type, type);
        CHECK_EQ(e->device, (uint32_t)MOTECH_DEVICE_TOUCH);
        CHECK_EQ(e->code, code);
        CHECK_NEAR(e->value, value, EPS);
    }
}

/* The ready made list writes the stick, then the look, then the buttons, on the codes 1 to 7. */
static void test_ready_made_order(void) {
    Rig r;
    rig_init(&r, WEIRD_MID_W, WEIRD_MID_H, MOTECH_VIEWPORT_LANDSCAPE);
    MoTechViewportRect z = r.layout.zones[STICK].rect;
    MoTechTouchPoint p[2 + MOTECH_TOUCH_BUTTONS];
    for (uint32_t b = 0; b < MOTECH_TOUCH_BUTTONS; b++) {
        MoTechViewportRect button = r.layout.zones[BUTTONS + b].rect;
        p[b] = at(&r, b, cx(button), cy(button));
    }
    p[4] = finger(4, 0.75, 0.1);
    p[5] = at(&r, 5, cx(z), cy(z));
    CHECK_EQ(step(&r, &p[4], 2), MOTECH_OK);
    p[4] = finger(4, 0.8, 0.2);
    CHECK_EQ(step(&r, p, 2 + MOTECH_TOUCH_BUTTONS), MOTECH_OK);
    CHECK_EQ(r.n, 7U);
    check_event(&r, 0, MOTECH_INPUT_AXIS, 1, 0.0);
    check_event(&r, 1, MOTECH_INPUT_AXIS, 2, 0.0);
    check_event(&r, 2, MOTECH_INPUT_MOTION, 3, 0.0);
    for (uint32_t b = 0; b < MOTECH_TOUCH_BUTTONS; b++) {
        check_event(&r, 3 + b, MOTECH_INPUT_BUTTON, 4 + b, 1.0);
    }
}

/* The codes of a list that a title wrote: two sticks and six buttons, and no drag. */
constexpr uint32_t LEFT_X = 20;
constexpr uint32_t RIGHT_X = 22;
constexpr uint32_t FIRST_BUTTON = 30;
constexpr uint32_t SIX = 6;

static void two_stick_rig(Rig *r) {
    CHECK_EQ(motech_touch_state_init(&r->state), MOTECH_OK);
    r->n = 0;
    r->layout = (MoTechTouchLayout){
        .width = 1000.0f,
        .height = 500.0f,
        .zone_count = 2 + SIX,
        .zones = {{MOTECH_TOUCH_ZONE_STICK, LEFT_X, {0.0f, 250.0f, 250.0f, 250.0f}},
                  {MOTECH_TOUCH_ZONE_STICK, RIGHT_X, {750.0f, 250.0f, 250.0f, 250.0f}}}};
    for (uint32_t b = 0; b < SIX; b++) {
        r->layout.zones[2 + b] =
            (MoTechTouchZone){MOTECH_TOUCH_ZONE_BUTTON,
                              FIRST_BUTTON + b,
                              {100.0f + 130.0f * (float)b, 20.0f, 100.0f, 100.0f}};
    }
}

static void test_two_sticks_six_buttons(void) {
    Rig r;
    two_stick_rig(&r);
    MoTechTouchPoint p[2 + SIX];
    p[0] = at(&r, 1, 125.0 + 62.5, 375.0);
    p[1] = at(&r, 2, 875.0, 375.0 - 62.5);
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    CHECK_EQ(r.n, 4U);
    for (uint32_t b = 0; b < SIX; b++) {
        p[2 + b] = at(&r, 10 + b, 150.0 + 130.0 * (double)b, 70.0);
    }
    CHECK_EQ(step(&r, p, 2 + SIX), MOTECH_OK);
    CHECK_EQ(r.n, 4U + SIX);
    check_event(&r, 0, MOTECH_INPUT_AXIS, LEFT_X, 0.5);
    check_event(&r, 1, MOTECH_INPUT_AXIS, LEFT_X + 1, 0.0);
    check_event(&r, 2, MOTECH_INPUT_AXIS, RIGHT_X, 0.0);
    check_event(&r, 3, MOTECH_INPUT_AXIS, RIGHT_X + 1, 0.5);
    for (uint32_t b = 0; b < SIX; b++) {
        check_event(&r, 4 + b, MOTECH_INPUT_BUTTON, FIRST_BUTTON + b, 1.0);
    }

    /* the left stick and the last button lift, and nothing else changes */
    CHECK_EQ(step(&r, &p[1], SIX), MOTECH_OK);
    CHECK_EQ(r.n, 5U);
    check_event(&r, 0, MOTECH_INPUT_AXIS, LEFT_X, 0.0);
    check_event(&r, 1, MOTECH_INPUT_AXIS, LEFT_X + 1, 0.0);
    check_event(&r, 2, MOTECH_INPUT_AXIS, RIGHT_X, 0.0);
    check_event(&r, 3, MOTECH_INPUT_AXIS, RIGHT_X + 1, 0.5);
    check_event(&r, 4, MOTECH_INPUT_BUTTON, FIRST_BUTTON + SIX - 1, 0.0);

    CHECK_EQ(step(&r, nullptr, 0), MOTECH_OK);
    CHECK_EQ(r.n, 2U + SIX - 1);
    CHECK_EQ(r.state.count, 0U);
}

/* Without a drag a finger beside every zone does nothing until it slides into a free button. */
static void test_finger_of_no_zone(void) {
    Rig r;
    two_stick_rig(&r);
    MoTechTouchPoint p = at(&r, 1, 500.0, 400.0);
    CHECK_EQ(step(&r, &p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 0U);
    p = at(&r, 1, 875.0, 375.0); /* a stick takes new fingers only */
    CHECK_EQ(step(&r, &p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 0U);
    p = at(&r, 1, 150.0, 70.0);
    CHECK_EQ(step(&r, &p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 1U);
    check_event(&r, 0, MOTECH_INPUT_BUTTON, FIRST_BUTTON, 1.0);
    CHECK_EQ(step(&r, nullptr, 0), MOTECH_OK);
    CHECK_EQ(r.n, 1U);
    check_event(&r, 0, MOTECH_INPUT_BUTTON, FIRST_BUTTON, 0.0);
}

/* A new list releases what only the old one had, so no stick or button stays held. */
static void test_list_change(void) {
    Rig r;
    two_stick_rig(&r);
    MoTechTouchPoint p[2] = {at(&r, 1, 200.0, 375.0), at(&r, 2, 150.0, 70.0)};
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    CHECK_EQ(r.n, 3U);
    CHECK_EQ(motech_touch_layout(1000.0f, 500.0f, MOTECH_VIEWPORT_LANDSCAPE, &r.layout), MOTECH_OK);
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    CHECK_EQ(r.n, 3U);
    check_event(&r, 0, MOTECH_INPUT_AXIS, LEFT_X, 0.0);
    check_event(&r, 1, MOTECH_INPUT_AXIS, LEFT_X + 1, 0.0);
    check_event(&r, 2, MOTECH_INPUT_BUTTON, FIRST_BUTTON, 0.0);
    CHECK_EQ(step(&r, p, 2), MOTECH_OK);
    CHECK_EQ(r.n, 0U);
    CHECK_EQ(step(&r, nullptr, 0), MOTECH_OK);
    CHECK_EQ(r.n, 0U);
}

/* Each drag sums its own fingers, and a finger beside both goes to the first. */
static void test_two_drags(void) {
    Rig r;
    two_stick_rig(&r);
    r.layout.zone_count = 2;
    r.layout.zones[0] = (MoTechTouchZone){MOTECH_TOUCH_ZONE_DRAG, 40, {0.0f, 0.0f, 400.0f, 500.0f}};
    r.layout.zones[1] =
        (MoTechTouchZone){MOTECH_TOUCH_ZONE_DRAG, 41, {600.0f, 0.0f, 400.0f, 500.0f}};
    MoTechTouchPoint p[3] = {at(&r, 1, 800.0, 100.0), at(&r, 2, 100.0, 100.0),
                             at(&r, 3, 500.0, 100.0)};
    CHECK_EQ(step(&r, p, 3), MOTECH_OK);
    CHECK_EQ(r.n, 0U);
    p[0] = at(&r, 1, 790.0, 100.0);
    p[1] = at(&r, 2, 105.0, 100.0);
    p[2] = at(&r, 3, 520.0, 130.0);
    CHECK_EQ(step(&r, p, 3), MOTECH_OK);
    CHECK_EQ(r.n, 2U);
    check_event(&r, 0, MOTECH_INPUT_MOTION, 40, 0.0);
    check_event(&r, 1, MOTECH_INPUT_MOTION, 41, 0.0);
    CHECK_NEAR(r.out.items[0].dx, 25.0, 1e-2);
    CHECK_NEAR(r.out.items[0].dy, 30.0, 1e-2);
    CHECK_NEAR(r.out.items[1].dx, -10.0, 1e-2);
}

/* A list with one bad zone is refused, and the state and the events stay as they were. */
static void refuse_zone(uint32_t kind, uint32_t code, MoTechViewportRect rect) {
    Rig r;
    two_stick_rig(&r);
    r.layout.zones[2] = (MoTechTouchZone){.kind = kind, .code = code, .rect = rect};
    r.out.count = 99;
    MoTechTouchPoint p = at(&r, 1, 125.0, 375.0);
    CHECK_EQ(step(&r, &p, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(r.out.count, 99U);
    CHECK_EQ(r.state.count, 0U);
}

static void test_bad_zones(void) {
    const MoTechViewportRect rect = {100.0f, 20.0f, 100.0f, 100.0f};
    refuse_zone(0, FIRST_BUTTON, rect);
    refuse_zone(MOTECH_TOUCH_ZONE_BUTTON + 1, FIRST_BUTTON, rect);
    refuse_zone(MOTECH_TOUCH_ZONE_BUTTON, 0, rect);
    refuse_zone(MOTECH_TOUCH_ZONE_STICK, UINT32_MAX, rect);
    /* a code that another zone writes */
    refuse_zone(MOTECH_TOUCH_ZONE_BUTTON, LEFT_X, rect);
    refuse_zone(MOTECH_TOUCH_ZONE_BUTTON, LEFT_X + 1, rect);
    refuse_zone(MOTECH_TOUCH_ZONE_STICK, LEFT_X - 1, rect);
    MoTechViewportRect bad = rect;
    bad.x = (float)NAN;
    refuse_zone(MOTECH_TOUCH_ZONE_BUTTON, FIRST_BUTTON, bad);
    bad = rect;
    bad.w = (float)INFINITY;
    refuse_zone(MOTECH_TOUCH_ZONE_BUTTON, FIRST_BUTTON, bad);
    bad = rect;
    bad.h = -1.0f;
    refuse_zone(MOTECH_TOUCH_ZONE_BUTTON, FIRST_BUTTON, bad);

    Rig r;
    two_stick_rig(&r);
    MoTechTouchPoint p = at(&r, 1, 125.0, 375.0);
    r.layout.zone_count = MOTECH_TOUCH_MAX_ZONES + 1;
    CHECK_EQ(step(&r, &p, 1), MOTECH_ERR_INVALID);
    r.layout.zone_count = 0;
    CHECK_EQ(step(&r, &p, 1), MOTECH_OK);
    CHECK_EQ(r.n, 0U);
}

int main(void) {
    test_begin();
    test_resize();
    test_rates();
    test_surface_edges();
    test_layout();
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        for (size_t o = 0; o < ORIENTATIONS; o++) {
            float w = (float)MATRIX_SIZES[i].width;
            float h = (float)MATRIX_SIZES[i].height;
            test_stick(w, h, orientation_at(o));
            test_look(w, h, orientation_at(o));
            test_buttons(w, h, orientation_at(o));
        }
    }
    for (unsigned s = 0; s < 20; s++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(s, &w, &h);
        if (w < MIN_STEP_SIZE || h < MIN_STEP_SIZE) {
            continue; /* the fixed pixel offsets of the step tests need room */
        }
        for (size_t o = 0; o < ORIENTATIONS; o++) {
            test_stick(w, h, orientation_at(o));
            test_look(w, h, orientation_at(o));
            test_buttons(w, h, orientation_at(o));
        }
    }
    test_first_finger_wins();
    test_errors();
    test_stick_of_no_size();
    test_look_sum_held();
    test_largest_layout();
    test_ready_made_order();
    test_two_sticks_six_buttons();
    test_finger_of_no_zone();
    test_list_change();
    test_two_drags();
    test_bad_zones();
    return test_finish();
}
