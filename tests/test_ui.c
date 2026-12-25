#include <float.h>

#include "check.h"
#include "matrix.h"
#include "motech/font.h"
#include "motech/ui.h"

static void check_rect(MoTechRect r, double x, double y, double w, double h) {
    CHECK_NEAR(r.x, x, 1e-4);
    CHECK_NEAR(r.y, y, 1e-4);
    CHECK_NEAR(r.w, w, 1e-4);
    CHECK_NEAR(r.h, h, 1e-4);
}

static void test_nine_slice(void) {
    MoTechRect out[9];
    MoTechRect dst = {10, 20, 100, 80};
    MoTechInsets in = {8, 6, 12, 4};
    motech_ui_nine_slice(dst, in, out);
    check_rect(out[0], 10, 20, 8, 6);
    check_rect(out[1], 18, 20, 80, 6);
    check_rect(out[2], 98, 20, 12, 6);
    check_rect(out[3], 10, 26, 8, 70);
    check_rect(out[4], 18, 26, 80, 70);
    check_rect(out[5], 98, 26, 12, 70);
    check_rect(out[6], 10, 96, 8, 4);
    check_rect(out[7], 18, 96, 80, 4);
    check_rect(out[8], 98, 96, 12, 4);

    /* the slices tile the destination exactly */
    double area = 0;
    for (int i = 0; i < 9; i++) {
        area += (double)out[i].w * (double)out[i].h;
    }
    CHECK_NEAR(area, 100.0 * 80.0, 1e-3);

    /* insets that do not fit shrink together, the center collapses */
    MoTechRect small = {0, 0, 10, 100};
    MoTechInsets wide = {10, 0, 10, 0};
    motech_ui_nine_slice(small, wide, out);
    check_rect(out[0], 0, 0, 5, 0);
    check_rect(out[4], 5, 0, 0, 100);
    check_rect(out[5], 5, 0, 5, 100);

    /* negative insets act as zero */
    MoTechInsets neg = {-5, -5, -5, -5};
    motech_ui_nine_slice(dst, neg, out);
    check_rect(out[4], 10, 20, 100, 80);

    /* a zero rect gives zero slices */
    MoTechRect zero = {5, 5, 0, 0};
    motech_ui_nine_slice(zero, in, out);
    for (int i = 0; i < 9; i++) {
        CHECK_NEAR(out[i].w, 0.0, 1e-6);
        CHECK_NEAR(out[i].h, 0.0, 1e-6);
    }
}

