#include "check.h"
#include "motech/viewport.h"

static void check_rect(MoTechViewportRect r, double x, double y, double w, double h) {
    CHECK_NEAR(r.x, x, 1e-3);
    CHECK_NEAR(r.y, y, 1e-3);
    CHECK_NEAR(r.w, w, 1e-3);
    CHECK_NEAR(r.h, h, 1e-3);
}

static void test_aspect(void) {
    float out = 0.0f;
    CHECK_EQ(motech_viewport_aspect(400, 300, &out), MOTECH_OK);
    CHECK_NEAR(out, 4.0 / 3.0, 1e-5);
    CHECK_EQ(motech_viewport_aspect(900, 1600, &out), MOTECH_OK);
    CHECK_NEAR(out, 9.0 / 16.0, 1e-5);
    out = 5.0f;
    CHECK_EQ(motech_viewport_aspect(0, 300, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_aspect(400, -1, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_aspect((float)INFINITY, 300, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_aspect(400, 300, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(out, 5.0f);

    CHECK_EQ(motech_viewport_width_for(900, 16.0f / 9.0f, &out), MOTECH_OK);
    CHECK_NEAR(out, 1600.0, 1e-2);
    CHECK_EQ(motech_viewport_height_for(2100, 21.0f / 9.0f, &out), MOTECH_OK);
    CHECK_NEAR(out, 900.0, 1e-2);
    CHECK_EQ(motech_viewport_width_for(900, 0, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_height_for(-5, 1.5f, &out), MOTECH_ERR_INVALID);

    MoTechViewportOrientation o = MOTECH_VIEWPORT_SQUARE;
    CHECK_EQ(motech_viewport_orientation(400, 300, &o), MOTECH_OK);
    CHECK_EQ(o, MOTECH_VIEWPORT_LANDSCAPE);
    CHECK_EQ(motech_viewport_orientation(300, 400, &o), MOTECH_OK);
    CHECK_EQ(o, MOTECH_VIEWPORT_PORTRAIT);
    CHECK_EQ(motech_viewport_orientation(300, 300, &o), MOTECH_OK);
    CHECK_EQ(o, MOTECH_VIEWPORT_SQUARE);
    CHECK_EQ(motech_viewport_orientation(0, 300, &o), MOTECH_ERR_INVALID);

    CHECK_EQ(motech_viewport_unit(2100, 900, &out), MOTECH_OK);
    CHECK_EQ(out, 900.0f);
    CHECK_EQ(motech_viewport_unit(900, 1600, &out), MOTECH_OK);
    CHECK_EQ(out, 900.0f);
}

static void test_fit(void) {
    MoTechViewportRect r = {0, 0, 0, 0};
    /* wide surface: pillarbox */
    CHECK_EQ(motech_viewport_fit(2100, 900, 16.0f / 9.0f, &r), MOTECH_OK);
    check_rect(r, 250, 0, 1600, 900);
    /* narrow surface: letterbox */
    CHECK_EQ(motech_viewport_fit(400, 300, 16.0f / 9.0f, &r), MOTECH_OK);
    check_rect(r, 0, 37.5, 400, 225);
    /* portrait surface */
    CHECK_EQ(motech_viewport_fit(900, 1600, 16.0f / 9.0f, &r), MOTECH_OK);
    check_rect(r, 0, 546.875, 900, 506.25);
    /* the same aspect fills the surface */
    CHECK_EQ(motech_viewport_fit(1600, 900, 16.0f / 9.0f, &r), MOTECH_OK);
    check_rect(r, 0, 0, 1600, 900);
    /* refusals leave the output alone */
    MoTechViewportRect keep = {1, 2, 3, 4};
    CHECK_EQ(motech_viewport_fit(0, 900, 1.0f, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_fit(900, 900, 0.0f, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_fit(900, 900, (float)NAN, &keep), MOTECH_ERR_INVALID);
    check_rect(keep, 1, 2, 3, 4);
}

static void test_normalized(void) {
    MoTechViewportRect px = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_resolve(2000, 1000, (MoTechNormRect){0.1f, 0.2f, 0.5f, 0.25f}, &px),
             MOTECH_OK);
    check_rect(px, 200, 200, 1000, 250);
    MoTechNormRect n = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_normalize(2000, 1000, px, &n), MOTECH_OK);
    CHECK_NEAR(n.x, 0.1, 1e-5);
    CHECK_NEAR(n.h, 0.25, 1e-5);
    /* the same normalized rect adapts to a portrait surface */
    CHECK_EQ(motech_viewport_resolve(900, 1600, (MoTechNormRect){0.1f, 0.2f, 0.5f, 0.25f}, &px),
             MOTECH_OK);
    check_rect(px, 90, 320, 450, 400);
    /* out of range or negative rects are refused */
    CHECK_EQ(motech_viewport_resolve(2000, 1000, (MoTechNormRect){0.6f, 0, 0.6f, 1}, &px),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_resolve(2000, 1000, (MoTechNormRect){-0.1f, 0, 0.5f, 1}, &px),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_resolve(2000, 1000, (MoTechNormRect){0, 0, -1, 1}, &px),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_normalize(2000, 1000, (MoTechViewportRect){0, 0, 2500, 10}, &n),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_normalize(0, 1000, px, &n), MOTECH_ERR_INVALID);
}

static void test_safe(void) {
    MoTechNormInsets ins = {0, 0, 0, 0};
    MoTechViewportRect r = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_safe_insets(5.0f, &ins), MOTECH_OK);
    CHECK_NEAR(ins.left, 0.05, 1e-6);
    CHECK_NEAR(ins.bottom, 0.05, 1e-6);
    CHECK_EQ(motech_viewport_inset(2000, 1000, ins, &r), MOTECH_OK);
    check_rect(r, 100, 50, 1800, 900);
    CHECK_EQ(motech_viewport_safe_insets(0.0f, &ins), MOTECH_OK);
    CHECK_EQ(motech_viewport_inset(2000, 1000, ins, &r), MOTECH_OK);
    check_rect(r, 0, 0, 2000, 1000);
    CHECK_EQ(motech_viewport_safe_insets(MOTECH_VIEWPORT_MAX_SAFE_PERCENT, &ins), MOTECH_OK);
    /* no silent clamp */
    CHECK_EQ(motech_viewport_safe_insets(MOTECH_VIEWPORT_MAX_SAFE_PERCENT + 1.0f, &ins),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_safe_insets(-0.5f, &ins), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_safe_insets((float)NAN, &ins), MOTECH_ERR_INVALID);
    /* asymmetric insets such as a notch */
    CHECK_EQ(motech_viewport_inset(1000, 2000, (MoTechNormInsets){0, 0.1f, 0, 0.05f}, &r),
             MOTECH_OK);
    check_rect(r, 0, 200, 1000, 1700);
    /* insets that eat the surface are refused */
    CHECK_EQ(motech_viewport_inset(1000, 2000, (MoTechNormInsets){0.5f, 0, 0.5f, 0}, &r),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_inset(1000, 2000, (MoTechNormInsets){-0.1f, 0, 0, 0}, &r),
             MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    test_aspect();
    test_fit();
    test_normalized();
    test_safe();
    return test_finish();
}
