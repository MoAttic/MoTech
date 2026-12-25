#include <float.h>
#include <limits.h>

#include "check.h"
#include "motech/ui_region.h"

/* Surfaces and clock rates that match no common screen or display. */
static const float SURFACES[][2] = {{20000, 10984}, {1337, 777}, {419, 1999}};
static const int RATES_HZ[] = {37, 984};

static void check_rect(MoTechRect r, float x, float y, float w, float h) {
    CHECK_NEAR(r.x, x, 1e-2);
    CHECK_NEAR(r.y, y, 1e-2);
    CHECK_NEAR(r.w, w, 1e-2);
    CHECK_NEAR(r.h, h, 1e-2);
}

static MoTechUiRegionSlots place(MoTechUiRegion region, MoTechRect cell,
                                 MoTechUiRegionPolicy policy, float w, float h) {
    MoTechUiRegionSlots s = {0};
    CHECK_EQ(motech_ui_region_place(region, cell, (MoTechUiRegionContent){policy, w, h}, &s),
             MOTECH_OK);
    return s;
}

static void test_fixed(void) {
    MoTechRect cell = {100, 200, 60, 40};
    MoTechUiRegionSlots s = place(MOTECH_UI_REGION_TOP_LEFT, cell, MOTECH_UI_REGION_FIXED, 20, 10);
    check_rect(s.first, 100, 200, 20, 10);
    s = place(MOTECH_UI_REGION_BOTTOM_RIGHT, cell, MOTECH_UI_REGION_FIXED, 20, 10);
    check_rect(s.first, 140, 230, 20, 10);
    s = place(MOTECH_UI_REGION_CENTER, cell, MOTECH_UI_REGION_FIXED, 20, 10);
    check_rect(s.first, 120, 215, 20, 10);
    CHECK_EQ(s.columns, 1);
    CHECK_EQ(s.rows, 1);
    /* too large: shrinks evenly and never leaves the cell */
    s = place(MOTECH_UI_REGION_TOP, cell, MOTECH_UI_REGION_FIXED, 120, 40);
    check_rect(s.first, 100, 200, 60, 20);
}

static void test_fill_and_stretch(void) {
    MoTechRect cell = {0, 0, 300, 100};
    MoTechUiRegionSlots s = place(MOTECH_UI_REGION_CENTER, cell, MOTECH_UI_REGION_FILL, 10, 10);
    check_rect(s.first, 100, 0, 100, 100);
    s = place(MOTECH_UI_REGION_RIGHT, cell, MOTECH_UI_REGION_FILL, 10, 10);
    check_rect(s.first, 200, 0, 100, 100);
    s = place(MOTECH_UI_REGION_CENTER, cell, MOTECH_UI_REGION_STRETCH, 10, 10);
    check_rect(s.first, 0, 0, 300, 100);
    CHECK_EQ(s.columns, 1);
}

static void test_repeat(void) {
    MoTechRect cell = {10, 20, 105, 50};
    MoTechUiRegionSlots s = place(MOTECH_UI_REGION_TOP, cell, MOTECH_UI_REGION_REPEAT, 20, 20);
    CHECK_EQ(s.columns, 5);
    CHECK_EQ(s.rows, 2);
    check_rect(s.first, 12.5f, 25, 20, 20);
    MoTechRect last = {0};
    CHECK_EQ(motech_ui_region_slot(&s, 4, 1, &last), MOTECH_OK);
    check_rect(last, 92.5f, 45, 20, 20);
    s = place(MOTECH_UI_REGION_LEFT, cell, MOTECH_UI_REGION_REPEAT, 210, 100);
    CHECK_EQ(s.columns, 1);
    CHECK_EQ(s.rows, 1);
    check_rect(s.first, 10, 20, 105, 50);
}

static void test_grid_widens_in_pairs(void) {
    MoTechUiRegionGrid grid = {100, 100, 10, 2, 1};
    MoTechUiRegionSlots s = {0};
    /* one more column would fit, but not one on each side */
    CHECK_EQ(motech_ui_region_grid((MoTechRect){0, 0, 420, 100}, grid, &s), MOTECH_OK);
    CHECK_EQ(s.columns, 2);
    check_rect(s.first, 105, 0, 100, 100);
    CHECK_EQ(motech_ui_region_grid((MoTechRect){0, 0, 430, 100}, grid, &s), MOTECH_OK);
    CHECK_EQ(s.columns, 4);
    check_rect(s.first, 0, 0, 100, 100);
    CHECK_EQ(motech_ui_region_grid((MoTechRect){0, 0, 210, 540}, grid, &s), MOTECH_OK);
    CHECK_EQ(s.columns, 2);
    CHECK_EQ(s.rows, 5);
    /* the fewest slots do not fit: they shrink with their gap */
    CHECK_EQ(motech_ui_region_grid((MoTechRect){0, 0, 105, 100}, grid, &s), MOTECH_OK);
    CHECK_EQ(s.columns, 2);
    check_rect(s.first, 0, 25, 50, 50);
    CHECK_NEAR(s.step_x, 55, 1e-3);
}