static void test_layout(void) {
    /* safe zone clamps to 0..15 percent */
    check_rect(motech_ui_safe_rect(1000, 500, 0), 0, 0, 1000, 500);
    check_rect(motech_ui_safe_rect(1000, 500, 10), 100, 50, 800, 400);
    check_rect(motech_ui_safe_rect(1000, 500, 15), 150, 75, 700, 350);
    check_rect(motech_ui_safe_rect(1000, 500, 40), 150, 75, 700, 350);
    check_rect(motech_ui_safe_rect(1000, 500, -3), 0, 0, 1000, 500);

    /* 16:9 screen without a center limit: all rects agree */
    MoTechUiLayout l;
    motech_ui_layout_compute(&l, 1920, 1080, 0, 0);
    check_rect(l.screen, 0, 0, 1920, 1080);
    check_rect(l.safe, 0, 0, 1920, 1080);
    check_rect(l.center, 0, 0, 1920, 1080);

    /* corners follow the safe zone with inward offsets */
    motech_ui_layout_compute(&l, 1000, 500, 10, 0);
    const MoTechUiBox corner = {50, 20, 5, 6};
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_TOP_LEFT, corner), 105, 56, 50, 20);
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_TOP_RIGHT, corner), 845, 56, 50, 20);
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_BOTTOM_LEFT, corner), 105, 424, 50, 20);
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_BOTTOM_RIGHT, corner), 845, 424, 50, 20);
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_CENTER, (MoTechUiBox){100, 40, 0, 0}), 450,
               230, 100, 40);
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_CENTER, (MoTechUiBox){100, 40, 10, -10}),
               460, 220, 100, 40);

    /* ultrawide 21:9 with a 16:9 center column: corners stay wide, the center stays narrow */
    float aspect = 16.0f / 9.0f;
    motech_ui_layout_compute(&l, 3440, 1440, 0, aspect);
    CHECK_NEAR(l.center.h, 1440, 1e-3);
    CHECK_NEAR(l.center.w, 1440 * aspect, 1e-2);
    CHECK_NEAR(l.center.x + l.center.w * 0.5f, 1720, 1e-2);
    MoTechRect tr =
        motech_ui_anchor_rect(&l, MOTECH_ANCHOR_TOP_RIGHT, (MoTechUiBox){100, 50, 0, 0});
    CHECK_NEAR(tr.x + tr.w, 3440, 1e-3);
    MoTechRect c = motech_ui_anchor_rect(&l, MOTECH_ANCHOR_CENTER, (MoTechUiBox){200, 100, 0, 0});
    CHECK_NEAR(c.x + c.w * 0.5f, 1720, 1e-2);

    /* a narrow screen is not widened by the limit */
    motech_ui_layout_compute(&l, 800, 800, 0, aspect);
    check_rect(l.center, 0, 0, 800, 800);

    /* safe zone applies to the center column too */
    motech_ui_layout_compute(&l, 3440, 1440, 10, aspect);
    CHECK_NEAR(l.center.h, 1152, 1e-2);
    CHECK_NEAR(l.center.w, 1152 * aspect, 1e-2);
    CHECK_NEAR(l.center.x + l.center.w * 0.5f, 1720, 1e-2);
}

