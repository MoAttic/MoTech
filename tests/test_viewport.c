#include <float.h>

#include "check.h"
#include "motech/viewport.h"
#include "matrix.h"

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

/* Every identity below is derived from the surface itself, nothing is looked up. */
static void check_weird_surface(float w, float h) {
    float aspect = 0.0f;
    CHECK_EQ(motech_viewport_aspect(w, h, &aspect), MOTECH_OK);
    CHECK_REL(aspect, (double)w / (double)h, 1e-6);
    float derived = 0.0f;
    CHECK_EQ(motech_viewport_width_for(h, aspect, &derived), MOTECH_OK);
    CHECK_REL(derived, w, 1e-5);
    CHECK_EQ(motech_viewport_height_for(w, aspect, &derived), MOTECH_OK);
    CHECK_REL(derived, h, 1e-5);
    float unit = 0.0f;
    CHECK_EQ(motech_viewport_unit(w, h, &unit), MOTECH_OK);
    CHECK_EQ(unit, fminf(w, h));
    MoTechViewportOrientation o = MOTECH_VIEWPORT_SQUARE;
    CHECK_EQ(motech_viewport_orientation(w, h, &o), MOTECH_OK);
    CHECK_EQ(o, w > h ? MOTECH_VIEWPORT_LANDSCAPE
                      : (w < h ? MOTECH_VIEWPORT_PORTRAIT : MOTECH_VIEWPORT_SQUARE));

    /* a fit keeps its aspect, stays inside and is centered, for a design aspect unrelated to w:h */
    double design = (double)WEIRD_TALL_W / (double)WEIRD_MID_H;
    MoTechViewportRect fit = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_fit(w, h, (float)design, &fit), MOTECH_OK);
    CHECK_REL((double)fit.w / (double)fit.h, design, 1e-5);
    CHECK(fit.x >= 0.0f && fit.y >= 0.0f);
    CHECK(wd(fit.x) + wd(fit.w) <= wd(w) * (1.0 + 1e-6));
    CHECK(wd(fit.y) + wd(fit.h) <= wd(h) * (1.0 + 1e-6));
    CHECK_REL(2.0 * wd(fit.x) + wd(fit.w), w, 1e-5);
    CHECK_REL(2.0 * wd(fit.y) + wd(fit.h), h, 1e-5);
    CHECK_EQ(motech_viewport_fit(w, h, aspect, &fit), MOTECH_OK);
    CHECK_REL(fit.w, w, 1e-5);
    CHECK_REL(fit.h, h, 1e-5);

    /* a normalized rect scales by the surface and returns to itself */
    for (unsigned n = 0; n < 4; n++) {
        double nx = weird_fraction(n * 4) * 0.5;
        double ny = weird_fraction(n * 4 + 1) * 0.5;
        double nw = weird_fraction(n * 4 + 2) * 0.5;
        double nh = weird_fraction(n * 4 + 3) * 0.5;
        MoTechNormRect norm = {(float)nx, (float)ny, (float)nw, (float)nh};
        MoTechViewportRect px = {0, 0, 0, 0};
        MoTechNormRect back = {0, 0, 0, 0};
        CHECK_EQ(motech_viewport_resolve(w, h, norm, &px), MOTECH_OK);
        CHECK_REL(px.x, (double)norm.x * (double)w, 1e-5);
        CHECK_REL(px.h, (double)norm.h * (double)h, 1e-5);
        CHECK_EQ(motech_viewport_normalize(w, h, px, &back), MOTECH_OK);
        CHECK_NEAR(back.x, norm.x, 1e-6);
        CHECK_NEAR(back.y, norm.y, 1e-6);
        CHECK_NEAR(back.w, norm.w, 1e-6);
        CHECK_NEAR(back.h, norm.h, 1e-6);
    }

    /* safe insets of any permitted percent leave a centered rect of the exact remaining size */
    for (unsigned n = 0; n < 3; n++) {
        float percent = (float)(weird_fraction(n + 100) * (double)MOTECH_VIEWPORT_MAX_SAFE_PERCENT);
        MoTechNormInsets ins = {0, 0, 0, 0};
        MoTechViewportRect safe = {0, 0, 0, 0};
        CHECK_EQ(motech_viewport_safe_insets(percent, &ins), MOTECH_OK);
        CHECK_EQ(motech_viewport_inset(w, h, ins, &safe), MOTECH_OK);
        CHECK_REL(safe.x, wd(percent) * 0.01 * wd(w), 1e-5);
        CHECK_REL(2.0 * wd(safe.x) + wd(safe.w), w, 1e-5);
        CHECK_REL(2.0 * wd(safe.y) + wd(safe.h), h, 1e-5);
    }
}

