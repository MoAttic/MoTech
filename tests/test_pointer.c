#include <float.h>

#include "check.h"
#include "matrix.h"
#include "motech/pointer.h"
#include "motech/viewport.h"
#include "weird.h"

/* Box ids and slots of the layout that every sweep builds from the target size alone. */
enum { ID_BUTTON = 10, ID_SLIDER, ID_STEPPER, ID_TAB, ID_TOP, ID_GLASS };
enum { BOX_COUNT = 6, SLOT_BUTTON = 0, SLOT_TOP = 4 };

typedef struct Rig {
    MoTechPointerSurface surface;
    MoTechViewportRect fit;
    MoTechPointerBox boxes[BOX_COUNT];
    MoTechPointerState state;
    uint64_t serial;
} Rig;

/* Writes a raw int over an enum, to forge a value no enumerator names. */
static void poke(void *enum_slot, int raw) {
    memcpy(enum_slot, &raw, sizeof raw);
}

static MoTechViewportRect rect_of(float tw, float th, double x, double y, double w, double h) {
    return (MoTechViewportRect){(float)(x * (double)tw), (float)(y * (double)th),
                                (float)(w * (double)tw), (float)(h * (double)th)};
}

static void build_boxes(Rig *rig) {
    float tw = rig->surface.target_w;
    float th = rig->surface.target_h;
    MoTechPointerBox *b = rig->boxes;
    b[0] = (MoTechPointerBox){
        ID_BUTTON, MOTECH_POINTER_BUTTON, rect_of(tw, th, 0.1, 0.1, 0.2, 0.1), {0, 0, 0, 0}, true};
    b[1] = (MoTechPointerBox){ID_SLIDER, MOTECH_POINTER_SLIDER, rect_of(tw, th, 0.1, 0.3, 0.4, 0.1),
                              rect_of(tw, th, 0.15, 0.3, 0.3, 0.1), true};
    b[2] = (MoTechPointerBox){ID_STEPPER,
                              MOTECH_POINTER_STEPPER,
                              rect_of(tw, th, 0.1, 0.5, 0.4, 0.1),
                              {0, 0, 0, 0},
                              true};
    b[3] = (MoTechPointerBox){
        ID_TAB, MOTECH_POINTER_TAB, rect_of(tw, th, 0.6, 0.5, 0.3, 0.1), {0, 0, 0, 0}, true};
    b[SLOT_TOP] = (MoTechPointerBox){
        ID_TOP, MOTECH_POINTER_BUTTON, rect_of(tw, th, 0.25, 0.1, 0.1, 0.1), {0, 0, 0, 0}, true};
    b[5] = (MoTechPointerBox){
        ID_GLASS, MOTECH_POINTER_BUTTON, rect_of(tw, th, 0.6, 0.5, 0.3, 0.1), {0, 0, 0, 0}, false};
}

static void rig_make(Rig *rig, float w, float h, float tw, float th) {
    *rig = (Rig){0};
    rig->surface = (MoTechPointerSurface){w, h, tw, th};
    CHECK_EQ(motech_viewport_fit(w, h, tw / th, &rig->fit), MOTECH_OK);
    CHECK_EQ(motech_pointer_state_init(&rig->state), MOTECH_OK);
    build_boxes(rig);
}

/* The window point that shows target point (tx, ty), derived from the fitted rectangle. */
static MoTechPointerPoint window_of(const Rig *rig, double tx, double ty) {
    return (MoTechPointerPoint){
        (float)((double)rig->fit.x + tx / (double)rig->surface.target_w * (double)rig->fit.w),
        (float)((double)rig->fit.y + ty / (double)rig->surface.target_h * (double)rig->fit.h)};
}

static MoTechPointerPoint target_of(const Rig *rig, double fx, double fy) {
    return (MoTechPointerPoint){(float)(fx * (double)rig->surface.target_w),
                                (float)(fy * (double)rig->surface.target_h)};
}

