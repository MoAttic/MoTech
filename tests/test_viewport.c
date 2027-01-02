#include <float.h>

#include "check.h"
#include "motech/viewport.h"
#include "motech/viewport_cover.h"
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

/* The whole of a target as the area of a grid. */
static MoTechViewportPixels whole_of(MatrixSize size) {
    return (MoTechViewportPixels){0, 0, size.width, size.height};
}

static bool same_pixels(MoTechViewportPixels a, MoTechViewportPixels b) {
    return a.px_x == b.px_x && a.px_y == b.px_y && a.px_w == b.px_w && a.px_h == b.px_h;
}

/* The views a grid is tried with: every small local party, then far past any controller count. */
static const uint32_t PARTIES[] = {1, 2, 3, 4, 5, 6, 7, 9, 13, 16, 64, 100, 419};
constexpr size_t PARTY_COUNT = sizeof PARTIES / sizeof PARTIES[0];
constexpr size_t MOST_VIEWS = 419;

/* The left and the right edge a row must have, by how the last row stands. */
static void check_row_ends(const MoTechViewportGridLayout *g, const MoTechViewportCell *first,
                           const MoTechViewportCell *last) {
    int32_t left = first->scissor.px_x - g->area.px_x;
    int32_t right = g->area.px_x + g->area.px_w - last->scissor.px_x - last->scissor.px_w;
    bool short_row = first->row == g->rows - 1 && g->last_columns < g->columns;
    MoTechViewportLastRow stands = short_row ? g->last_row : MOTECH_VIEWPORT_ROW_SPREAD;
    CHECK(left >= 0 && right >= 0);
    CHECK((left == 0) ==
          (stands == MOTECH_VIEWPORT_ROW_LEFT || stands == MOTECH_VIEWPORT_ROW_SPREAD));
    CHECK((right == 0) ==
          (stands == MOTECH_VIEWPORT_ROW_RIGHT || stands == MOTECH_VIEWPORT_ROW_SPREAD));
    if (stands == MOTECH_VIEWPORT_ROW_CENTER) {
        CHECK(abs(left - right) <= 1);
    }
}

/* Every cell meets its neighbors on one shared edge, so no pixel is lost or drawn twice. */
static void check_grid(const MoTechViewportGridLayout *g, const MoTechViewportCell *cells) {
    int32_t top = g->area.px_y;
    for (uint32_t i = 0; i < g->count; i++) {
        const MoTechViewportCell *c = &cells[i];
        CHECK(c->row == i / g->columns && c->column == i % g->columns);
        CHECK(c->scissor.px_w > 0 && c->scissor.px_h > 0 && c->scissor.px_y == top);
        CHECK_EQ(c->aspect, (float)((double)c->scissor.px_w / (double)c->scissor.px_h));
        uint32_t in_row = c->row == g->rows - 1 ? g->last_columns : g->columns;
        if (c->column + 1 < in_row) {
            const MoTechViewportCell *next = &cells[i + 1];
            CHECK_EQ(c->scissor.px_x + c->scissor.px_w, next->scissor.px_x);
            CHECK_EQ(c->scissor.px_h, next->scissor.px_h);
            CHECK(abs(c->scissor.px_w - next->scissor.px_w) <= 1);
        } else {
            check_row_ends(g, &cells[i - c->column], c);
            top += c->scissor.px_h;
        }
    }
    CHECK_EQ(top, g->area.px_y + g->area.px_h);
}

static void test_grid_tiles_every_party(void) {
    static MoTechViewportCell cells[MOST_VIEWS];
    for (size_t s = 0; s < MATRIX_SIZE_COUNT; s++) {
        MoTechViewportGridSpec spec = {.area = whole_of(MATRIX_SIZES[s])};
        spec.cell_aspect = (float)spec.area.px_w / (float)spec.area.px_h;
        for (size_t p = 0; p < PARTY_COUNT * 4; p++) {
            spec.count = PARTIES[p / 4];
            spec.last_row = (MoTechViewportLastRow)(p % 4);
            MoTechViewportGridLayout grid = {0};
            CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
            CHECK_EQ(motech_viewport_grid_fill(&grid, cells, MOST_VIEWS), MOTECH_OK);
            check_grid(&grid, cells);
            MoTechViewportCell last = {0};
            CHECK_EQ(motech_viewport_grid_cell(&grid, spec.count - 1, &last), MOTECH_OK);
            CHECK(same_pixels(last.scissor, cells[spec.count - 1].scissor));
        }
    }
}