static void test_weird_surfaces(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES + 9; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        check_weird_surface(w, h);
    }
    /* the named extremes, spelled out: the aspect of the largest surface */
    float aspect = 0.0f;
    CHECK_EQ(motech_viewport_aspect(WEIRD_MAX_W, WEIRD_MAX_H, &aspect), MOTECH_OK);
    CHECK_NEAR(aspect, wd(WEIRD_MAX_W) / wd(WEIRD_MAX_H), 1e-6);
    CHECK_EQ(motech_viewport_aspect(WEIRD_TALL_W, WEIRD_TALL_H, &aspect), MOTECH_OK);
    CHECK_NEAR(aspect, wd(WEIRD_TALL_W) / wd(WEIRD_TALL_H), 1e-7);
    CHECK_EQ(motech_viewport_aspect(WEIRD_MID_W, WEIRD_MID_H, &aspect), MOTECH_OK);
    CHECK_NEAR(aspect, wd(WEIRD_MID_W) / wd(WEIRD_MID_H), 1e-6);
    /* a surface whose area exceeds 32 bits and whose sides exceed 16 bits is still plain float */
    MoTechViewportRect r = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_resolve(WEIRD_MAX_W, WEIRD_MAX_H, (MoTechNormRect){0, 0, 1, 1}, &r),
             MOTECH_OK);
    CHECK_EQ(r.w, WEIRD_MAX_W);
    CHECK_EQ(r.h, WEIRD_MAX_H);
    CHECK(wd(r.w) * wd(r.h) > 2.0e8);
}

/* The shared matrix sizes pass every identity, and the fit of one onto another stays inside it. */
static void test_matrix_surfaces(void) {
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        float w = (float)MATRIX_SIZES[i].width;
        float h = (float)MATRIX_SIZES[i].height;
        check_weird_surface(w, h);
        for (size_t j = 0; j < MATRIX_SIZE_COUNT; j++) {
            float design = (float)((double)MATRIX_SIZES[j].width / (double)MATRIX_SIZES[j].height);
            MoTechViewportRect fit = {0, 0, 0, 0};
            CHECK_EQ(motech_viewport_fit(w, h, design, &fit), MOTECH_OK);
            CHECK_REL((double)fit.w / (double)fit.h, design, 1e-5);
            CHECK(wd(fit.w) <= wd(w) * (1.0 + 1e-6) && wd(fit.h) <= wd(h) * (1.0 + 1e-6));
        }
    }
}

/* The fit of a surface to its own rounded aspect never starts outside the surface. */
static void check_own_fit(float w, float h) {
    MoTechViewportRect fit = {0, 0, 0, 0};
    MoTechNormRect norm = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_fit(w, h, w / h, &fit), MOTECH_OK);
    CHECK(fit.x >= 0.0f && fit.y >= 0.0f);
    CHECK(fit.w <= w && fit.h <= h);
    CHECK_EQ(motech_viewport_normalize(w, h, fit, &norm), MOTECH_OK);
}

static void test_fit_rounding(void) {
    /* sizes whose width divided by the rounded aspect lands one float step past the height */
    static const float ROUNDS_UP[][2] = {
        {9713, 1981}, {1132, 7869}, {2834, 7192}, {5583, 2763}, {19657, 459}};
    for (size_t i = 0; i < sizeof ROUNDS_UP / sizeof ROUNDS_UP[0]; i++) {
        check_own_fit(ROUNDS_UP[i][0], ROUNDS_UP[i][1]);
    }
    for (unsigned i = 0; i < 2000; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        check_own_fit(w, h);
    }
}

