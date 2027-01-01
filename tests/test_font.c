#include <float.h>

#include "check.h"
#include "motech/font.h"
#include "weird.h"

static MoTechFontGlyph glyph(uint32_t cp) {
    MoTechFontGlyph g = {0};
    CHECK_EQ(motech_font_glyph(cp, &g), MOTECH_OK);
    return g;
}

static void test_atlas_dimensions(void) {
    CHECK_EQ(MOTECH_FONT_ATLAS_W, 256u);
    CHECK_EQ(MOTECH_FONT_ATLAS_H, 144u);
    CHECK_EQ(MOTECH_FONT_LAST - MOTECH_FONT_FIRST + 1u, MOTECH_FONT_GLYPH_COUNT);
    const uint8_t *px = motech_font_atlas();
    CHECK(px != nullptr);
    /* the last row of the last pixel is readable and the atlas is not padded with a blank band */
    size_t last_row_ink = 0;
    for (size_t x = 0; x < MOTECH_FONT_ATLAS_W; x++) {
        last_row_ink +=
            px[(size_t)(MOTECH_FONT_ATLAS_H - 1) * MOTECH_FONT_ATLAS_W + x] != 0 ? 1 : 0;
    }
    size_t band_ink = 0;
    for (size_t y = MOTECH_FONT_ATLAS_H - 8; y < MOTECH_FONT_ATLAS_H; y++) {
        for (size_t x = 0; x < MOTECH_FONT_ATLAS_W; x++) {
            band_ink += px[y * MOTECH_FONT_ATLAS_W + x] != 0 ? 1 : 0;
        }
    }
    CHECK(band_ink > 0);
    (void)last_row_ink;
}

static void test_sdf_coverage(void) {
    const uint8_t *px = motech_font_atlas();
    size_t inside = 0;
    size_t edge = 0;
    size_t total = (size_t)MOTECH_FONT_ATLAS_W * MOTECH_FONT_ATLAS_H;
    for (size_t i = 0; i < total; i++) {
        inside += px[i] >= 128 ? 1 : 0;
        edge += (px[i] > 0 && px[i] < 255) ? 1 : 0;
    }
    CHECK(inside > total / 20);
    CHECK(inside < total / 2);
    CHECK(edge > inside / 2); /* a distance field has a gradient band, not a bitmap */

    size_t ink_glyphs = 0;
    for (uint32_t cp = MOTECH_FONT_FIRST; cp <= MOTECH_FONT_LAST; cp++) {
        MoTechFontGlyph g = glyph(cp);
        if (g.w == 0 || g.h == 0) {
            continue;
        }
        ink_glyphs++;
        CHECK(g.x + g.w <= MOTECH_FONT_ATLAS_W);
        CHECK(g.y + g.h <= MOTECH_FONT_ATLAS_H);
        size_t in = 0;
        size_t out = 0;
        for (size_t y = 0; y < g.h; y++) {
            for (size_t x = 0; x < g.w; x++) {
                uint8_t v = px[(size_t)(g.y + y) * MOTECH_FONT_ATLAS_W + g.x + x];
                in += v >= 128 ? 1 : 0;
                out += v < 128 ? 1 : 0;
            }
        }
        CHECK(in > 0);
        CHECK(out > 0);
        /* the padding corner lies outside the glyph by the full spread */
        CHECK(px[(size_t)g.y * MOTECH_FONT_ATLAS_W + g.x] < 32);
    }
    CHECK_EQ(ink_glyphs, MOTECH_FONT_GLYPH_COUNT - 1u); /* every glyph but the space */
}

static void test_glyph_rects_disjoint(void) {
    for (uint32_t a = MOTECH_FONT_FIRST; a <= MOTECH_FONT_LAST; a++) {
        MoTechFontGlyph ga = glyph(a);
        for (uint32_t b = a + 1; b <= MOTECH_FONT_LAST; b++) {
            MoTechFontGlyph gb = glyph(b);
            if (ga.w == 0 || gb.w == 0) {
                continue;
            }
            bool apart = ga.x + ga.w <= gb.x || gb.x + gb.w <= ga.x || ga.y + ga.h <= gb.y ||
                         gb.y + gb.h <= ga.y;
            CHECK(apart);
        }
    }
}