static void test_transitions(void) {
    /* linear approach */
    CHECK_NEAR(motech_ui_approach(0, 10, 5, 1.0), 5.0, 1e-6);
    CHECK_NEAR(motech_ui_approach(0, 10, 5, 3.0), 10.0, 1e-6); /* no overshoot */
    CHECK_NEAR(motech_ui_approach(10, 0, 4, 1.0), 6.0, 1e-6);
    CHECK_NEAR(motech_ui_approach(3, 3, 4, 1.0), 3.0, 1e-6);
    CHECK_NEAR(motech_ui_approach(0, 10, 5, 0.0), 0.0, 1e-6);
    CHECK_NEAR(motech_ui_approach(0, 10, 5, -1.0), 0.0, 1e-6);
    CHECK_NEAR(motech_ui_approach(0, 10, 0, 1.0), 0.0, 1e-6);
    CHECK_NEAR(motech_ui_approach(0, 10, 5, (double)INFINITY), 10.0, 1e-6);
    CHECK_NEAR(motech_ui_approach(0, 10, 5, (double)NAN), 0.0, 1e-6);

    /* the result does not depend on how dt is split */
    float one = motech_ui_approach(0, 100, 10, 2.0);
    float many = 0;
    for (int i = 0; i < 2000; i++) {
        many = motech_ui_approach(many, 100, 10, 0.001);
    }
    CHECK_NEAR(one, many, 1e-2);

    /* exponential smoothing composes exactly */
    float whole = motech_ui_smooth(0, 1, 6, 0.5);
    float halves = motech_ui_smooth(motech_ui_smooth(0, 1, 6, 0.25), 1, 6, 0.25);
    CHECK_NEAR(whole, halves, 1e-6);
    float fine = 0;
    for (int i = 0; i < 5000; i++) {
        fine = motech_ui_smooth(fine, 1, 6, 0.0001);
    }
    CHECK_NEAR(whole, fine, 1e-3);
    CHECK_NEAR(motech_ui_smooth(0, 1, 6, 0.0), 0.0, 1e-9);
    CHECK_NEAR(motech_ui_smooth(0, 1, 6, -2.0), 0.0, 1e-9);
    CHECK_NEAR(motech_ui_smooth(0, 1, 6, (double)INFINITY), 1.0, 1e-9);
    CHECK_NEAR(motech_ui_smooth(0, 1, 0, 5.0), 0.0, 1e-9);
    CHECK_NEAR(motech_ui_smooth(0, 1, 6, 1e-12), 0.0, 1e-9);
    CHECK(motech_ui_smooth(0, 1, 6, 0.1) < 1.0f);

    /* timed transition */
    MoTechUiTransition t;
    motech_ui_transition_start(&t, 10, 20, 2.0f);
    CHECK(!motech_ui_transition_done(&t));
    CHECK_NEAR(motech_ui_transition_value(&t), 10.0, 1e-6);
    motech_ui_transition_advance(&t, 1.0);
    CHECK_NEAR(motech_ui_transition_value(&t), 15.0, 1e-5); /* smoothstep midpoint */
    motech_ui_transition_advance(&t, 0.0);
    motech_ui_transition_advance(&t, -5.0);
    CHECK_NEAR(motech_ui_transition_value(&t), 15.0, 1e-5);
    motech_ui_transition_advance(&t, 0.5);
    float v = motech_ui_transition_value(&t);
    CHECK(v > 15.0f && v < 20.0f);
    motech_ui_transition_advance(&t, (double)INFINITY);
    CHECK(motech_ui_transition_done(&t));
    CHECK_NEAR(motech_ui_transition_value(&t), 20.0, 1e-6);
    motech_ui_transition_advance(&t, 1.0);
    CHECK_NEAR(motech_ui_transition_value(&t), 20.0, 1e-6);

    /* zero duration finishes at once */
    motech_ui_transition_start(&t, 1, 2, 0);
    CHECK(motech_ui_transition_done(&t));
    CHECK_NEAR(motech_ui_transition_value(&t), 2.0, 1e-6);

    /* the same total time gives the same value at any step rate */
    MoTechUiTransition a, b;
    motech_ui_transition_start(&a, 0, 1, 1.0f);
    motech_ui_transition_start(&b, 0, 1, 1.0f);
    motech_ui_transition_advance(&a, 0.4);
    for (int i = 0; i < 400; i++) {
        motech_ui_transition_advance(&b, 0.001);
    }
    CHECK_NEAR(motech_ui_transition_value(&a), motech_ui_transition_value(&b), 1e-3);
}

static void check_rect_rel(MoTechRect r, double x, double y, double w, double h) {
    CHECK_REL(r.x, x, 3e-5);
    CHECK_REL(r.y, y, 3e-5);
    CHECK_REL(r.w, w, 3e-5);
    CHECK_REL(r.h, h, 3e-5);
}