/* Sends one event whose point is given as target fractions, through the real window mapping. */
static MoTechPointerGesture feed(Rig *rig, MoTechPointerEventKind kind, MoTechPointerButton button,
                                 double fx, double fy, int wheel) {
    MoTechPointerPoint want = target_of(rig, fx, fy);
    MoTechPointerPoint win = window_of(rig, (double)want.x, (double)want.y);
    MoTechPointerEvent event = {++rig->serial, kind, button, {0, 0}, wheel};
    CHECK_EQ(motech_pointer_map(rig->surface, win, &event.point), MOTECH_OK);
    CHECK_NEAR(event.point.x, want.x, 1e-3 * (double)rig->surface.target_w);
    CHECK_NEAR(event.point.y, want.y, 1e-3 * (double)rig->surface.target_h);
    MoTechPointerGesture gesture = {MOTECH_GESTURE_BACK, 99, 9.0f, 9};
    CHECK_EQ(motech_pointer_step(&rig->state, rig->boxes, BOX_COUNT, &event, &gesture), MOTECH_OK);
    return gesture;
}

static void expect(MoTechPointerGesture g, MoTechPointerGestureKind kind, uint32_t id, int turn) {
    CHECK_EQ(g.kind, kind);
    CHECK_EQ(g.id, id);
    CHECK_EQ(g.turn, turn);
}

static void check_buttons(Rig *rig) {
    constexpr MoTechPointerEventKind PRESS = MOTECH_POINTER_PRESS;
    constexpr MoTechPointerEventKind RELEASE = MOTECH_POINTER_RELEASE;
    constexpr MoTechPointerButton PRIMARY = MOTECH_POINTER_PRIMARY;
    expect(feed(rig, MOTECH_POINTER_MOVE, PRIMARY, 0.15, 0.15, 0), MOTECH_GESTURE_HOVER, ID_BUTTON,
           0);
    /* the deeper focusable box wins in the overlap, the glass above the tab never takes focus */
    expect(feed(rig, MOTECH_POINTER_MOVE, PRIMARY, 0.28, 0.15, 0), MOTECH_GESTURE_HOVER, ID_TOP, 0);
    expect(feed(rig, MOTECH_POINTER_MOVE, PRIMARY, 0.75, 0.55, 0), MOTECH_GESTURE_HOVER, ID_TAB, 0);
    expect(feed(rig, MOTECH_POINTER_MOVE, PRIMARY, 0.95, 0.95, 0), MOTECH_GESTURE_NONE, 0, 0);
    /* press and release on one box activates, a press never activates by itself */
    expect(feed(rig, PRESS, PRIMARY, 0.15, 0.15, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, RELEASE, PRIMARY, 0.16, 0.16, 0), MOTECH_GESTURE_ACTIVATE, ID_BUTTON, 0);
    /* a second release has nothing to activate */
    expect(feed(rig, RELEASE, PRIMARY, 0.16, 0.16, 0), MOTECH_GESTURE_NONE, 0, 0);
    /* release elsewhere cancels */
    expect(feed(rig, PRESS, PRIMARY, 0.15, 0.15, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, RELEASE, PRIMARY, 0.75, 0.55, 0), MOTECH_GESTURE_NONE, 0, 0);
    /* only the primary button acts */
    expect(feed(rig, PRESS, MOTECH_POINTER_SECONDARY, 0.15, 0.15, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, RELEASE, MOTECH_POINTER_SECONDARY, 0.15, 0.15, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, MOTECH_POINTER_BACK, PRIMARY, 0.0, 0.0, 0), MOTECH_GESTURE_BACK, 0, 0);
}

static void check_slider(Rig *rig) {
    constexpr MoTechPointerButton PRIMARY = MOTECH_POINTER_PRIMARY;
    double first = weird_fraction(7);
    double second = weird_fraction(8);
    /* track spans 0.15 to 0.45 of the target width */
    MoTechPointerGesture g = feed(rig, MOTECH_POINTER_PRESS, PRIMARY, 0.15 + 0.3 * first, 0.35, 0);
    expect(g, MOTECH_GESTURE_SET_LEVEL, ID_SLIDER, 0);
    CHECK_NEAR(g.fraction, first, 1e-3);
    g = feed(rig, MOTECH_POINTER_MOVE, PRIMARY, 0.15 + 0.3 * second, 0.9, 0);
    expect(g, MOTECH_GESTURE_SET_LEVEL, ID_SLIDER, 0);
    CHECK_NEAR(g.fraction, second, 1e-3);
    /* a drag past either end holds the end exactly */
    g = feed(rig, MOTECH_POINTER_MOVE, PRIMARY, 0.7, 0.35, 0);
    CHECK_EQ(g.fraction, 1.0f);
    g = feed(rig, MOTECH_POINTER_MOVE, PRIMARY, 0.02, 0.35, 0);
    CHECK_EQ(g.fraction, 0.0f);
    expect(feed(rig, MOTECH_POINTER_RELEASE, PRIMARY, 0.3, 0.35, 0), MOTECH_GESTURE_NONE, 0, 0);
    /* after release a move only hovers */
    expect(feed(rig, MOTECH_POINTER_MOVE, PRIMARY, 0.3, 0.35, 0), MOTECH_GESTURE_HOVER, ID_SLIDER,
           0);
    /* a press on the slider box but off its track sets nothing and starts no drag */
    expect(feed(rig, MOTECH_POINTER_PRESS, PRIMARY, 0.12, 0.35, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, MOTECH_POINTER_MOVE, PRIMARY, 0.3, 0.35, 0), MOTECH_GESTURE_HOVER, ID_SLIDER,
           0);
}