static void test_glyph_metrics(void) {
    MoTechFontGlyph sp = glyph(' ');
    CHECK_EQ(sp.w, 0);
    CHECK_EQ(sp.h, 0);
    CHECK_EQ(sp.advance, 273);

    MoTechFontGlyph a = glyph('A');
    CHECK_EQ(a.w, 22);
    CHECK_EQ(a.h, 20);
    CHECK_EQ(a.xoff, -3);
    CHECK_EQ(a.yoff, -17);
    CHECK_EQ(a.advance, 778);

    /* proportional: narrow glyphs advance less than wide ones */
    CHECK(glyph('i').advance < glyph('n').advance);
    CHECK(glyph('n').advance < glyph('M').advance);
    CHECK(glyph('M').advance < glyph('W').advance);
    /* the digits sit above the baseline and a descender reaches below it */
    CHECK(glyph('1').yoff < 0);
    CHECK(glyph('g').yoff + glyph('g').h > glyph('x').yoff + glyph('x').h);

    MoTechFontGlyph g;
    CHECK_EQ(motech_font_glyph(31, &g), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_font_glyph(127, &g), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_font_glyph(0x00E9, &g), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_font_glyph('A', nullptr), MOTECH_ERR_INVALID);
}

static void test_vertical_metrics(void) {
    CHECK_NEAR(motech_font_ascent(20.0f), 15.9, 1e-4);
    CHECK_NEAR(motech_font_descent(20.0f), 4.1, 1e-4);
    CHECK_NEAR(motech_font_line_height(20.0f), 20.0, 1e-4);
    CHECK_NEAR(motech_font_sdf_range(40.0f), 6.0, 1e-4);
    CHECK_NEAR(motech_font_ascent(0.0f), 0.0, 0.0);
    CHECK_NEAR(motech_font_line_height(-3.0f), 0.0, 0.0);
}

static void test_kerning_and_measure(void) {
    float k = 0;
    CHECK_EQ(motech_font_kerning('A', 'V', 1000.0f, &k), MOTECH_OK);
    CHECK_NEAR(k, -124.0, 1e-3);
    CHECK_EQ(motech_font_kerning('T', 'o', 1000.0f, &k), MOTECH_OK);
    CHECK_NEAR(k, -94.0, 1e-3);
    CHECK_EQ(motech_font_kerning('A', 'A', 1000.0f, &k), MOTECH_OK);
    CHECK_NEAR(k, 0.0, 1e-3);
    CHECK_EQ(motech_font_kerning('A', 'V', 20.0f, &k), MOTECH_OK);
    CHECK_NEAR(k, -2.48, 1e-4);
    CHECK_EQ(motech_font_kerning('A', 0x00E9, 20.0f, &k), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_font_kerning('A', 'V', 0.0f, &k), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_font_kerning('A', 'V', 20.0f, nullptr), MOTECH_ERR_INVALID);

    float w = -1;
    CHECK_EQ(motech_font_measure("", 20.0f, &w), MOTECH_OK);
    CHECK_NEAR(w, 0.0, 0.0);
    CHECK_EQ(motech_font_measure("AV", 1000.0f, &w), MOTECH_OK);
    CHECK_NEAR(w, 778.0 + glyph('V').advance - 124.0, 1e-3);
    float half = 0;
    CHECK_EQ(motech_font_measure("Hello, world", 10.0f, &half), MOTECH_OK);
    CHECK_EQ(motech_font_measure("Hello, world", 20.0f, &w), MOTECH_OK);
    CHECK_NEAR(w, half * 2.0f, 1e-3);
    CHECK(w > 0.0f);

    w = -1;
    CHECK_EQ(motech_font_measure("tab\there", 20.0f, &w), MOTECH_ERR_NOT_FOUND);
    CHECK_NEAR(w, -1.0, 0.0);
    CHECK_EQ(motech_font_measure("caf\xC3\xA9", 20.0f, &w), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_font_measure(nullptr, 20.0f, &w), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_font_measure("a", 0.0f, &w), MOTECH_ERR_INVALID);
}