/* Paints every cell on a small area inside a target: no pixel twice, and none left when spread. */
static void test_grid_paints_each_pixel_once(void) {
    enum { WIDTH = 41, HEIGHT = 23 };
    static MoTechViewportCell cells[WIDTH];
    for (uint32_t count = 1; count <= WIDTH; count++) {
        for (uint32_t stands = 0; stands < 4; stands++) {
            unsigned char hits[HEIGHT][WIDTH] = {0};
            MoTechViewportGridSpec spec = {.area = {7, 5, WIDTH, HEIGHT},
                                           .count = count,
                                           .cell_aspect = 1.0f,
                                           .last_row = (MoTechViewportLastRow)stands};
            MoTechViewportGridLayout grid = {0};
            CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
            CHECK_EQ(motech_viewport_grid_fill(&grid, cells, WIDTH), MOTECH_OK);
            size_t painted = 0;
            for (uint32_t i = 0; i < count; i++) {
                MoTechViewportPixels c = cells[i].scissor;
                for (int32_t y = c.px_y - 5; y < c.px_y - 5 + c.px_h; y++) {
                    for (int32_t x = c.px_x - 7; x < c.px_x - 7 + c.px_w; x++) {
                        CHECK(hits[y][x] == 0);
                        hits[y][x] = 1;
                        painted++;
                    }
                }
            }
            if (spec.last_row == MOTECH_VIEWPORT_ROW_SPREAD || count == grid.columns * grid.rows) {
                CHECK_EQ(painted, (size_t)WIDTH * HEIGHT);
            }
        }
    }
}

/* How far a grid is from the wanted shape, in octaves. */
static double shape_error(const MoTechViewportGridSpec *spec, uint32_t columns) {
    uint32_t rows = (spec->count + columns - 1) / columns;
    double cell = (double)spec->area.px_w * rows / ((double)spec->area.px_h * columns);
    return fabs(log2(cell / (double)spec->cell_aspect));
}

/* The search finds a grid no worse than trying every column count. */
static void test_grid_is_the_nearest(void) {
    for (size_t s = 0; s < MATRIX_SIZE_COUNT; s++) {
        for (uint32_t count = 1; count <= 64; count++) {
            MoTechViewportGridSpec spec = {
                .area = whole_of(MATRIX_SIZES[s]), .count = count, .cell_aspect = 4.0f / 3.0f};
            MoTechViewportGridLayout grid = {0};
            CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
            double best = shape_error(&spec, 1);
            for (uint32_t columns = 2; columns <= count; columns++) {
                best = fmin(best, shape_error(&spec, columns));
            }
            CHECK(shape_error(&spec, grid.columns) <= best + 1e-3);
        }
    }
}

static void test_grid_choices(void) {
    /* cells that aim for the shape of the target give the square grids players expect */
    static const uint32_t SQUARES[][3] = {{1, 1, 1}, {3, 2, 2},  {4, 2, 2},
                                          {9, 3, 3}, {16, 4, 4}, {64, 8, 8}};
    MoTechViewportGridSpec spec = {.area = {0, 0, 1920, 1080}, .cell_aspect = 16.0f / 9.0f};
    MoTechViewportGridLayout grid = {0};
    for (size_t i = 0; i < sizeof SQUARES / sizeof SQUARES[0]; i++) {
        spec.count = SQUARES[i][0];
        CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
        CHECK(grid.columns == SQUARES[i][1] && grid.rows == SQUARES[i][2]);
    }
    /* two and six views are as near either way, so the tie goes where the caller says */
    spec.count = 2;
    CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
    CHECK(grid.columns == 1 && grid.rows == 2);
    spec.prefer_columns = true;
    CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
    CHECK(grid.columns == 2 && grid.rows == 1);
    spec.count = 6;
    CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
    CHECK(grid.columns == 3 && grid.rows == 2);
    /* a fixed column count wins over the shape */
    spec.columns = 1;
    CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
    CHECK(grid.columns == 1 && grid.rows == 6);
}

/* The largest counts and areas neither overflow nor walk the count. */
static void test_grid_extremes(void) {
    MoTechViewportGridSpec spec = {
        .area = {0, 0, INT32_MAX, INT32_MAX}, .count = UINT32_MAX, .cell_aspect = 1.0f};
    MoTechViewportGridLayout grid = {0};
    MoTechViewportCell cell = {0};
    CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
    CHECK_EQ(motech_viewport_grid_cell(&grid, UINT32_MAX - 1, &cell), MOTECH_OK);
    CHECK_EQ(cell.scissor.px_y + cell.scissor.px_h, INT32_MAX);
    spec.count = INT32_MAX;
    spec.columns = INT32_MAX;
    CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
    CHECK_EQ(motech_viewport_grid_cell(&grid, INT32_MAX - 1, &cell), MOTECH_OK);
    CHECK(same_pixels(cell.scissor, (MoTechViewportPixels){INT32_MAX - 1, 0, 1, INT32_MAX}));
    /* an area with exactly one pixel for each view, and one view more */
    spec = (MoTechViewportGridSpec){.area = {0, 0, 5, 3}, .count = 15, .cell_aspect = 9.0f};
    CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_OK);
    CHECK(grid.columns == 5 && grid.rows == 3);
    spec.count = 16;
    CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_ERR_FULL);
    spec.count = 6;
    spec.columns = 6;
    CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_ERR_FULL);
    spec.columns = 1;
    CHECK_EQ(motech_viewport_grid_plan(&spec, &grid), MOTECH_ERR_FULL);
    CHECK(grid.columns == 5 && grid.count == 15);
}