static void check_turns(Rig *rig) {
    constexpr MoTechPointerButton PRIMARY = MOTECH_POINTER_PRIMARY;
    /* stepper spans 0.1 to 0.5, tab spans 0.6 to 0.9, the halves split at 0.3 and 0.75 */
    expect(feed(rig, MOTECH_POINTER_PRESS, PRIMARY, 0.2, 0.55, 0), MOTECH_GESTURE_TURN, ID_STEPPER,
           -1);
    expect(feed(rig, MOTECH_POINTER_PRESS, PRIMARY, 0.4, 0.55, 0), MOTECH_GESTURE_TURN, ID_STEPPER,
           1);
    expect(feed(rig, MOTECH_POINTER_PRESS, PRIMARY, 0.65, 0.55, 0), MOTECH_GESTURE_TURN, ID_TAB,
           -1);
    expect(feed(rig, MOTECH_POINTER_PRESS, PRIMARY, 0.85, 0.55, 0), MOTECH_GESTURE_TURN, ID_TAB, 1);
    /* a release after a turn activates nothing */
    expect(feed(rig, MOTECH_POINTER_RELEASE, PRIMARY, 0.85, 0.55, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, MOTECH_POINTER_WHEEL, PRIMARY, 0.4, 0.55, 3), MOTECH_GESTURE_WHEEL_TURN,
           ID_STEPPER, 1);
    expect(feed(rig, MOTECH_POINTER_WHEEL, PRIMARY, 0.4, 0.55, -2), MOTECH_GESTURE_WHEEL_TURN,
           ID_STEPPER, -1);
    expect(feed(rig, MOTECH_POINTER_WHEEL, PRIMARY, 0.95, 0.95, 1), MOTECH_GESTURE_NONE, 0, 0);
}

static void check_serials(Rig *rig) {
    MoTechPointerGesture keep = {MOTECH_GESTURE_BACK, 7, 0.25f, 1};
    MoTechPointerEvent event = {
        rig->serial, MOTECH_POINTER_BACK, MOTECH_POINTER_PRIMARY, {0, 0}, 0};
    /* the last consumed serial and every older one is refused, once consumed never again */
    CHECK_EQ(motech_pointer_step(&rig->state, rig->boxes, BOX_COUNT, &event, &keep),
             MOTECH_ERR_EXISTS);
    event.serial = 1;
    CHECK_EQ(motech_pointer_step(&rig->state, rig->boxes, BOX_COUNT, &event, &keep),
             MOTECH_ERR_EXISTS);
    CHECK_EQ(keep.id, 7U);
    event.serial = 0;
    CHECK_EQ(motech_pointer_step(&rig->state, rig->boxes, BOX_COUNT, &event, &keep),
             MOTECH_ERR_INVALID);
    /* a gap is fine, the next greater serial is consumed once */
    event.serial = rig->serial + 40;
    CHECK_EQ(motech_pointer_step(&rig->state, rig->boxes, BOX_COUNT, &event, &keep), MOTECH_OK);
    CHECK_EQ(keep.kind, MOTECH_GESTURE_BACK);
    CHECK_EQ(motech_pointer_step(&rig->state, rig->boxes, BOX_COUNT, &event, &keep),
             MOTECH_ERR_EXISTS);
}