static void check_inside(MoTechRect cell, const MoTechUiRegionSlots *s) {
    MoTechRect a = {0};
    MoTechRect b = {0};
    CHECK_EQ(motech_ui_region_slot(s, 0, 0, &a), MOTECH_OK);
    CHECK_EQ(motech_ui_region_slot(s, s->columns - 1, s->rows - 1, &b), MOTECH_OK);
    double slack = 1e-2;
    double left = (double)a.x - (double)cell.x;
    double top = (double)a.y - (double)cell.y;
    double right = (double)cell.x + (double)cell.w - (double)b.x - (double)b.w;
    double bottom = (double)cell.y + (double)cell.h - (double)b.y - (double)b.h;
    CHECK(left >= -slack && top >= -slack && right >= -slack && bottom >= -slack);
    /* equal margins on both sides */
    CHECK_NEAR(left, right, slack);
    CHECK_NEAR(top, bottom, slack);
}

static void test_surfaces(void) {
    for (size_t i = 0; i < sizeof SURFACES / sizeof SURFACES[0]; i++) {
        float w = SURFACES[i][0];
        float h = SURFACES[i][1];
        float unit = fminf(w, h);
        float edge = unit * 0.125f;
        MoTechRect r[MOTECH_UI_REGION_COUNT];
        CHECK_EQ(motech_ui_region_layout(w, h, (MoTechInsets){edge, edge, edge, edge}, r),
                 MOTECH_OK);
        check_rect(r[MOTECH_UI_REGION_CENTER], edge, edge, w - 2 * edge, h - 2 * edge);
        check_rect(r[MOTECH_UI_REGION_BOTTOM_RIGHT], w - edge, h - edge, edge, edge);
        MoTechUiRegionGrid grid = {unit * 0.2f, unit * 0.2f, unit * 0.01f, 3, 3};
        MoTechUiRegionSlots s = {0};
        CHECK_EQ(motech_ui_region_grid(r[MOTECH_UI_REGION_CENTER], grid, &s), MOTECH_OK);
        CHECK_EQ((s.columns - grid.min_columns) % 2, 0);
        CHECK_EQ((s.rows - grid.min_rows) % 2, 0);
        CHECK(w > h ? s.columns >= s.rows : s.rows >= s.columns);
        check_inside(r[MOTECH_UI_REGION_CENTER], &s);
        for (int id = 0; id < MOTECH_UI_REGION_COUNT; id++) {
            s = place((MoTechUiRegion)id, r[id], MOTECH_UI_REGION_REPEAT, edge, edge * 0.5f);
            check_inside(r[id], &s);
        }
    }
}

/* A border that eases at any rate lands on the same layout. */
static void test_rates(void) {
    for (size_t i = 0; i < sizeof RATES_HZ / sizeof RATES_HZ[0]; i++) {
        float edge = 0.0f;
        for (int frame = 0; frame < RATES_HZ[i]; frame++) {
            edge = motech_ui_approach(edge, 50.0f, 100.0f, 1.0 / RATES_HZ[i]);
        }
        MoTechRect r[MOTECH_UI_REGION_COUNT];
        CHECK_EQ(motech_ui_region_layout(1337, 777, (MoTechInsets){edge, edge, edge, edge}, r),
                 MOTECH_OK);
        check_rect(r[MOTECH_UI_REGION_CENTER], 50, 50, 1237, 677);
    }
}

static void test_layout_refusals(void) {
    MoTechRect r[MOTECH_UI_REGION_COUNT] = {{7, 7, 7, 7}};
    MoTechInsets none = {0, 0, 0, 0};
    const float bad[] = {0.0f, -1.0f, (float)NAN, (float)INFINITY};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_ui_region_layout(bad[i], 100, none, r), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_ui_region_layout(100, bad[i], none, r), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_ui_region_layout(100, 100, (MoTechInsets){-1, 0, 0, 0}, r), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_region_layout(100, 100, (MoTechInsets){0, (float)NAN, 0, 0}, r),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_region_layout(100, 100, (MoTechInsets){0, 0, (float)INFINITY, 0}, r),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_region_layout(100, 100, none, nullptr), MOTECH_ERR_INVALID);
    check_rect(r[0], 7, 7, 7, 7);
    /* borders wider than the surface shrink together */
    CHECK_EQ(motech_ui_region_layout(100, 100, (MoTechInsets){FLT_MAX, 0, FLT_MAX, 0}, r),
             MOTECH_OK);
    CHECK_NEAR(r[MOTECH_UI_REGION_CENTER].w, 0, 1e-3);
}