static void check_weird_layout(float w, float h) {
    for (unsigned n = 0; n < 3; n++) {
        double percent = weird_fraction(n + 9) * wd(MOTECH_UI_MAX_SAFE_PERCENT);
        double p = percent / 100.0;
        double limit = weird_fraction(n + 31) * 3.0 + 0.2; /* a center aspect cap, 0.2 to 3.2 */
        double dw = wd(w);
        double dh = wd(h);
        MoTechUiLayout l;
        motech_ui_layout_compute(&l, w, h, (float)percent, (float)limit);
        check_rect_rel(l.screen, 0, 0, dw, dh);
        check_rect_rel(l.safe, dw * p, dh * p, dw * (1.0 - 2.0 * p), dh * (1.0 - 2.0 * p));
        /* the center is never wider than the cap and stays centered inside the safe rect */
        double safe_h = dh * (1.0 - 2.0 * p);
        double safe_w = dw * (1.0 - 2.0 * p);
        double want_w = safe_w > safe_h * limit ? safe_h * limit : safe_w;
        CHECK_REL(l.center.w, want_w, 5e-5);
        CHECK_REL(wd(l.center.x) + wd(l.center.w) * 0.5, dw * 0.5, 5e-5);
        CHECK_REL(l.center.h, safe_h, 5e-5);

        /* every anchor keeps a box of an arbitrary size inside the safe rect */
        float bw = (float)(weird_fraction(n + 61) * wd(l.safe.w) * 0.5);
        float bh = (float)(weird_fraction(n + 71) * wd(l.safe.h) * 0.5);
        const MoTechUiBox box = {bw, bh, 0, 0};
        MoTechRect tl = motech_ui_anchor_rect(&l, MOTECH_ANCHOR_TOP_LEFT, box);
        MoTechRect br = motech_ui_anchor_rect(&l, MOTECH_ANCHOR_BOTTOM_RIGHT, box);
        MoTechRect c = motech_ui_anchor_rect(&l, MOTECH_ANCHOR_CENTER, box);
        CHECK_REL(tl.x, l.safe.x, 3e-5);
        CHECK_REL(wd(br.x) + wd(br.w), wd(l.safe.x) + wd(l.safe.w), 3e-5);
        CHECK_REL(wd(br.y) + wd(br.h), wd(l.safe.y) + wd(l.safe.h), 3e-5);
        CHECK_REL(wd(c.x) + wd(c.w) * 0.5, wd(l.center.x) + wd(l.center.w) * 0.5, 3e-5);
        CHECK_REL(wd(c.y) + wd(c.h) * 0.5, wd(l.center.y) + wd(l.center.h) * 0.5, 3e-5);
    }

    /* a nine slice of the whole surface tiles it, whatever the insets */
    MoTechRect out[9];
    double dw = wd(w);
    double dh = wd(h);
    MoTechInsets in = {(float)(weird_fraction(5) * dw * 0.3), (float)(weird_fraction(6) * dh * 0.3),
                       (float)(weird_fraction(7) * dw * 0.3),
                       (float)(weird_fraction(8) * dh * 0.3)};
    motech_ui_nine_slice((MoTechRect){0, 0, w, h}, in, out);
    double area = 0.0;
    for (int i = 0; i < 9; i++) {
        CHECK(out[i].w >= 0.0f && out[i].h >= 0.0f);
        area += wd(out[i].w) * wd(out[i].h);
    }
    CHECK_REL(area, dw * dh, 1e-5 * 4.0);
    CHECK_REL(out[0].w, in.left, 3e-5);
    CHECK_REL(out[8].h, in.bottom, 3e-5);
}

static void test_weird_layout(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES + 9; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        check_weird_layout(w, h);
    }
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        check_weird_layout((float)MATRIX_SIZES[i].width, (float)MATRIX_SIZES[i].height);
    }
    /* insets bigger than the largest surface shrink together without overflow */
    MoTechRect out[9];
    motech_ui_nine_slice((MoTechRect){0, 0, WEIRD_MAX_W, WEIRD_MAX_H},
                         (MoTechInsets){1.0e9f, 1.0e9f, 1.0e9f, 1.0e9f}, out);
    check_rect_rel(out[0], 0, 0, 0.5 * wd(WEIRD_MAX_W), 0.5 * wd(WEIRD_MAX_H));
    CHECK_NEAR(out[4].w, 0.0, 1e-2);
    CHECK_NEAR(out[4].h, 0.0, 1e-2);
}