static void check_map(const Rig *rig) {
    MoTechPointerSurface s = rig->surface;
    MoTechPointerPoint out = {-5.0f, -6.0f};
    float tw = s.target_w;
    float th = s.target_h;
    for (unsigned n = 0; n < 3; n++) {
        double u = weird_fraction(n * 2 + 40);
        double v = weird_fraction(n * 2 + 41);
        MoTechPointerPoint win = {(float)((double)rig->fit.x + u * (double)rig->fit.w),
                                  (float)((double)rig->fit.y + v * (double)rig->fit.h)};
        CHECK_EQ(motech_pointer_map(s, win, &out), MOTECH_OK);
        CHECK_NEAR(out.x, u * (double)tw, 1e-3 * (double)tw);
        CHECK_NEAR(out.y, v * (double)th, 1e-3 * (double)th);
    }
    /* the bars of a letterbox are outside, and so is anything off the window */
    MoTechPointerPoint keep = {-5.0f, -6.0f};
    out = keep;
    float mid_x = rig->fit.x + rig->fit.w * 0.5f;
    float mid_y = rig->fit.y + rig->fit.h * 0.5f;
    if (rig->fit.x > 2.0f) {
        CHECK_EQ(motech_pointer_map(s, (MoTechPointerPoint){rig->fit.x * 0.5f, mid_y}, &out),
                 MOTECH_ERR_NOT_FOUND);
    }
    if (rig->fit.y > 2.0f) {
        CHECK_EQ(motech_pointer_map(s, (MoTechPointerPoint){mid_x, rig->fit.y * 0.5f}, &out),
                 MOTECH_ERR_NOT_FOUND);
    }
    CHECK_EQ(motech_pointer_map(s, (MoTechPointerPoint){s.window_w + 10.0f, mid_y}, &out),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_pointer_map(s, (MoTechPointerPoint){mid_x, -10.0f}, &out),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(out.x, keep.x);
    CHECK_EQ(out.y, keep.y);
}

/* The fitted corners map to the target corners exactly enough, for any bars or none. */
static void check_corners(const Rig *rig) {
    MoTechPointerSurface s = rig->surface;
    MoTechPointerPoint out = {0, 0};
    CHECK_EQ(motech_pointer_map(s, (MoTechPointerPoint){rig->fit.x, rig->fit.y}, &out), MOTECH_OK);
    CHECK_EQ(out.x, 0.0f);
    CHECK_EQ(out.y, 0.0f);
    MoTechPointerPoint far = {rig->fit.x + rig->fit.w, rig->fit.y + rig->fit.h};
    CHECK_EQ(motech_pointer_map(s, far, &out), MOTECH_OK);
    CHECK_NEAR(out.x, s.target_w, 1e-3 * (double)s.target_w);
    CHECK_NEAR(out.y, s.target_h, 1e-3 * (double)s.target_h);
}

static void check_target(float w, float h, float tw, float th) {
    Rig rig;
    rig_make(&rig, w, h, tw, th);
    check_map(&rig);
    check_corners(&rig);
    check_buttons(&rig);
    check_slider(&rig);
    check_turns(&rig);
    check_serials(&rig);
}

static void test_sweep(void) {
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        float w = (float)MATRIX_SIZES[i].width;
        float h = (float)MATRIX_SIZES[i].height;
        check_target(w, h, w, h);                       /* same aspect, no letterbox */
        check_target(w, h, WEIRD_MID_W, WEIRD_MID_H);   /* bars on one axis or none */
        check_target(w, h, WEIRD_TALL_W, WEIRD_TALL_H); /* bars on the other axis */
        check_target(w, h, WEIRD_MAX_W, WEIRD_MAX_H);   /* a target larger than the window */
    }
}