/* Results outside the float range are refused and leave the output alone. */
static void test_unrepresentable(void) {
    float out = 7.0f;
    CHECK_EQ(motech_viewport_aspect(FLT_MAX, FLT_MIN, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_aspect(FLT_MIN, FLT_MAX, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_width_for(FLT_MAX, 2.0f, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_width_for(FLT_MIN, FLT_MIN, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_height_for(FLT_MAX, 0.5f, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_height_for(FLT_MIN, FLT_MAX, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(out, 7.0f);

    MoTechViewportRect r = {1, 2, 3, 4};
    CHECK_EQ(motech_viewport_fit(100.0f, 1e-10f, FLT_MIN, &r), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_fit(1e-10f, 100.0f, FLT_MAX, &r), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_resolve(FLT_MAX, 1.0f, (MoTechNormRect){0, 0, 1.000005f, 1.0f}, &r),
             MOTECH_ERR_INVALID);
    check_rect(r, 1, 2, 3, 4);

    MoTechNormRect n = {0, 0, 0, 0};
    CHECK_EQ(
        motech_viewport_normalize(FLT_MAX, 10.0f, (MoTechViewportRect){FLT_MAX, 0, FLT_MAX, 1}, &n),
        MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_normalize(FLT_MAX, 10.0f, (MoTechViewportRect){0, 0, FLT_MAX, 10}, &n),
             MOTECH_OK);
    CHECK_EQ(n.w, 1.0f);
}

/* Surfaces whose side ratio leaves the float range still fit, resolve and inset. */
static void test_extreme_ratios(void) {
    MoTechViewportRect r = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_fit(FLT_MAX, FLT_MIN, 1.0f, &r), MOTECH_OK);
    CHECK(r.w == FLT_MIN && r.h == FLT_MIN && r.y == 0.0f);
    CHECK_REL(r.x, wd(FLT_MAX) * 0.5, 1e-6);
    CHECK_EQ(motech_viewport_fit(FLT_MIN, FLT_MAX, 1.0f, &r), MOTECH_OK);
    CHECK(r.w == FLT_MIN && r.h == FLT_MIN && r.x == 0.0f);
    CHECK_REL(r.y, wd(FLT_MAX) * 0.5, 1e-6);

    MoTechNormRect whole = {0, 0, 1, 1};
    MoTechNormRect back = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_resolve(FLT_MAX, FLT_MAX, whole, &r), MOTECH_OK);
    CHECK_EQ(motech_viewport_normalize(FLT_MAX, FLT_MAX, r, &back), MOTECH_OK);
    CHECK(back.w == 1.0f && back.h == 1.0f);

    MoTechNormInsets ins = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_safe_insets(MOTECH_VIEWPORT_MAX_SAFE_PERCENT, &ins), MOTECH_OK);
    CHECK_EQ(motech_viewport_inset(FLT_MAX, FLT_MAX, ins, &r), MOTECH_OK);
    CHECK(isfinite(r.x) && isfinite(r.y) && isfinite(r.w) && isfinite(r.h));
    CHECK(r.w > 0.0f && r.h > 0.0f);
}

/* An area that rounds away and every non finite field are refused and leave the output alone. */
static void test_inset_and_resolve_refusals(void) {
    MoTechViewportRect r = {1, 2, 3, 4};
    MoTechNormInsets sides = {0.5f, 0.0f, 0.25f, 0.0f};
    MoTechNormInsets ends = {0.0f, 0.5f, 0.0f, 0.25f};
    CHECK_EQ(motech_viewport_inset(FLT_TRUE_MIN, 419.0f, sides, &r), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_inset(1337.0f, FLT_TRUE_MIN, ends, &r), MOTECH_ERR_INVALID);
    static const float lost[] = {NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof lost / sizeof lost[0]; i++) {
        for (size_t field = 0; field < 4; field++) {
            float f[4] = {0.1f, 0.1f, 0.1f, 0.1f};
            f[field] = lost[i];
            MoTechNormInsets ins = {f[0], f[1], f[2], f[3]};
            MoTechNormRect norm = {f[0], f[1], f[2], f[3]};
            CHECK_EQ(motech_viewport_inset(1337.0f, 777.0f, ins, &r), MOTECH_ERR_INVALID);
            CHECK_EQ(motech_viewport_resolve(1337.0f, 777.0f, norm, &r), MOTECH_ERR_INVALID);
        }
    }
    check_rect(r, 1, 2, 3, 4);
}

/* Rounding slack is for the far edge only: any origin below 0 is refused, and -0 is 0. */
static void test_negative_origin(void) {
    MoTechViewportRect r = {1, 2, 3, 4};
    MoTechNormRect n = {0, 0, 0, 0};
    CHECK_EQ(motech_viewport_resolve(1337, 777, (MoTechNormRect){-FLT_TRUE_MIN, 0, 1, 1}, &r),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_normalize(1337, 777, (MoTechViewportRect){0, -FLT_TRUE_MIN, 1, 1}, &n),
             MOTECH_ERR_INVALID);
    check_rect(r, 1, 2, 3, 4);
    CHECK_EQ(motech_viewport_resolve(419, 1999, (MoTechNormRect){-0.0f, -0.0f, 1, 1}, &r),
             MOTECH_OK);
    check_rect(r, 0, 0, 419, 1999);
    CHECK_EQ(motech_viewport_normalize(419, 1999, (MoTechViewportRect){-0.0f, -0.0f, 1, 1}, &n),
             MOTECH_OK);
}

int main(void) {
    test_begin();
    test_negative_origin();
    test_inset_and_resolve_refusals();
    test_fit_rounding();
    test_unrepresentable();
    test_extreme_ratios();
    test_aspect();
    test_fit();
    test_normalized();
    test_safe();
    test_weird_surfaces();
    test_matrix_surfaces();
    return test_finish();
}