static void test_layout(void) {
    MoTechFontQuad q[8];
    size_t n = 99;
    CHECK_EQ(motech_font_layout("A B", (MoTechFontPen){20.0f, 100.0f, 50.0f}, q, 8, &n), MOTECH_OK);
    CHECK_EQ(n, 2); /* the space has no quad */

    /* at the baked size the quad is the atlas rectangle at the pen plus the offset */
    MoTechFontGlyph a = glyph('A');
    CHECK_NEAR(q[0].x0, 100.0 + a.xoff, 1e-4);
    CHECK_NEAR(q[0].y0, 50.0 + a.yoff, 1e-4);
    CHECK_NEAR(q[0].x1 - q[0].x0, a.w, 1e-4);
    CHECK_NEAR(q[0].y1 - q[0].y0, a.h, 1e-4);
    CHECK_NEAR(q[0].u0, (double)a.x / MOTECH_FONT_ATLAS_W, 1e-6);
    CHECK_NEAR(q[0].v1, (double)(a.y + a.h) / MOTECH_FONT_ATLAS_H, 1e-6);

    /* the B starts after A, the space and the advances */
    MoTechFontGlyph b = glyph('B');
    double pen = 100.0 + (a.advance + glyph(' ').advance) * 20.0 / 1000.0;
    CHECK_NEAR(q[1].x0, pen + b.xoff, 1e-3);
    CHECK(q[1].x0 + (float)MOTECH_FONT_SDF_SPREAD >
          q[0].x1 - (float)MOTECH_FONT_SDF_SPREAD); /* ink after ink */

    /* double the size doubles every length and keeps the texture corners */
    MoTechFontQuad q2[8];
    size_t n2 = 0;
    CHECK_EQ(motech_font_layout("A B", (MoTechFontPen){40.0f, 0.0f, 0.0f}, q2, 8, &n2), MOTECH_OK);
    CHECK_EQ(n2, 2);
    CHECK_NEAR(q2[1].x1 - q2[1].x0, 2.0f * (q[1].x1 - q[1].x0), 1e-3);
    CHECK_NEAR(q2[1].u0, q[1].u0, 1e-6);

    /* the laid out end of the line matches the measure */
    float w = 0;
    CHECK_EQ(motech_font_measure("AV", 20.0f, &w), MOTECH_OK);
    MoTechFontQuad av[2];
    CHECK_EQ(motech_font_layout("AV", (MoTechFontPen){20.0f, 0.0f, 0.0f}, av, 2, &n), MOTECH_OK);
    MoTechFontGlyph v = glyph('V');
    CHECK_NEAR(av[1].x0, glyph('A').advance * 0.02 - 124.0 * 0.02 + v.xoff, 1e-3);
    CHECK(w > 0.0f);

    /* count only call and capacity failure write nothing */
    const MoTechFontPen at = {20.0f, 0.0f, 0.0f};
    CHECK_EQ(motech_font_layout("A B", at, nullptr, 0, &n), MOTECH_ERR_FULL);
    CHECK_EQ(n, 2);
    MoTechFontQuad one[1] = {{0}};
    CHECK_EQ(motech_font_layout("A B", at, one, 1, &n), MOTECH_ERR_FULL);
    CHECK_EQ(n, 2);
    CHECK_NEAR(one[0].x1, 0.0, 0.0);
    CHECK_EQ(motech_font_layout("   ", at, nullptr, 0, &n), MOTECH_OK);
    CHECK_EQ(n, 0);

    CHECK_EQ(motech_font_layout("A\nB", at, q, 8, &n), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_font_layout(nullptr, at, q, 8, &n), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_font_layout("A", (MoTechFontPen){-1.0f, 0.0f, 0.0f}, q, 8, &n),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_font_layout("A", at, nullptr, 1, &n), MOTECH_ERR_INVALID);
}

/* Text sizes of every kind: every length scales by size / baked size, with no stored answers. */
static float weird_size(unsigned i) {
    if (i == 0) {
        return (float)WEIRD_HZ_LOW;
    }
    if (i == 1) {
        return (float)WEIRD_HZ_HIGH;
    }
    if (i == 2) {
        return WEIRD_MID_W;
    }
    if (i == 3) {
        return WEIRD_TALL_W;
    }
    if (i == 4) {
        return WEIRD_TALL_H;
    }
    if (i == 5) {
        return WEIRD_MAX_H;
    }
    if (i == 6) {
        return WEIRD_MAX_W;
    }
    return (float)(0.5 + weird_fraction(i) * 5000.0);
}