static void test_hit(void) {
    Rig rig;
    rig_make(&rig, WEIRD_MID_W, WEIRD_MID_H, WEIRD_MID_W, WEIRD_MID_H);
    size_t at = 99;
    CHECK_EQ(motech_pointer_hit(rig.boxes, BOX_COUNT, target_of(&rig, 0.28, 0.15), &at), MOTECH_OK);
    CHECK_EQ(at, (size_t)SLOT_TOP);
    CHECK_EQ(motech_pointer_hit(rig.boxes, BOX_COUNT, target_of(&rig, 0.15, 0.15), &at), MOTECH_OK);
    CHECK_EQ(at, (size_t)SLOT_BUTTON);
    /* the left and top edges are inside, the right and bottom edges are outside */
    MoTechPointerBox solo = rig.boxes[2];
    CHECK_EQ(motech_pointer_hit(&solo, 1, (MoTechPointerPoint){solo.rect.x, solo.rect.y}, &at),
             MOTECH_OK);
    CHECK_EQ(motech_pointer_hit(&solo, 1,
                                (MoTechPointerPoint){solo.rect.x + solo.rect.w, solo.rect.y}, &at),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_pointer_hit(&solo, 1,
                                (MoTechPointerPoint){solo.rect.x, solo.rect.y + solo.rect.h}, &at),
             MOTECH_ERR_NOT_FOUND);
    at = 99;
    CHECK_EQ(motech_pointer_hit(nullptr, 0, (MoTechPointerPoint){1, 1}, &at), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_pointer_hit(nullptr, 2, (MoTechPointerPoint){1, 1}, &at), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_hit(&solo, 1, (MoTechPointerPoint){1, 1}, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_hit(&solo, 1, (MoTechPointerPoint){(float)NAN, 1}, &at),
             MOTECH_ERR_INVALID);
    poke(&solo.kind, 0);
    CHECK_EQ(motech_pointer_hit(&solo, 1, (MoTechPointerPoint){1, 1}, &at), MOTECH_ERR_INVALID);
    CHECK_EQ(at, 99U);
}

static void test_map_refusals(void) {
    MoTechPointerPoint out = {3, 4};
    MoTechPointerSurface good = {1000, 800, 640, 480};
    MoTechPointerPoint mid = {500, 400};
    CHECK_EQ(motech_pointer_map(good, mid, &out), MOTECH_OK);
    CHECK_NEAR(out.x, 320.0, 1e-2);
    CHECK_NEAR(out.y, 240.0, 1e-2);
    out = (MoTechPointerPoint){3, 4};
    CHECK_EQ(motech_pointer_map(good, mid, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_map((MoTechPointerSurface){0, 800, 640, 480}, mid, &out),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_map((MoTechPointerSurface){1000, 800, 640, 0}, mid, &out),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_map((MoTechPointerSurface){1000, 800, (float)NAN, 480}, mid, &out),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_map(good, (MoTechPointerPoint){(float)INFINITY, 1}, &out),
             MOTECH_ERR_INVALID);
    CHECK_EQ(out.x, 3.0f);
    CHECK_EQ(out.y, 4.0f);
}

static void test_step_refusals(void) {
    Rig rig;
    rig_make(&rig, 1000, 800, 1000, 800);
    MoTechPointerGesture keep = {MOTECH_GESTURE_TURN, 5, 0.5f, 1};
    MoTechPointerEvent ev = {1, MOTECH_POINTER_MOVE, MOTECH_POINTER_PRIMARY, {1, 1}, 0};
    CHECK_EQ(motech_pointer_step(nullptr, rig.boxes, BOX_COUNT, &ev, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_step(&rig.state, nullptr, BOX_COUNT, &ev, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, nullptr, &keep),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &ev, nullptr),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_state_init(nullptr), MOTECH_ERR_INVALID);
    MoTechPointerEvent bad = ev;
    poke(&bad.kind, 0);
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &bad, &keep),
             MOTECH_ERR_INVALID);
    bad = ev;
    bad.kind = MOTECH_POINTER_WHEEL;
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &bad, &keep),
             MOTECH_ERR_INVALID);
    bad = ev;
    poke(&bad.button, (int)MOTECH_POINTER_MIDDLE + 1);
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &bad, &keep),
             MOTECH_ERR_INVALID);
    bad = ev;
    bad.point.x = (float)NAN;
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &bad, &keep),
             MOTECH_ERR_INVALID);
    CHECK_EQ(keep.id, 5U);
    /* a refused event never consumes its serial */
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &ev, &keep), MOTECH_OK);
}

static void test_slider_faults(void) {
    Rig rig;
    rig_make(&rig, 1000, 800, 1000, 800);
    MoTechPointerGesture g = {MOTECH_GESTURE_NONE, 0, 0, 0};
    MoTechPointerPoint on_slider = target_of(&rig, 0.3, 0.35);
    MoTechPointerBox saved = rig.boxes[1];
    rig.boxes[1].track = (MoTechViewportRect){0, 0, 0, 0};
    MoTechPointerEvent press = {1, MOTECH_POINTER_PRESS, MOTECH_POINTER_PRIMARY, on_slider, 0};
    /* a slider without a track fails fast and the serial stays free */
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &press, &g), MOTECH_ERR_INVALID);
    rig.boxes[1] = saved;
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &press, &g), MOTECH_OK);
    CHECK_EQ(g.kind, MOTECH_GESTURE_SET_LEVEL);
    /* the dragged slider leaves the list: the drag ends with a refusal, then moves hover again */
    MoTechPointerEvent move = {2, MOTECH_POINTER_MOVE, MOTECH_POINTER_PRIMARY, on_slider, 0};
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes + 2, BOX_COUNT - 2, &move, &g),
             MOTECH_ERR_NOT_FOUND);
    move.serial = 3;
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &move, &g), MOTECH_OK);
    CHECK_EQ(g.kind, MOTECH_GESTURE_HOVER);
}