static void test_grid_refusals(void) {
    const MoTechViewportGridSpec good = {.area = {0, 0, 1337, 777}, .count = 3, .cell_aspect = 1};
    MoTechViewportGridLayout grid = {0};
    CHECK_EQ(motech_viewport_grid_plan(&good, &grid), MOTECH_OK);
    const MoTechViewportGridLayout kept = grid;
    static const MoTechViewportPixels AREAS[] = {{0, 0, 0, 9},         {0, 0, 9, 0},
                                                 {-1, 0, 9, 9},        {0, -1, 9, 9},
                                                 {1, 0, INT32_MAX, 9}, {0, 1, 9, INT32_MAX}};
    for (size_t i = 0; i < sizeof AREAS / sizeof AREAS[0]; i++) {
        MoTechViewportGridSpec bad = good;
        bad.area = AREAS[i];
        CHECK_EQ(motech_viewport_grid_plan(&bad, &grid), MOTECH_ERR_INVALID);
    }
    static const float SHAPES[] = {0.0f, -1.0f, NAN, INFINITY};
    for (size_t i = 0; i < sizeof SHAPES / sizeof SHAPES[0]; i++) {
        MoTechViewportGridSpec bad = good;
        bad.cell_aspect = SHAPES[i];
        CHECK_EQ(motech_viewport_grid_plan(&bad, &grid), MOTECH_ERR_INVALID);
    }
    MoTechViewportGridSpec bad = good;
    bad.count = 0;
    CHECK_EQ(motech_viewport_grid_plan(&bad, &grid), MOTECH_ERR_INVALID);
    bad = good;
    bad.columns = 4;
    CHECK_EQ(motech_viewport_grid_plan(&bad, &grid), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_grid_plan(nullptr, &grid), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_grid_plan(&good, nullptr), MOTECH_ERR_INVALID);
    CHECK(grid.columns == kept.columns && grid.rows == kept.rows && grid.count == kept.count);

    MoTechViewportCell cells[3] = {{.aspect = 7.0f}};
    CHECK_EQ(motech_viewport_grid_cell(&grid, 3, &cells[0]), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_grid_cell(&grid, 0, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_grid_cell(nullptr, 0, &cells[0]), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_grid_fill(&grid, nullptr, 3), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_grid_fill(&grid, cells, 2), MOTECH_ERR_FULL);
    const MoTechViewportGridLayout empty = {0};
    CHECK_EQ(motech_viewport_grid_fill(&empty, cells, 3), MOTECH_ERR_INVALID);
    MoTechViewportGridLayout forged = kept;
    forged.rows++;
    CHECK_EQ(motech_viewport_grid_cell(&forged, 0, &cells[0]), MOTECH_ERR_INVALID);
    CHECK_EQ(cells[0].aspect, 7.0f);
}

static void test_flip(void) {
    int32_t y = 0;
    CHECK_EQ(motech_viewport_flip_y(777, 0, 777, &y), MOTECH_OK);
    CHECK_EQ(y, 0);
    CHECK_EQ(motech_viewport_flip_y(777, 100, 200, &y), MOTECH_OK);
    CHECK_EQ(y, 477);
    /* a viewport that hangs over the top or the bottom flips and flips back */
    static const int32_t SPANS[][2] = {{-50, 80}, {700, 200}, {-10, 1000}, {776, INT32_MAX}};
    for (size_t i = 0; i < sizeof SPANS / sizeof SPANS[0]; i++) {
        int32_t back = 0;
        CHECK_EQ(motech_viewport_flip_y(777, SPANS[i][0], SPANS[i][1], &y), MOTECH_OK);
        CHECK_EQ(motech_viewport_flip_y(777, y, SPANS[i][1], &back), MOTECH_OK);
        CHECK_EQ(back, SPANS[i][0]);
    }
    y = 5;
    CHECK_EQ(motech_viewport_flip_y(0, 0, 1, &y), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_flip_y(777, 0, 0, &y), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_flip_y(777, 777, 1, &y), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_flip_y(777, -9, 9, &y), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_flip_y(INT32_MAX, INT32_MIN, INT32_MAX, &y), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_flip_y(777, 0, 1, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(y, 5);
}

/* A split screen in units of its own, and the target it is scaled to. */
typedef struct ScaledSplit {
    MoTechViewportGridLayout grid;
    MatrixSize target;
    double unit_w, unit_h; /* one unit of the grid in pixels of the target */
} ScaledSplit;

/* The view of a cell on the target. Its size is the float difference of two scaled edges. */
static MoTechViewportPixels scaled_cover(const ScaledSplit *split, uint32_t index) {
    MoTechViewportCell cell = {0};
    CHECK_EQ(motech_viewport_grid_cell(&split->grid, index, &cell), MOTECH_OK);
    MoTechViewportPixels units = cell.scissor;
    float left = (float)(units.px_x * split->unit_w);
    float top = (float)(units.px_y * split->unit_h);
    float right = (float)((units.px_x + units.px_w) * split->unit_w);
    float bottom = (float)((units.px_y + units.px_h) * split->unit_h);
    MoTechViewportRect view = {left, top, right - left, bottom - top};
    MoTechViewportPixels cover = {0};
    CHECK_EQ(motech_viewport_cover(view, &cover), MOTECH_OK);
    return cover;
}

/* Neighbors meet on one pixel edge and the rows that are full reach both sides of the target. */
static void check_scaled_split(const ScaledSplit *split) {
    const MoTechViewportGridLayout *g = &split->grid;
    for (uint32_t i = 0; i < g->count; i++) {
        MoTechViewportPixels mine = scaled_cover(split, i);
        uint32_t column = i % g->columns;
        uint32_t below = (i / g->columns + 1) * g->columns;
        CHECK(column != 0 || i / g->columns == g->rows - 1 || mine.px_x == 0);
        CHECK(i >= g->columns || mine.px_y == 0);
        if (column + 1 < g->columns && i + 1 < g->count) {
            MoTechViewportPixels next = scaled_cover(split, i + 1);
            CHECK_EQ(mine.px_x + mine.px_w, next.px_x);
            CHECK(mine.px_y == next.px_y && mine.px_h == next.px_h);
        } else if (column + 1 == g->columns) {
            CHECK_EQ(mine.px_x + mine.px_w, split->target.width);
        }
        if (below < g->count) {
            CHECK_EQ(mine.px_y + mine.px_h, scaled_cover(split, below).px_y);
        } else if (i / g->columns == g->rows - 1) {
            CHECK_EQ(mine.px_y + mine.px_h, split->target.height);
        }
    }
}

/* Every party of 1 to 16 and primes past it, laid out finer than any target, on every size. */
static void test_cover_splits(void) {
    static const uint32_t MORE[] = {17, 23, 37, 61, 101, 257};
    constexpr uint32_t EVERY = 16;
    constexpr int32_t UNITS = 1 << 30;
    for (uint32_t p = 0; p < EVERY + sizeof MORE / sizeof MORE[0]; p++) {
        uint32_t count = p < EVERY ? p + 1 : MORE[p - EVERY];
        for (size_t s = 0; s < MATRIX_SIZE_COUNT; s++) {
            ScaledSplit split = {.target = MATRIX_SIZES[s]};
            split.unit_w = (double)split.target.width / UNITS;
            split.unit_h = (double)split.target.height / UNITS;
            MoTechViewportGridSpec spec = {.area = {0, 0, UNITS, UNITS},
                                           .count = count,
                                           .cell_aspect = 1.0f,
                                           .last_row = (MoTechViewportLastRow)(p % 4)};
            CHECK_EQ(motech_viewport_grid_plan(&spec, &split.grid), MOTECH_OK);
            check_scaled_split(&split);
        }
    }
}

static void test_cover_edges(void) {
    /* an edge on a pixel center gives that pixel to the view on its right, as a GPU fills it */
    static const struct {
        MoTechViewportRect view;
        MoTechViewportPixels pixels;
    } CASES[] = {{{0, 0, 1337, 777}, {0, 0, 1337, 777}},
                 {{0, 0, 668.5f, 777}, {0, 0, 668, 777}},
                 {{668.5f, 0, 668.5f, 777}, {668, 0, 669, 777}},
                 {{0.75f, 0.25f, 10, 10}, {1, 0, 10, 10}},
                 {{-0.5f, -7.25f, 1, 3}, {-1, -7, 1, 3}},
                 {{9.5001f, 0, 4, 4}, {9, 0, 4, 4}},       /* a rounding away from the center */
                 {{5.6f, 2, 0.1f, 1}, {5, 2, 1, 1}},       /* no center, so the pixel it is in */
                 {{0, 0, FLT_MIN, FLT_MIN}, {0, 0, 1, 1}}, /* the smallest view */
                 {{(float)INT32_MIN, 0, 1024, 1}, {INT32_MIN, 0, 1024, 1}}};
    for (size_t i = 0; i < sizeof CASES / sizeof CASES[0]; i++) {
        MoTechViewportPixels got = {0};
        CHECK_EQ(motech_viewport_cover(CASES[i].view, &got), MOTECH_OK);
        CHECK(same_pixels(got, CASES[i].pixels));
    }
    const MoTechViewportPixels kept = {7, 8, 9, 10};
    MoTechViewportPixels out = kept;
    static const MoTechViewportRect NOWHERE[] = {{5, 0, 1e-30f, 4}, {0, 5, 4, 1e-30f}};
    for (size_t i = 0; i < sizeof NOWHERE / sizeof NOWHERE[0]; i++) {
        CHECK_EQ(motech_viewport_cover(NOWHERE[i], &out), MOTECH_ERR_NOT_FOUND);
    }
    static const MoTechViewportRect BAD[] = {
        {NAN, 0, 1, 1},  {0, INFINITY, 1, 1}, {0, 0, NAN, 1},     {0, 0, 1, INFINITY},
        {0, 0, 0, 1},    {0, 0, 1, -1},       {3e9f, 0, 1024, 1}, {0, -3e9f, 1, 1024},
        {0, 0, 3e9f, 1}, {-2e9f, 0, 4e9f, 1}};
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        CHECK_EQ(motech_viewport_cover(BAD[i], &out), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_viewport_cover(CASES[0].view, nullptr), MOTECH_ERR_INVALID);
    CHECK(same_pixels(out, kept));
}

static void test_subview(void) {
    const MoTechViewportSize target = {1337, 777};
    MoTechSubViewport view = {0};
    MoTechSubViewport next = {0};
    /* two bays that share a fractional edge share no pixel and leave none between them */
    CHECK_EQ(motech_viewport_subview_resolve(target, (MoTechViewportRect){10.25f, 20, 30.25f, 9.5f},
                                             &view),
             MOTECH_OK);
    CHECK_EQ(
        motech_viewport_subview_resolve(target, (MoTechViewportRect){40.5f, 20, 30, 9.5f}, &next),
        MOTECH_OK);
    CHECK(same_pixels(view.scissor, (MoTechViewportPixels){10, 20, 31, 10}));
    CHECK(same_pixels(view.viewport, view.scissor));
    CHECK_EQ(view.viewport.px_x + view.viewport.px_w, next.viewport.px_x);
    CHECK_EQ(view.aspect, 31.0f / 10.0f);
    /* a panel that slides in keeps the viewport and the aspect of its whole bay */
    CHECK_EQ(
        motech_viewport_subview_resolve(target, (MoTechViewportRect){-100, 700, 300, 200}, &view),
        MOTECH_OK);
    CHECK(same_pixels(view.viewport, (MoTechViewportPixels){-100, 700, 300, 200}));
    CHECK(same_pixels(view.scissor, (MoTechViewportPixels){0, 700, 200, 77}));
    CHECK_EQ(view.aspect, 1.5f);
    /* nothing to draw is told apart from a bad call, and neither writes */
    static const MoTechViewportRect AWAY[] = {
        {1337, 0, 10, 10}, {-10, 0, 10, 10}, {0, 777, 10, 10}, {0, 0, 0.25f, 10}, {5, 5, 0, 0}};
    for (size_t i = 0; i < sizeof AWAY / sizeof AWAY[0]; i++) {
        CHECK_EQ(motech_viewport_subview_resolve(target, AWAY[i], &view), MOTECH_ERR_NOT_FOUND);
    }
    static const MoTechViewportRect BAD[] = {
        {NAN, 0, 1, 1},      {0, 0, INFINITY, 1}, {0, 0, -1, 1},      {0, 0, 1, -1},
        {-FLT_MAX, 0, 1, 1}, {0, 0, 1, FLT_MAX},  {-2e9f, 0, 4e9f, 1}};
    for (size_t i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        CHECK_EQ(motech_viewport_subview_resolve(target, BAD[i], &view), MOTECH_ERR_INVALID);
    }
    const MoTechViewportRect bay = {0, 0, 9, 9};
    CHECK_EQ(motech_viewport_subview_resolve((MoTechViewportSize){0, 9}, bay, &view),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_subview_resolve((MoTechViewportSize){9, UINT32_MAX}, bay, &view),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_subview_resolve(target, bay, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(view.viewport.px_x, -100);
}

/* The target pixel where a point of the camera picture lands, at a depth that needs the divide. */
static double lands(const float m[16], double picture, double size, size_t axis) {
    double depth = 3.0;
    double sign = axis == 0 ? 1.0 : -1.0;
    double clip = sign * (picture * 2.0 - 1.0) * depth;
    /* column axis carries clip x or y, column 3 carries w */
    double x = clip * wd(m[axis * 4 + axis]) + depth * wd(m[12 + axis]);
    double w = depth * wd(m[15]);
    return (sign * x / w + 1.0) * 0.5 * size;
}

/* The panel of a camera lands on the middle of its bay, inside it and full along one side. */
static void check_embed(MatrixSize size, MoTechNormRect panel, float aspect) {
    static const float IDENTITY[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const MoTechViewportSize target = {(uint32_t)size.width, (uint32_t)size.height};
    double w = size.width;
    double h = size.height;
    const MoTechViewportRect bay = {(float)(w * 0.1), (float)(h * 0.2), (float)(h * 0.3),
                                    (float)(h * 0.35)};
    MoTechSubViewportFit fit = {0};
    float m[16] = {0};
    CHECK_EQ(motech_viewport_embed_fit(
                 target, bay, &(MoTechSubViewportCamera){.panel = panel, .aspect = aspect}, &fit),
             MOTECH_OK);
    CHECK_EQ(motech_viewport_embed_project(&fit, IDENTITY, m), MOTECH_OK);
    double left = lands(m, wd(panel.x), w, 0);
    double right = lands(m, wd(panel.x) + wd(panel.w), w, 0);
    double top = lands(m, wd(panel.y), h, 1);
    double bottom = lands(m, wd(panel.y) + wd(panel.h), h, 1);
    double slack = 1e-4 * fmax(w, h);
    CHECK_NEAR(left + right, 2.0 * wd(bay.x) + wd(bay.w), slack);
    CHECK_NEAR(top + bottom, 2.0 * wd(bay.y) + wd(bay.h), slack);
    CHECK(left >= wd(bay.x) - slack && right <= wd(bay.x) + wd(bay.w) + slack);
    CHECK(top >= wd(bay.y) - slack && bottom <= wd(bay.y) + wd(bay.h) + slack);
    CHECK(fabs(right - left - wd(bay.w)) < slack || fabs(bottom - top - wd(bay.h)) < slack);
    CHECK_REL(wd(fit.scale_x) * w / (wd(fit.scale_y) * h), aspect, 1e-5);
}

static void test_embed_fit(void) {
    static const MoTechNormRect PANELS[] = {
        {0, 0, 1, 1}, {0.06f, 0.07f, 0.12f, 0.36f}, {0.8f, 0.58f, 0.13f, 0.35f}};
    static const float ASPECTS[] = {4.0f / 3.0f, 16.0f / 9.0f, 0.5f};
    for (size_t s = 0; s < MATRIX_SIZE_COUNT; s++) {
        for (size_t i = 0; i < 9; i++) {
            check_embed(MATRIX_SIZES[s], PANELS[i / 3], ASPECTS[i % 3]);
        }
    }
    const MoTechViewportSize target = {1337, 777};
    const MoTechViewportRect bay = {10, 10, 100, 200};
    const MoTechSubViewportCamera camera = {{0, 0, 1, 1}, 1.5f};
    MoTechSubViewportFit fit = {7, 7, 7, 7};
    static const MoTechSubViewportCamera CAMERAS[] = {
        {{0, 0, 1, 1}, 0},     {{0, 0, 1, 1}, NAN},     {{0, 0, 0, 1}, 1},
        {{-0.1f, 0, 1, 1}, 1}, {{0, 0.5f, 1, 0.6f}, 1}, {{0, NAN, 1, 1}, 1}};
    for (size_t i = 0; i < sizeof CAMERAS / sizeof CAMERAS[0]; i++) {
        CHECK_EQ(motech_viewport_embed_fit(target, bay, &CAMERAS[i], &fit), MOTECH_ERR_INVALID);
    }
    static const MoTechViewportRect BAYS[] = {
        {0, 0, 0, 9}, {0, 0, 9, 0}, {0, 0, -9, 9}, {NAN, 0, 9, 9}, {0, 0, 9, INFINITY}};
    for (size_t i = 0; i < sizeof BAYS / sizeof BAYS[0]; i++) {
        CHECK_EQ(motech_viewport_embed_fit(target, BAYS[i], &camera, &fit), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_viewport_embed_pull_back(target, BAYS[i], 0.5f, 0, &fit),
                 MOTECH_ERR_INVALID);
    }
    /* a fit too large or too small for a float */
    const MoTechSubViewportCamera sliver = {{0, 0, FLT_MIN, FLT_MIN}, 1.0f};
    CHECK_EQ(motech_viewport_embed_fit(target, (MoTechViewportRect){0, 0, FLT_MAX, FLT_MAX},
                                       &sliver, &fit),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_embed_fit(
                 target, (MoTechViewportRect){0, 0, FLT_TRUE_MIN, FLT_TRUE_MIN}, &camera, &fit),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_embed_fit((MoTechViewportSize){0, 9}, bay, &camera, &fit),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_embed_fit(target, bay, nullptr, &fit), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_embed_fit(target, bay, &camera, nullptr), MOTECH_ERR_INVALID);
    CHECK(fit.scale_x == 7.0f && fit.scale_y == 7.0f && fit.offset_y == 7.0f);
}

static void test_embed_pull_back(void) {
    const MoTechViewportSize target = {1920, 1080};
    const MoTechViewportRect bay = {100, 50, 165, 384};
    const MoTechSubViewportCamera camera = {{0.06f, 0.07f, 0.12f, 0.36f}, 4.0f / 3.0f};
    MoTechSubViewportFit whole = {0};
    CHECK_EQ(motech_viewport_embed_fit(target, bay, &camera, &whole), MOTECH_OK);
    MoTechSubViewportFit fit = whole;
    CHECK_EQ(motech_viewport_embed_pull_back(target, bay, 1.0f, 0.4f, &fit), MOTECH_OK);
    CHECK(fit.scale_x == whole.scale_x && fit.scale_y == whole.scale_y);
    CHECK(fit.offset_x == whole.offset_x && fit.offset_y == whole.offset_y);
    CHECK_EQ(motech_viewport_embed_pull_back(target, bay, 0.5f, 0.25f, &fit), MOTECH_OK);
    CHECK(fit.scale_x == whole.scale_x * 0.5f && fit.scale_y == whole.scale_y * 0.5f);
    /* the clip point on the anchor stays where it was */
    double still_x = (2.0 * 100.0 + 165.0) / 1920.0 - 1.0;
    double still_y = 1.0 - 2.0 * (50.0 + 0.25 * 384.0) / 1080.0;
    double x = (still_x - wd(whole.offset_x)) / wd(whole.scale_x);
    double y = (still_y - wd(whole.offset_y)) / wd(whole.scale_y);
    CHECK_NEAR(wd(fit.scale_x) * x + wd(fit.offset_x), still_x, 1e-5);
    CHECK_NEAR(wd(fit.scale_y) * y + wd(fit.offset_y), still_y, 1e-5);

    const MoTechSubViewportFit kept = fit;
    static const float PULLS[][2] = {{0, 0},         {1.1f, 0},    {-0.5f, 0}, {NAN, 0},
                                     {0.5f, -1e-3f}, {0.5f, 1.6f}, {0.5f, NAN}};
    for (size_t i = 0; i < sizeof PULLS / sizeof PULLS[0]; i++) {
        CHECK_EQ(motech_viewport_embed_pull_back(target, bay, PULLS[i][0], PULLS[i][1], &fit),
                 MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_viewport_embed_pull_back((MoTechViewportSize){9, 0}, bay, 0.5f, 0, &fit),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_embed_pull_back(target, bay, 0.5f, 0, nullptr), MOTECH_ERR_INVALID);
    MoTechSubViewportFit unset = {0};
    CHECK_EQ(motech_viewport_embed_pull_back(target, bay, 0.5f, 0, &unset), MOTECH_ERR_INVALID);
    CHECK(fit.scale_x == kept.scale_x && fit.offset_y == kept.offset_y);
}

static void test_embed_project(void) {
    const MoTechSubViewportFit fit = {0.5f, 0.25f, -1.0f, 2.0f};
    float in[16];
    float out[16];
    for (size_t i = 0; i < 16; i++) {
        in[i] = (float)(i + 1);
    }
    CHECK_EQ(motech_viewport_embed_project(&fit, in, out), MOTECH_OK);
    for (size_t c = 0; c < 16; c += 4) {
        CHECK_EQ(out[c], 0.5f * in[c] - in[c + 3]);
        CHECK_EQ(out[c + 1], 0.25f * in[c + 1] + 2.0f * in[c + 3]);
        CHECK(out[c + 2] == in[c + 2] && out[c + 3] == in[c + 3]);
    }
    /* in place gives the same matrix, and a refusal leaves it alone */
    float same[16];
    memcpy(same, in, sizeof same);
    CHECK_EQ(motech_viewport_embed_project(&fit, same, same), MOTECH_OK);
    for (size_t i = 0; i < 16; i++) {
        CHECK_EQ(same[i], out[i]);
    }
    for (size_t i = 0; i < 16; i++) {
        float bad[16];
        memcpy(bad, in, sizeof bad);
        bad[i] = i % 2 == 0 ? NAN : INFINITY;
        CHECK_EQ(motech_viewport_embed_project(&fit, bad, same), MOTECH_ERR_INVALID);
    }
    const MoTechSubViewportFit unset = {0};
    CHECK_EQ(motech_viewport_embed_project(&unset, in, same), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_embed_project(nullptr, in, same), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_embed_project(&fit, nullptr, same), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_embed_project(&fit, in, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(same[0], out[0]);
}

/* One frame of a bay: what it wants, whether that is ready, and what must follow. */
typedef struct BayFrame {
    uint64_t wanted;
    bool ready;
    MoTechBayPhase phase;
    uint64_t shown, released;
} BayFrame;

/* A page opens, the cursor moves twice, a reload comes in and the seat leaves. */
static void test_bay_never_goes_blank(void) {
    static const BayFrame FRAMES[] = {
        {1, false, MOTECH_BAY_PENDING, 0, 0}, {1, false, MOTECH_BAY_PENDING, 0, 0},
        {1, true, MOTECH_BAY_LIVE, 1, 0},     {1, true, MOTECH_BAY_LIVE, 1, 0},
        {2, false, MOTECH_BAY_HELD, 1, 0},    {3, false, MOTECH_BAY_HELD, 1, 0},
        {3, true, MOTECH_BAY_LIVE, 3, 1},     {4, false, MOTECH_BAY_HELD, 3, 0},
        {3, true, MOTECH_BAY_LIVE, 3, 0},     {5, true, MOTECH_BAY_LIVE, 5, 3},
        {0, false, MOTECH_BAY_VACANT, 0, 5},  {0, true, MOTECH_BAY_VACANT, 0, 0},
        {6, false, MOTECH_BAY_PENDING, 0, 0}, {6, true, MOTECH_BAY_LIVE, 6, 0}};
    MoTechViewportBay bay = {0};
    for (size_t i = 0; i < sizeof FRAMES / sizeof FRAMES[0]; i++) {
        const BayFrame *f = &FRAMES[i];
        MoTechBayContent wanted = {.id = f->wanted, .pull_scale = (float)f->wanted};
        uint64_t released = UINT64_MAX;
        CHECK_EQ(motech_viewport_bay_step(&bay, &wanted, f->ready, &released), MOTECH_OK);
        CHECK(bay.phase == f->phase && bay.shown.id == f->shown && released == f->released);
        /* held content keeps the framing it was shown with */
        CHECK_EQ(bay.shown.pull_scale, (float)f->shown);
    }
}

static void test_bay_refusals(void) {
    MoTechViewportBay bay = {0};
    const MoTechBayContent fighter = {.id = 8, .pull_anchor = 0.5f};
    uint64_t released = 0;
    CHECK_EQ(motech_viewport_bay_step(&bay, &fighter, true, &released), MOTECH_OK);
    /* a drain that drops the fighter on show is named in its first frame */
    released = 77;
    CHECK_EQ(motech_viewport_bay_step(&bay, &fighter, false, &released), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_viewport_bay_step(nullptr, &fighter, true, &released), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_bay_step(&bay, nullptr, true, &released), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_bay_step(&bay, &fighter, true, nullptr), MOTECH_ERR_INVALID);
    CHECK(bay.phase == MOTECH_BAY_LIVE && bay.shown.id == 8 && released == 77);
}

/* A page stays shut for a bay nobody stepped or filled, and an empty seat does not hold it. */
static void test_bays_ready(void) {
    static const struct {
        MoTechBayPhase phase;
        bool ready;
    } CASES[] = {{MOTECH_BAY_UNSET, false},
                 {MOTECH_BAY_VACANT, true},
                 {MOTECH_BAY_PENDING, false},
                 {MOTECH_BAY_HELD, true},
                 {MOTECH_BAY_LIVE, true}};
    MoTechViewportBay bays[3] = {{.phase = MOTECH_BAY_LIVE}, {0}, {.phase = MOTECH_BAY_VACANT}};
    for (size_t i = 0; i < sizeof CASES / sizeof CASES[0]; i++) {
        bool ready = !CASES[i].ready;
        bays[1].phase = CASES[i].phase;
        CHECK_EQ(motech_viewport_bays_ready(bays, 3, &ready), MOTECH_OK);
        CHECK_EQ(ready, CASES[i].ready);
    }
    bool ready = false;
    CHECK_EQ(motech_viewport_bays_ready(nullptr, 3, &ready), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_viewport_bays_ready(bays, 3, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(ready, false);
}

int main(void) {
    test_begin();
    test_grid_tiles_every_party();
    test_grid_paints_each_pixel_once();
    test_grid_is_the_nearest();
    test_grid_choices();
    test_grid_extremes();
    test_grid_refusals();
    test_flip();
    test_cover_splits();
    test_cover_edges();
    test_subview();
    test_embed_fit();
    test_embed_pull_back();
    test_embed_project();
    test_bay_never_goes_blank();
    test_bay_refusals();
    test_bays_ready();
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