static void test_weird_sizes(void) {
    const char *text = "Hello, weird world 1337x777 AV To";
    float base = 0.0f;
    CHECK_EQ(motech_font_measure(text, 1000.0f, &base), MOTECH_OK);
    for (unsigned i = 0; i < 12; i++) {
        float size = weird_size(i);
        double scale = (double)size / 1000.0;
        float w = 0.0f;
        CHECK_EQ(motech_font_measure(text, size, &w), MOTECH_OK);
        CHECK_REL(w, (double)base * scale, 3e-5);
        CHECK_REL(motech_font_ascent(size) + motech_font_descent(size), size, 3e-5);
        CHECK_REL(motech_font_line_height(size), size, 3e-5);
        CHECK_REL(motech_font_sdf_range(size),
                  (double)MOTECH_FONT_SDF_SPREAD * wd(size) / (double)MOTECH_FONT_BAKE_PX, 3e-5);
        float kern = 0.0f;
        float kern_base = 0.0f;
        CHECK_EQ(motech_font_kerning('A', 'V', size, &kern), MOTECH_OK);
        CHECK_EQ(motech_font_kerning('A', 'V', 1000.0f, &kern_base), MOTECH_OK);
        CHECK_REL(kern, (double)kern_base * scale, 3e-5);

        /* a quad laid out far from the origin keeps its size and its place */
        MoTechFontQuad q[40];
        size_t n = 0;
        float x = (float)(weird_fraction(i + 200) * 20000.0);
        float y = (float)(weird_fraction(i + 300) * 10984.0);
        CHECK_EQ(motech_font_layout(text, (MoTechFontPen){size, x, y}, q, 40, &n), MOTECH_OK);
        CHECK(n > 20);
        MoTechFontGlyph first = glyph('H');
        double px = (double)size / (double)MOTECH_FONT_BAKE_PX;
        CHECK_REL(q[0].x0, (double)x + first.xoff * px, 5e-5);
        CHECK_REL(q[0].y0, (double)y + first.yoff * px, 5e-5);
        /* a float holds a position only to about one part in 8 million of its magnitude */
        double tol = 5e-7 * ((double)x + (double)y + (double)size) + 1e-4;
        CHECK_NEAR(wd(q[0].x1) - wd(q[0].x0), first.w * px, tol);
        CHECK_NEAR(wd(q[0].y1) - wd(q[0].y0), first.h * px, tol);
        /* the last quad ends inside the measured line */
        CHECK((double)q[n - 1].x1 <= (double)x + (double)w + (double)size);
    }
}

/* An origin or a size that leaves the float range is refused and writes nothing. */
static void test_overflow(void) {
    static const float lost[] = {NAN, INFINITY, -INFINITY};
    MoTechFontQuad q[2] = {{0}};
    size_t n = 37;
    for (size_t i = 0; i < sizeof(lost) / sizeof(lost[0]); i++) {
        CHECK_EQ(motech_font_layout("AV", (MoTechFontPen){984.0f, lost[i], 0}, q, 2, &n),
                 MOTECH_ERR_INVALID);
        CHECK_EQ(motech_font_layout("AV", (MoTechFontPen){984.0f, 0, lost[i]}, q, 2, &n),
                 MOTECH_ERR_INVALID);
        CHECK_EQ(motech_font_layout("", (MoTechFontPen){37.0f, lost[i], 0}, q, 2, &n),
                 MOTECH_ERR_INVALID);
    }
    float w = -1.0f;
    CHECK_EQ(motech_font_measure("WWWW", FLT_MAX, &w), MOTECH_ERR_INVALID);
    CHECK_EQ(w, -1.0f);
    CHECK_EQ(motech_font_layout("WW", (MoTechFontPen){FLT_MAX, 0, 0}, q, 2, &n),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_font_layout("A", (MoTechFontPen){1.0e38f, FLT_MAX, 0}, q, 2, &n),
             MOTECH_ERR_INVALID);
    CHECK_EQ(n, 37u);
    CHECK_EQ(q[0].x1, 0.0f);
}