/* Both fitted corners of a target far thinner than the window still count as inside. */
static void check_thin(float w, float h, float tw, float th) {
    MoTechPointerSurface s = {w, h, tw, th};
    MoTechViewportRect fit = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_fit(w, h, tw / th, &fit), MOTECH_OK);
    MoTechPointerPoint out = {0, 0};
    CHECK_EQ(motech_pointer_map(s, (MoTechPointerPoint){fit.x, fit.y}, &out), MOTECH_OK);
    CHECK_EQ(motech_pointer_map(s, (MoTechPointerPoint){fit.x + fit.w, fit.y + fit.h}, &out),
             MOTECH_OK);
    CHECK(out.x >= 0.0f && out.x <= tw && out.y >= 0.0f && out.y <= th);
    /* a whole unit into a bar is still outside */
    MoTechPointerPoint before = fit.x > fit.y ? (MoTechPointerPoint){fit.x - 1.0f, fit.y}
                                              : (MoTechPointerPoint){fit.x, fit.y - 1.0f};
    CHECK_EQ(motech_pointer_map(s, before, &out), MOTECH_ERR_NOT_FOUND);
}

static void test_thin_targets(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        for (int n = 500; n <= 4000; n += 7) {
            check_thin(w, h, 1.0f, (float)n);
            check_thin(w, h, (float)n, 1.0f);
        }
    }
    /* a fit too thin for a float to hold is refused, never mapped to a NAN point */
    MoTechPointerPoint out = {3, 4};
    MoTechPointerSurface flat = {100.0f, 1e-10f, FLT_MIN, 1.0f};
    CHECK_EQ(motech_pointer_map(flat, (MoTechPointerPoint){50.0f, 0.0f}, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(out.x, 3.0f);
    CHECK_EQ(out.y, 4.0f);
}

/* One second of a slider drag at a rate: every sample is consumed and the level only rises. */
static void check_drag_rate(float w, float h, int hz) {
    Rig rig;
    rig_make(&rig, w, h, w, h);
    constexpr MoTechPointerButton PRIMARY = MOTECH_POINTER_PRIMARY;
    /* press inside the track, whose left edge itself can round either way */
    MoTechPointerGesture g = feed(&rig, MOTECH_POINTER_PRESS, PRIMARY, 0.16, 0.35, 0);
    CHECK_EQ(g.kind, MOTECH_GESTURE_SET_LEVEL);
    float last = 0.0f;
    for (int i = 1; i <= hz; i++) {
        double t = (double)i / (double)hz;
        g = feed(&rig, MOTECH_POINTER_MOVE, PRIMARY, 0.15 + 0.3 * t, 0.35, 0);
        CHECK_EQ(g.kind, MOTECH_GESTURE_SET_LEVEL);
        CHECK(g.fraction >= last);
        CHECK_NEAR(g.fraction, t, 1e-3);
        last = g.fraction;
    }
    CHECK_EQ(rig.state.last_serial, (uint64_t)hz + 1U);
    CHECK(rig.state.dragging);
}

static void test_rates(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        check_drag_rate(w, h, (int)WEIRD_HZ_LOW);
        check_drag_rate(w, h, (int)WEIRD_HZ_HIGH);
    }
}

/* A refused event keeps a pending press, and its serial can be sent again. */
static void test_refusal_keeps_press(void) {
    Rig rig;
    rig_make(&rig, WEIRD_MID_W, WEIRD_MID_H, WEIRD_MID_W, WEIRD_MID_H);
    MoTechPointerGesture g = {MOTECH_GESTURE_NONE, 0, 0, 0};
    MoTechPointerEvent event = {1, MOTECH_POINTER_PRESS, MOTECH_POINTER_PRIMARY,
                                target_of(&rig, 0.15, 0.15), 0};
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &event, &g), MOTECH_OK);

    MoTechPointerBox broken[BOX_COUNT];
    memcpy(broken, rig.boxes, sizeof broken);
    broken[1].track = (MoTechViewportRect){0, 0, 0, 0};
    MoTechPointerEvent other = event;
    other.serial = 2;
    other.point = target_of(&rig, 0.3, 0.35);
    CHECK_EQ(motech_pointer_step(&rig.state, broken, BOX_COUNT, &other, &g), MOTECH_ERR_INVALID);

    poke(&broken[0].kind, 0);
    event.serial = 2;
    event.kind = MOTECH_POINTER_RELEASE;
    CHECK_EQ(motech_pointer_step(&rig.state, broken, BOX_COUNT, &event, &g), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &event, &g), MOTECH_OK);
    expect(g, MOTECH_GESTURE_ACTIVATE, ID_BUTTON, 0);
}