static void test_place_refusals(void) {
    MoTechRect cell = {0, 0, 100, 100};
    MoTechUiRegionContent ok = {MOTECH_UI_REGION_FIXED, 10, 10};
    MoTechUiRegionSlots s = {.columns = 9};
    const MoTechRect cells[] = {{(float)NAN, 0, 1, 1},
                                {0, (float)INFINITY, 1, 1},
                                {0, 0, -1, 1},
                                {0, 0, 1, (float)NAN},
                                {FLT_MAX, 0, FLT_MAX, 1}};
    for (size_t i = 0; i < sizeof cells / sizeof cells[0]; i++) {
        CHECK_EQ(motech_ui_region_place(MOTECH_UI_REGION_TOP, cells[i], ok, &s),
                 MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_ui_region_place(MOTECH_UI_REGION_COUNT, cell, ok, &s), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_region_place((MoTechUiRegion)-1, cell, ok, &s), MOTECH_ERR_INVALID);
    MoTechUiRegionContent bad = ok;
    bad.policy = (MoTechUiRegionPolicy)(MOTECH_UI_REGION_STRETCH + 1);
    CHECK_EQ(motech_ui_region_place(MOTECH_UI_REGION_TOP, cell, bad, &s), MOTECH_ERR_INVALID);
    bad = ok;
    bad.w = 0.0f;
    CHECK_EQ(motech_ui_region_place(MOTECH_UI_REGION_TOP, cell, bad, &s), MOTECH_ERR_INVALID);
    bad = ok;
    bad.h = (float)INFINITY;
    CHECK_EQ(motech_ui_region_place(MOTECH_UI_REGION_TOP, cell, bad, &s), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_region_place(MOTECH_UI_REGION_TOP, cell, ok, nullptr), MOTECH_ERR_INVALID);
    MoTechUiRegionContent dust = {MOTECH_UI_REGION_REPEAT, 1e-30f, 1e-30f};
    CHECK_EQ(motech_ui_region_place(MOTECH_UI_REGION_TOP, cell, dust, &s), MOTECH_ERR_FULL);
    CHECK_EQ(s.columns, 9);
    s = place(MOTECH_UI_REGION_TOP, (MoTechRect){5, 5, 0, 100}, MOTECH_UI_REGION_FILL, 1, 1);
    CHECK_EQ(s.columns, 0);
    CHECK_EQ(s.rows, 0);
}

static void test_grid_refusals(void) {
    MoTechRect cell = {0, 0, 100, 100};
    MoTechUiRegionSlots s = {.columns = 9};
    const MoTechUiRegionGrid bad[] = {{0, 1, 0, 1, 1},  {1, (float)NAN, 0, 1, 1},
                                      {1, 1, -1, 1, 1}, {1, 1, (float)INFINITY, 1, 1},
                                      {1, 1, 0, 0, 1},  {1, 1, 0, 1, INT_MAX}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_ui_region_grid(cell, bad[i], &s), MOTECH_ERR_INVALID);
    }
    MoTechUiRegionGrid ok = {10, 10, 0, 1, 1};
    CHECK_EQ(motech_ui_region_grid((MoTechRect){0, 0, -1, 1}, ok, &s), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_region_grid(cell, ok, nullptr), MOTECH_ERR_INVALID);
    MoTechUiRegionGrid dust = {1e-30f, 1e-30f, 0, 1, 1};
    CHECK_EQ(motech_ui_region_grid(cell, dust, &s), MOTECH_ERR_FULL);
    CHECK_EQ(s.columns, 9);
    CHECK_EQ(motech_ui_region_grid((MoTechRect){0, 0, 100, 0}, ok, &s), MOTECH_OK);
    CHECK_EQ(s.columns, 0);

    MoTechRect out = {7, 7, 7, 7};
    CHECK_EQ(motech_ui_region_slot(&s, 0, 0, &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_ui_region_grid(cell, ok, &s), MOTECH_OK);
    CHECK_EQ(motech_ui_region_slot(&s, -1, 0, &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_ui_region_slot(&s, 0, s.rows, &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_ui_region_slot(nullptr, 0, 0, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_region_slot(&s, 0, 0, nullptr), MOTECH_ERR_INVALID);
    s.step_x = (float)INFINITY;
    CHECK_EQ(motech_ui_region_slot(&s, 1, 0, &out), MOTECH_ERR_INVALID);
    check_rect(out, 7, 7, 7, 7);
}

/* Every slot of a run reads back. */
static void check_readable(const MoTechUiRegionSlots *s) {
    CHECK(s->columns >= 1 && s->rows >= 1);
    for (int column = 0; column < s->columns; column++) {
        for (int row = 0; row < s->rows; row++) {
            MoTechRect r = {0};
            CHECK_EQ(motech_ui_region_slot(s, column, row, &r), MOTECH_OK);
        }
    }
}

/* At the largest float, rounding must not make the module refuse its own cells and slots. */
static void test_largest_float(void) {
    /* just under half a float step of FLT_MAX, so the center width rounds up to all of it */
    static const float borders[] = {0.0f, 1e31f, 3e31f, FLT_MAX / 3.0f};
    MoTechUiRegionContent dot = {MOTECH_UI_REGION_FIXED, 10, 10};
    for (size_t i = 0; i < sizeof borders / sizeof borders[0]; i++) {
        MoTechRect r[MOTECH_UI_REGION_COUNT];
        MoTechInsets in = {borders[i], borders[i], 0, 0};
        CHECK_EQ(motech_ui_region_layout(FLT_MAX, FLT_MAX, in, r), MOTECH_OK);
        for (int id = 0; id < MOTECH_UI_REGION_COUNT; id++) {
            MoTechUiRegionSlots s = {0};
            CHECK_EQ(motech_ui_region_place((MoTechUiRegion)id, r[id], dot, &s), MOTECH_OK);
        }
    }
    MoTechRect all = {0, 0, FLT_MAX, FLT_MAX};
    MoTechUiRegionSlots s =
        place(MOTECH_UI_REGION_BOTTOM_RIGHT, all, MOTECH_UI_REGION_FIXED, 10, 10);
    check_readable(&s);
    for (int parts = 1; parts <= 24; parts++) {
        float side = FLT_MAX / (float)parts;
        s = place(MOTECH_UI_REGION_CENTER, all, MOTECH_UI_REGION_REPEAT, side, side);
        check_readable(&s);
        MoTechUiRegionGrid grid = {side, side, side / 7.0f, 1, 1};
        CHECK_EQ(motech_ui_region_grid(all, grid, &s), MOTECH_OK);
        check_readable(&s);
    }
}

/* The smallest surfaces still cut and place, and an empty one holds nothing. */
static void test_smallest_surfaces(void) {
    MoTechRect r[MOTECH_UI_REGION_COUNT];
    CHECK_EQ(motech_ui_region_layout(1, 1, (MoTechInsets){5, 5, 5, 5}, r), MOTECH_OK);
    MoTechUiRegionSlots s =
        place(MOTECH_UI_REGION_CENTER, r[MOTECH_UI_REGION_CENTER], MOTECH_UI_REGION_FILL, 4, 4);
    CHECK_EQ(s.columns, 0);
    s = place(MOTECH_UI_REGION_TOP_LEFT, r[MOTECH_UI_REGION_TOP_LEFT], MOTECH_UI_REGION_FILL, 4, 4);
    check_rect(s.first, 0, 0, 0.5f, 0.5f);
    CHECK_EQ(motech_ui_region_layout(0, 0, (MoTechInsets){0, 0, 0, 0}, r), MOTECH_ERR_INVALID);
}

/* A side that shrinks below the smallest float, and a slot past the largest one, are refused. */
static void test_out_of_float_range(void) {
    MoTechUiRegionSlots s = {.columns = 9};
    const MoTechRect sliver = {0, 0, FLT_TRUE_MIN, 100};
    const MoTechUiRegionContent wide = {MOTECH_UI_REGION_FILL, 1e30f, 1.0f};
    CHECK_EQ(motech_ui_region_place(MOTECH_UI_REGION_CENTER, sliver, wide, &s), MOTECH_ERR_INVALID);
    CHECK_EQ(s.columns, 9);

    s = (MoTechUiRegionSlots){
        .first = {0, 0, 1, 1}, .step_x = FLT_MAX, .step_y = FLT_MAX, .columns = 3, .rows = 3};
    MoTechRect out = {7, 7, 7, 7};
    CHECK_EQ(motech_ui_region_slot(&s, 2, 0, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_region_slot(&s, 0, 2, &out), MOTECH_ERR_INVALID);
    check_rect(out, 7, 7, 7, 7);
}

int main(void) {
    test_begin();
    test_out_of_float_range();
    test_fixed();
    test_fill_and_stretch();
    test_repeat();
    test_grid_widens_in_pairs();
    test_surfaces();
    test_rates();
    test_layout_refusals();
    test_place_refusals();
    test_grid_refusals();
    test_largest_float();
    test_smallest_surfaces();
    return test_finish();
}