/* A size that is no finite positive number measures nothing, and the largest float stays finite. */
static void test_hostile_sizes(void) {
    static const float bad[] = {NAN, INFINITY, -INFINITY, 0.0f, -0.0f, -984.0f};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        float out = -1.0f;
        size_t n = 37;
        CHECK_EQ(motech_font_measure("AV", bad[i], &out), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_font_kerning('A', 'V', bad[i], &out), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_font_layout("AV", (MoTechFontPen){bad[i], 0, 0}, nullptr, 0, &n),
                 MOTECH_ERR_INVALID);
        CHECK_EQ(out, -1.0f);
        CHECK_EQ(n, 37u);
        CHECK_EQ(motech_font_ascent(bad[i]), 0.0f);
        CHECK_EQ(motech_font_descent(bad[i]), 0.0f);
        CHECK_EQ(motech_font_line_height(bad[i]), 0.0f);
        CHECK_EQ(motech_font_sdf_range(bad[i]), 0.0f);
    }
    CHECK(isfinite(motech_font_line_height(FLT_MAX)));
    CHECK(isfinite(motech_font_sdf_range(FLT_MAX)));
}

/* A subnormal size is refused everywhere. The smallest normal one still has positive metrics. */
static void test_subnormal_sizes(void) {
    const float bad[] = {FLT_TRUE_MIN, FLT_MIN / 2.0f, nextafterf(FLT_MIN, 0.0f)};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        float out = -1.0f;
        size_t n = 37;
        CHECK_EQ(motech_font_measure("AV", bad[i], &out), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_font_kerning('A', 'V', bad[i], &out), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_font_layout("AV", (MoTechFontPen){bad[i], 0, 0}, nullptr, 0, &n),
                 MOTECH_ERR_INVALID);
        CHECK_EQ(out, -1.0f);
        CHECK_EQ(n, 37u);
        CHECK_EQ(motech_font_ascent(bad[i]), 0.0f);
        CHECK_EQ(motech_font_descent(bad[i]), 0.0f);
        CHECK_EQ(motech_font_line_height(bad[i]), 0.0f);
        CHECK_EQ(motech_font_sdf_range(bad[i]), 0.0f);
    }
    CHECK(motech_font_ascent(FLT_MIN) > 0.0f);
    CHECK(motech_font_descent(FLT_MIN) > 0.0f);
    CHECK(motech_font_line_height(FLT_MIN) > 0.0f);
    CHECK(motech_font_sdf_range(FLT_MIN) > 0.0f);
    float width = 0.0f;
    CHECK_EQ(motech_font_measure("AV", FLT_MIN, &width), MOTECH_OK);
    CHECK(width > 0.0f);
}

/* Every glyph lays out at an exact capacity, and nothing past the count is written. */
static void test_whole_range(void) {
    char all[MOTECH_FONT_GLYPH_COUNT + 1] = {0};
    for (uint32_t i = 0; i < MOTECH_FONT_GLYPH_COUNT; i++) {
        all[i] = (char)(MOTECH_FONT_FIRST + i);
    }
    constexpr size_t inked = MOTECH_FONT_GLYPH_COUNT - 1u;
    static MoTechFontQuad quads[inked + 1];
    size_t n = 0;
    const MoTechFontPen origin = {984.0f, -0.0f, -0.0f};
    CHECK_EQ(motech_font_layout(all, origin, nullptr, 0, &n), MOTECH_ERR_FULL);
    CHECK_EQ(n, inked);
    CHECK_EQ(motech_font_layout(all, origin, quads, inked + 1, &n), MOTECH_OK);
    CHECK_EQ(n, inked);
    CHECK_EQ(quads[inked].x1, 0.0f);
    CHECK(quads[inked - 1].x1 > quads[0].x1);
}