/* A point so far into a bar that its fraction overflows is outside, even when the rounding
 * allowance of so thin a fit overflows with it. */
static void test_overflowed_fraction(void) {
    MoTechPointerPoint out = {3, 4};
    MoTechPointerSurface wide = {FLT_MAX, 1e-8f, 1.0f, 1.0f};
    CHECK_EQ(motech_pointer_map(wide, (MoTechPointerPoint){0.0f, 5e-9f}, &out),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_pointer_map(wide, (MoTechPointerPoint){-FLT_MAX, 5e-9f}, &out),
             MOTECH_ERR_NOT_FOUND);
    MoTechPointerSurface tall = {1e-8f, FLT_MAX, 1.0f, 1.0f};
    CHECK_EQ(motech_pointer_map(tall, (MoTechPointerPoint){5e-9f, 0.0f}, &out),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(out.x, 3.0f);
    CHECK_EQ(out.y, 4.0f);
}

/* A box with a rectangle that is no number is never hit and never hides the box below it. */
static void test_non_finite_rect(void) {
    MoTechPointerBox boxes[2] = {
        {1, MOTECH_POINTER_BUTTON, {0, 0, 10, 10}, {0, 0, 0, 0}, true},
        {2, MOTECH_POINTER_BUTTON, {(float)NAN, 0, 10, 10}, {0, 0, 0, 0}, true}};
    size_t at = 99;
    CHECK_EQ(motech_pointer_hit(boxes, 2, (MoTechPointerPoint){5, 5}, &at), MOTECH_OK);
    CHECK_EQ(at, 0U);
    boxes[1].rect = (MoTechViewportRect){-(float)INFINITY, 0, (float)INFINITY, 10};
    CHECK_EQ(motech_pointer_hit(boxes, 2, (MoTechPointerPoint){5, 5}, &at), MOTECH_OK);
    CHECK_EQ(at, 0U);
}

/* A track and a point at opposite ends of the float range hold the level at an end, and a track
 * that is no number or has a negative size is refused. */
static void test_extreme_tracks(void) {
    static const float ENDS[] = {-FLT_MAX, FLT_MAX};
    for (size_t i = 0; i < 2; i++) {
        MoTechPointerBox box = {
            1, MOTECH_POINTER_SLIDER, {-FLT_MAX, 0, FLT_MAX, 10}, {-FLT_MAX, 0, FLT_MAX, 10}, true};
        MoTechPointerState state = {0};
        MoTechPointerGesture g = {MOTECH_GESTURE_NONE, 0, 0, 0};
        MoTechPointerEvent event = {
            1, MOTECH_POINTER_PRESS, MOTECH_POINTER_PRIMARY, {-1.0e38f, 5}, 0};
        CHECK_EQ(motech_pointer_step(&state, &box, 1, &event, &g), MOTECH_OK);
        CHECK_EQ(g.kind, MOTECH_GESTURE_SET_LEVEL);
        box.track.x = -ENDS[i];
        box.track.w = 1.0f;
        event =
            (MoTechPointerEvent){2, MOTECH_POINTER_MOVE, MOTECH_POINTER_PRIMARY, {ENDS[i], 5}, 0};
        CHECK_EQ(motech_pointer_step(&state, &box, 1, &event, &g), MOTECH_OK);
        CHECK_EQ(g.fraction, i == 0 ? 0.0f : 1.0f);
        event.serial = 3;
        box.track.w = -1.0f;
        CHECK_EQ(motech_pointer_step(&state, &box, 1, &event, &g), MOTECH_ERR_INVALID);
        box.track.w = (float)NAN;
        CHECK_EQ(motech_pointer_step(&state, &box, 1, &event, &g), MOTECH_ERR_INVALID);
        CHECK_EQ(state.last_serial, 2U);
    }
}

/* A press of another button cancels a pending primary press or drag, its release does not. */
static void check_other_button(Rig *rig, MoTechPointerButton other) {
    constexpr MoTechPointerEventKind PRESS = MOTECH_POINTER_PRESS;
    constexpr MoTechPointerEventKind RELEASE = MOTECH_POINTER_RELEASE;
    constexpr MoTechPointerEventKind MOVE = MOTECH_POINTER_MOVE;
    constexpr MoTechPointerButton PRIMARY = MOTECH_POINTER_PRIMARY;
    expect(feed(rig, PRESS, PRIMARY, 0.15, 0.15, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, RELEASE, other, 0.15, 0.15, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, RELEASE, PRIMARY, 0.15, 0.15, 0), MOTECH_GESTURE_ACTIVATE, ID_BUTTON, 0);

    expect(feed(rig, PRESS, PRIMARY, 0.15, 0.15, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, PRESS, other, 0.15, 0.15, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, RELEASE, other, 0.15, 0.15, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, RELEASE, PRIMARY, 0.15, 0.15, 0), MOTECH_GESTURE_NONE, 0, 0);

    expect(feed(rig, PRESS, PRIMARY, 0.3, 0.35, 0), MOTECH_GESTURE_SET_LEVEL, ID_SLIDER, 0);
    expect(feed(rig, RELEASE, other, 0.3, 0.35, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, MOVE, PRIMARY, 0.4, 0.35, 0), MOTECH_GESTURE_SET_LEVEL, ID_SLIDER, 0);
    /* even a press off every box ends the drag */
    expect(feed(rig, PRESS, other, 0.95, 0.95, 0), MOTECH_GESTURE_NONE, 0, 0);
    expect(feed(rig, MOVE, PRIMARY, 0.3, 0.35, 0), MOTECH_GESTURE_HOVER, ID_SLIDER, 0);
    expect(feed(rig, RELEASE, PRIMARY, 0.3, 0.35, 0), MOTECH_GESTURE_NONE, 0, 0);
}

static void test_other_buttons(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        Rig rig;
        rig_make(&rig, w, h, w, h);
        check_other_button(&rig, MOTECH_POINTER_SECONDARY);
        check_other_button(&rig, MOTECH_POINTER_MIDDLE);
    }
}