static void test_weird_timing(void) {
    /* every refresh rate reaches the same value after the same time: 984 Hz, 37 Hz and a mix */
    for (size_t pair = 0; pair < MATRIX_RATE_COUNT; pair++) {
        double hz = (double)MATRIX_RATES[pair];
        double dt = 1.0 / hz;
        double rounded = round(hz * 0.75);
        uint64_t steps = (uint64_t)rounded;
        double total = (double)steps * dt; /* 0.75 seconds, up to the rate's own rounding */
        float ap = 0.0f;
        float sm = 0.0f;
        MoTechUiTransition tr;
        motech_ui_transition_start(&tr, 0.0f, WEIRD_MAX_W, 0.75f);
        for (uint64_t s = 0; s < steps; s++) {
            ap = motech_ui_approach(ap, WEIRD_MAX_W, WEIRD_MAX_H, dt);
            sm = motech_ui_smooth(sm, WEIRD_MAX_W, 6.0f, dt);
            motech_ui_transition_advance(&tr, dt);
        }
        double want_ap = fmin(wd(WEIRD_MAX_W), wd(WEIRD_MAX_H) * total);
        double want_sm = wd(WEIRD_MAX_W) * (1.0 - exp(-6.0 * total));
        CHECK_REL(ap, want_ap, 1e-4);
        CHECK_REL(sm, want_sm, 1e-4);
        double x = fmin(1.0, total / 0.75);
        CHECK_REL(motech_ui_transition_value(&tr), wd(WEIRD_MAX_W) * x * x * (3.0 - 2.0 * x), 1e-3);
        /* the transition reaches its end exactly, even if dt does not divide the duration */
        motech_ui_transition_advance(&tr, 0.75);
        CHECK(motech_ui_transition_done(&tr));
        CHECK_EQ(motech_ui_transition_value(&tr), WEIRD_MAX_W);
    }
}

static void check_slices_sane(const MoTechRect out[9]) {
    for (int i = 0; i < 9; i++) {
        CHECK(isfinite(out[i].x) && isfinite(out[i].y));
        CHECK(isfinite(out[i].w) && isfinite(out[i].h));
        CHECK(out[i].w >= 0.0f && out[i].h >= 0.0f);
    }
}

static void test_adversarial_slices(void) {
    static const MoTechInsets hostile[] = {{INFINITY, INFINITY, INFINITY, INFINITY},
                                           {FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX},
                                           {INFINITY, 8, 8, INFINITY},
                                           {NAN, -INFINITY, NAN, -1}};
    MoTechRect out[9];
    for (unsigned i = 0; i < WEIRD_SURFACES; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        for (size_t k = 0; k < sizeof hostile / sizeof hostile[0]; k++) {
            motech_ui_nine_slice((MoTechRect){0, 0, w, h}, hostile[k], out);
            check_slices_sane(out);
        }
        /* two insets that add up past a float still take half each */
        motech_ui_nine_slice((MoTechRect){0, 0, w, h}, hostile[1], out);
        check_rect_rel(out[0], 0, 0, wd(w) * 0.5, wd(h) * 0.5);
        /* an infinite inset takes the room that a finite one leaves */
        motech_ui_nine_slice((MoTechRect){0, 0, w, h}, hostile[2], out);
        CHECK_REL(out[0].w, w, 3e-5);
        CHECK_REL(out[8].h, h, 3e-5);
    }
    /* rounding of the shrunk insets never gives a negative center */
    for (unsigned n = 0; n < 200; n++) {
        float x = (float)(weird_fraction(n + 101) * 5000.0);
        float side = (float)(weird_fraction(n + 401) * wd(WEIRD_MAX_W));
        float a = (float)(weird_fraction(n + 701) * wd(WEIRD_MAX_W));
        float b = (float)(weird_fraction(n + 1001) * wd(WEIRD_MAX_W));
        motech_ui_nine_slice((MoTechRect){x, x, side, side}, (MoTechInsets){a, a, b, b}, out);
        check_slices_sane(out);
    }
    static const float sides[] = {INFINITY, -INFINITY, NAN, -WEIRD_MAX_W};
    for (size_t i = 0; i < sizeof sides / sizeof sides[0]; i++) {
        motech_ui_nine_slice((MoTechRect){0, 0, sides[i], sides[i]}, (MoTechInsets){1, 1, 1, 1},
                             out);
        check_slices_sane(out);
    }
}