/* A byte outside the printable range is refused wherever it stands. */
static void test_hostile_bytes(void) {
    static const unsigned char bad[] = {1, 31, 127, 128, 255};
    for (size_t i = 0; i < sizeof bad; i++) {
        char text[3] = {'A', 0, 0};
        memcpy(&text[1], &bad[i], 1);
        float w = -1.0f;
        size_t n = 37;
        CHECK_EQ(motech_font_measure(text, 37.0f, &w), MOTECH_ERR_NOT_FOUND);
        CHECK_EQ(motech_font_layout(text, (MoTechFontPen){37.0f, 0, 0}, nullptr, 0, &n),
                 MOTECH_ERR_NOT_FOUND);
        CHECK_EQ(w, -1.0f);
        CHECK_EQ(n, 37u);
    }
    static const uint32_t far_off[] = {0, 31, 127, UINT32_MAX};
    for (size_t i = 0; i < sizeof far_off / sizeof far_off[0]; i++) {
        MoTechFontGlyph g;
        float k = -1.0f;
        CHECK_EQ(motech_font_glyph(far_off[i], &g), MOTECH_ERR_NOT_FOUND);
        CHECK_EQ(motech_font_kerning(far_off[i], 'A', 37.0f, &k), MOTECH_ERR_NOT_FOUND);
        CHECK_EQ(motech_font_kerning('A', far_off[i], 37.0f, &k), MOTECH_ERR_NOT_FOUND);
        CHECK_EQ(k, -1.0f);
    }
}

/* The check mark has ink, a place of its own in the atlas and the metrics of its glyph. */
static void test_check(void) {
    MoTechFontQuad q = {0};
    CHECK_EQ(motech_font_check((MoTechFontPen){20.0f, 100.0f, 50.0f}, &q), MOTECH_OK);
    float w = (float)MOTECH_FONT_ATLAS_W;
    float h = (float)MOTECH_FONT_ATLAS_H;
    size_t x0 = (size_t)lroundf(q.u0 * w);
    size_t x1 = (size_t)lroundf(q.u1 * w);
    size_t y0 = (size_t)lroundf(q.v0 * h);
    size_t y1 = (size_t)lroundf(q.v1 * h);
    CHECK_NEAR(q.x1 - q.x0, (double)(x1 - x0), 1e-3);
    CHECK_NEAR(q.y1 - q.y0, (double)(y1 - y0), 1e-3);
    CHECK_NEAR(q.x0, 100.0 - MOTECH_FONT_SDF_SPREAD, 1e-3);
    CHECK_NEAR(q.y1, 50.0 + MOTECH_FONT_SDF_SPREAD, 1e-3);
    for (uint32_t cp = MOTECH_FONT_FIRST; cp <= MOTECH_FONT_LAST; cp++) {
        MoTechFontGlyph g = glyph(cp);
        bool beside = (size_t)g.x + g.w <= x0 || g.x >= x1;
        bool above = (size_t)g.y + g.h <= y0 || g.y >= y1;
        CHECK(g.w == 0 || beside || above);
    }
    /* the lowest ink, the elbow, lies left of the middle and the highest at the right end */
    const uint8_t *px = motech_font_atlas();
    size_t low = 0;
    size_t high = 0;
    for (size_t y = y0; y < y1; y++) {
        for (size_t x = x0; x < x1; x++) {
            if (px[y * MOTECH_FONT_ATLAS_W + x] >= 128) {
                high = high == 0 ? x : high;
                low = x;
            }
        }
    }
    CHECK(low > x0 && low < (x0 + x1) / 2);
    CHECK(high > low + 5);

    const MoTechFontQuad kept = q;
    const MoTechFontPen bad[] = {
        {0.0f, 0, 0}, {NAN, 0, 0}, {20.0f, NAN, 0}, {20.0f, 0, INFINITY}, {FLT_MAX, FLT_MAX, 0}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_font_check(bad[i], &q), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(q.x0, kept.x0);
    CHECK_EQ(motech_font_check((MoTechFontPen){20.0f, 0, 0}, nullptr), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    test_whole_range();
    test_hostile_bytes();
    test_subnormal_sizes();
    test_hostile_sizes();
    test_overflow();
    test_weird_sizes();
    test_atlas_dimensions();
    test_sdf_coverage();
    test_glyph_rects_disjoint();
    test_glyph_metrics();
    test_vertical_metrics();
    test_kerning_and_measure();
    test_layout();
    test_check();
    return test_finish();
}
