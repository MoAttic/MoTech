#include "check.h"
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
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_TOP_LEFT, 50, 20, 5, 6), 105, 56, 50, 20);
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_TOP_RIGHT, 50, 20, 5, 6), 845, 56, 50, 20);
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_BOTTOM_LEFT, 50, 20, 5, 6), 105, 424, 50,
               20);
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_BOTTOM_RIGHT, 50, 20, 5, 6), 845, 424, 50,
               20);
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_CENTER, 100, 40, 0, 0), 450, 230, 100, 40);
    check_rect(motech_ui_anchor_rect(&l, MOTECH_ANCHOR_CENTER, 100, 40, 10, -10), 460, 220, 100,
               40);

    /* ultrawide 21:9 with a 16:9 center column: corners stay wide, the center stays narrow */
    float aspect = 16.0f / 9.0f;
    motech_ui_layout_compute(&l, 3440, 1440, 0, aspect);
    CHECK_NEAR(l.center.h, 1440, 1e-3);
    CHECK_NEAR(l.center.w, 1440 * aspect, 1e-2);
    CHECK_NEAR(l.center.x + l.center.w * 0.5f, 1720, 1e-2);
    MoTechRect tr = motech_ui_anchor_rect(&l, MOTECH_ANCHOR_TOP_RIGHT, 100, 50, 0, 0);
    CHECK_NEAR(tr.x + tr.w, 3440, 1e-3);
    MoTechRect c = motech_ui_anchor_rect(&l, MOTECH_ANCHOR_CENTER, 200, 100, 0, 0);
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

int main(void) {
    test_begin();
    test_nine_slice();
    test_layout();
    test_transitions();
    return test_finish();
}