static void test_adversarial_layout(void) {
    check_rect(motech_ui_safe_rect(1337, 777, NAN), 0, 0, 1337, 777);
    check_rect(motech_ui_safe_rect(NAN, -419, 10), 0, 0, 0, 0);
    MoTechRect r = motech_ui_safe_rect(INFINITY, INFINITY, 0);
    CHECK(r.x == 0.0f && r.y == 0.0f && r.w == FLT_MAX && r.h == FLT_MAX);

    MoTechUiLayout l;
    motech_ui_layout_compute(&l, INFINITY, WEIRD_TALL_H, NAN, INFINITY);
    CHECK(isfinite(l.screen.w) && isfinite(l.safe.w));
    CHECK(isfinite(l.center.x) && isfinite(l.center.w));
    motech_ui_layout_compute(&l, WEIRD_MID_W, WEIRD_MID_H, 0, NAN);
    check_rect(l.center, 0, 0, 1337, 777);
}

static void test_adversarial_timing(void) {
    static const int rates[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH};
    for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
        double dt = 1.0 / (double)rates[i];
        CHECK_EQ(motech_ui_approach(7, NAN, 5, dt), 7.0f);
        CHECK_EQ(motech_ui_smooth(7, NAN, 5, dt), 7.0f);
        CHECK_EQ(motech_ui_approach(7, 9, NAN, dt), 7.0f);
        CHECK_EQ(motech_ui_smooth(7, 9, NAN, dt), 7.0f);
        CHECK_EQ(motech_ui_smooth(INFINITY, 9, 5, dt), INFINITY);
        CHECK_EQ(motech_ui_smooth(INFINITY, INFINITY, 5, dt), INFINITY);
        CHECK_EQ(motech_ui_smooth(0, INFINITY, 5, dt), INFINITY);
        float wide = motech_ui_smooth(-FLT_MAX, FLT_MAX, 6, dt);
        CHECK(isfinite(wide) && wide > -FLT_MAX);
    }
    CHECK_EQ(motech_ui_smooth(INFINITY, 9, 5, (double)INFINITY), 9.0f);
    CHECK_EQ(motech_ui_smooth(-INFINITY, 9, INFINITY, 1.0), 9.0f);
    CHECK_EQ(motech_ui_smooth(3, INFINITY, FLT_MIN, DBL_MIN), 3.0f);

    /* a way longer than the largest float stays finite from the start to the end */
    MoTechUiTransition t;
    motech_ui_transition_start(&t, -FLT_MAX, FLT_MAX, 1.0f);
    CHECK_EQ(motech_ui_transition_value(&t), -FLT_MAX);
    motech_ui_transition_advance(&t, 0.5);
    CHECK_NEAR(motech_ui_transition_value(&t), 0.0, 1e-9);
    motech_ui_transition_advance(&t, (double)NAN);
    CHECK_NEAR(motech_ui_transition_value(&t), 0.0, 1e-9);
    motech_ui_transition_start(&t, 1, 2, NAN);
    CHECK(motech_ui_transition_done(&t));
    CHECK_EQ(motech_ui_transition_value(&t), 2.0f);
}

/* An origin that is no number, or a far edge past a float, never leaks into a slice. */
static void test_hostile_origins(void) {
    static const float origins[] = {NAN, INFINITY, -INFINITY, FLT_MAX, -FLT_MAX};
    static const float sides[] = {0.0f, WEIRD_MAX_W, FLT_MAX};
    MoTechInsets in = {8, 6, 12, 4};
    MoTechRect out[9];
    for (size_t i = 0; i < sizeof origins / sizeof origins[0]; i++) {
        for (size_t k = 0; k < sizeof sides / sizeof sides[0]; k++) {
            MoTechRect dst = {origins[i], origins[i], sides[k], sides[k]};
            motech_ui_nine_slice(dst, in, out);
            check_slices_sane(out);
            motech_ui_nine_slice(dst, (MoTechInsets){0, 0, 0, 0}, out);
            check_slices_sane(out);
        }
    }
    /* a non finite origin counts as 0 */
    motech_ui_nine_slice((MoTechRect){NAN, -INFINITY, WEIRD_TALL_W, WEIRD_TALL_H}, in, out);
    check_rect(out[0], 0, 0, 8, 6);
    check_rect_rel(out[8], wd(WEIRD_TALL_W) - 12.0, wd(WEIRD_TALL_H) - 4.0, 12, 4);
}