/* Two boxes with one id are refused, so a drag can never follow another box than the press. */
static void test_duplicate_ids(void) {
    Rig rig;
    rig_make(&rig, WEIRD_MID_W, WEIRD_MID_H, WEIRD_MID_W, WEIRD_MID_H);
    MoTechPointerGesture g = {MOTECH_GESTURE_NONE, 0, 0, 0};
    MoTechPointerEvent event = {1, MOTECH_POINTER_PRESS, MOTECH_POINTER_PRIMARY,
                                target_of(&rig, 0.3, 0.35), 0};
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &event, &g), MOTECH_OK);
    CHECK_EQ(g.kind, MOTECH_GESTURE_SET_LEVEL);

    /* the glass takes no focus, and still may not share an id with any other box */
    MoTechPointerBox twice[BOX_COUNT];
    memcpy(twice, rig.boxes, sizeof twice);
    twice[BOX_COUNT - 1].id = ID_SLIDER;
    size_t at = 99;
    CHECK_EQ(motech_pointer_hit(twice, BOX_COUNT, event.point, &at), MOTECH_ERR_INVALID);
    CHECK_EQ(at, 99U);
    static const MoTechPointerEventKind kinds[] = {MOTECH_POINTER_MOVE, MOTECH_POINTER_PRESS,
                                                   MOTECH_POINTER_RELEASE, MOTECH_POINTER_BACK};
    event.serial = 2;
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        event.kind = kinds[i];
        CHECK_EQ(motech_pointer_step(&rig.state, twice, BOX_COUNT, &event, &g), MOTECH_ERR_INVALID);
    }
    /* the drag survives the refusals */
    event.kind = MOTECH_POINTER_MOVE;
    CHECK_EQ(motech_pointer_step(&rig.state, rig.boxes, BOX_COUNT, &event, &g), MOTECH_OK);
    expect(g, MOTECH_GESTURE_SET_LEVEL, ID_SLIDER, 0);
}

int main(void) {
    test_begin();
    test_thin_targets();
    test_rates();
    test_refusal_keeps_press();
    test_other_buttons();
    test_sweep();
    test_hit();
    test_map_refusals();
    test_step_refusals();
    test_slider_faults();
    test_overflowed_fraction();
    test_non_finite_rect();
    test_extreme_tracks();
    test_duplicate_ids();
    return test_finish();
}