/* An infinite endpoint never reads as no number part way through a transition. */
static void test_infinite_transition(void) {
    static const float ends[][2] = {{INFINITY, 0},         {-INFINITY, 0}, {INFINITY, INFINITY},
                                    {INFINITY, -INFINITY}, {0, INFINITY},  {0, -INFINITY}};
    static const int rates[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH};
    for (size_t i = 0; i < sizeof ends / sizeof ends[0]; i++) {
        for (size_t k = 0; k < sizeof rates / sizeof rates[0]; k++) {
            MoTechUiTransition t;
            motech_ui_transition_start(&t, ends[i][0], ends[i][1], 1.0f);
            motech_ui_transition_advance(&t, 1.0 / (double)rates[k]);
            CHECK_EQ(motech_ui_transition_value(&t), isinf(ends[i][0]) ? ends[i][0] : ends[i][1]);
            motech_ui_transition_advance(&t, 1.0);
            CHECK_EQ(motech_ui_transition_value(&t), ends[i][1]);
        }
    }
}

/* Ten hours pass 32768 seconds, where a float elapsed time stops moving at 984 Hz and drifts at
 * 37 Hz. One long step reaches that range, since every frame of it would pass the test budget. */
static void test_long_transition(void) {
    constexpr int LONG_SECONDS = 36000;
    constexpr int LATE_SECONDS = 33000;
    constexpr int FRAMED_SECONDS = 60;
    static const int rates[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH};
    for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
        const double dt = 1.0 / (double)rates[i];
        const int frames = FRAMED_SECONDS * rates[i];
        MoTechUiTransition t;
        motech_ui_transition_start(&t, 0.0f, 1.0f, (float)LONG_SECONDS);
        motech_ui_transition_advance(&t, (double)LATE_SECONDS);
        for (int f = 0; f < frames; f++) {
            motech_ui_transition_advance(&t, dt);
        }
        const double x = (double)(LATE_SECONDS + FRAMED_SECONDS) / (double)LONG_SECONDS;
        CHECK_NEAR(motech_ui_transition_value(&t), x * x * (3.0 - 2.0 * x), 1e-6);

        /* the last minute in frames ends on time, within one frame of rounding */
        motech_ui_transition_advance(&t,
                                     (double)(LONG_SECONDS - LATE_SECONDS - 2 * FRAMED_SECONDS));
        for (int f = 1; f < frames; f++) {
            motech_ui_transition_advance(&t, dt);
        }
        CHECK(!motech_ui_transition_done(&t));
        motech_ui_transition_advance(&t, dt);
        motech_ui_transition_advance(&t, dt);
        CHECK(motech_ui_transition_done(&t));
        CHECK_EQ(motech_ui_transition_value(&t), 1.0f);
    }
}

/* A transition that never ends stays at its start, even on the way to infinity. */
static void test_endless_transition(void) {
    static const int rates[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH};
    for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
        const double dt = 1.0 / (double)rates[i];
        MoTechUiTransition t;
        motech_ui_transition_start(&t, 3.0f, INFINITY, INFINITY);
        motech_ui_transition_advance(&t, dt);
        CHECK(!motech_ui_transition_done(&t));
        CHECK_EQ(motech_ui_transition_value(&t), 3.0f);
        /* a first step too small to ease reads as the start too */
        motech_ui_transition_start(&t, 3.0f, INFINITY, 1.0f);
        motech_ui_transition_advance(&t, DBL_MIN);
        CHECK_EQ(motech_ui_transition_value(&t), 3.0f);
    }
}

/* The right and bottom corners take their offsets inward on any surface. */
static void test_anchor_offsets(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        MoTechUiLayout l;
        motech_ui_layout_compute(&l, w, h, 0, 0);
        float bw = w * 0.25f;
        float bh = h * 0.25f;
        float ox = w * 0.125f;
        float oy = h * 0.125f;
        const MoTechUiBox box = {bw, bh, ox, oy};
        check_rect_rel(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_TOP_RIGHT, box), wd(w) * 0.625,
                       wd(h) * 0.125, wd(bw), wd(bh));
        check_rect_rel(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_BOTTOM_LEFT, box), wd(w) * 0.125,
                       wd(h) * 0.625, wd(bw), wd(bh));
    }
}

/* The font shares the module, so its refusals and its largest size are checked here too. */
static void test_adversarial_font(void) {
    float out = 3.0f;
    size_t count = 0;
    CHECK(isfinite(motech_font_sdf_range(FLT_MAX)));
    CHECK_REL(motech_font_sdf_range(WEIRD_MAX_H), wd(WEIRD_MAX_H) * MOTECH_FONT_SDF_SPREAD / 20.0,
              1e-6);
    CHECK_EQ(motech_font_sdf_range(NAN), 0.0f);
    CHECK_EQ(motech_font_sdf_range(INFINITY), 0.0f);
    CHECK_EQ(motech_font_glyph('a', nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_font_measure(nullptr, 12, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_font_measure("a", 12, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_font_measure("a", NAN, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_font_kerning('A', 'V', INFINITY, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_font_kerning(UINT32_MAX, 'V', 12, &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_font_layout("a", (MoTechFontPen){12, 0, 0}, nullptr, 1, &count),
             MOTECH_ERR_INVALID);
    CHECK_EQ(out, 3.0f);
}

/* A step under half a float step still moves, so a far value arrives at both rates. */
static void test_far_arrival(void) {
    static const int rates[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH};
    for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
        double dt = 1.0 / (double)rates[i];
        float eased = 0.0f;
        float slow = 20000.0f;
        for (int s = 0; s < rates[i] * 10; s++) {
            eased = motech_ui_smooth(eased, 20000.0f, 6.0f, dt);
            slow = motech_ui_approach(slow, 20001.0f, 0.5f, dt);
        }
        CHECK_EQ(eased, 20000.0f);
        CHECK_EQ(slow, 20001.0f);
    }
}

/* An infinite step arrives from any start, a NaN or infinite one too, at every odd rate. */
static void test_endless_step_arrives(void) {
    static const float starts[] = {NAN, INFINITY, -INFINITY, -FLT_MAX, FLT_TRUE_MIN};
    static const float rates[] = {FLT_TRUE_MIN, 1.0f, 37.0f, 984.0f, INFINITY};
    for (size_t s = 0; s < sizeof starts / sizeof starts[0]; s++) {
        for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
            CHECK_EQ(motech_ui_approach(starts[s], 2.0f, rates[r], (double)INFINITY), 2.0f);
            CHECK_EQ(motech_ui_smooth(starts[s], 2.0f, rates[r], (double)INFINITY), 2.0f);
        }
        CHECK_EQ(motech_ui_approach(starts[s], 2.0f, INFINITY, 1.0 / 984.0), 2.0f);
    }
    /* without an infinite step a NaN has no way to the target and stays */
    CHECK(isnan(motech_ui_approach(NAN, 2.0f, 37.0f, 1.0 / 37.0)));
    CHECK_EQ(motech_ui_approach(1.0f, NAN, INFINITY, (double)INFINITY), 1.0f);
}

int main(void) {
    test_begin();
    test_endless_step_arrives();
    test_far_arrival();
    test_adversarial_slices();
    test_hostile_origins();
    test_infinite_transition();
    test_long_transition();
    test_endless_transition();
    test_anchor_offsets();
    test_adversarial_layout();
    test_adversarial_timing();
    test_adversarial_font();
    test_weird_layout();
    test_weird_timing();
    test_nine_slice();
    test_layout();
    test_transitions();
    return test_finish();
}
