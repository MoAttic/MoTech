#include <float.h>

#include "check.h"
#include "motech/font.h"
#include "rom_catalog.h"
#include "weird.h"

/* Every code of a caller's catalog is found by its own spelling, with the caller's strings. */
static void test_caller_codes(void) {
    CHECK_EQ(motech_rom_catalog_check(&TEST_CATALOG), MOTECH_OK);
    for (int k = 0; k < (int)MOTECH_ROM_KIND_COUNT; k++) {
        const MoTechRomCodeTable *table = &TEST_CATALOG.tables[k];
        for (size_t i = 0; i < table->count; i++) {
            MoTechRomCode found = {0};
            CHECK_EQ(
                motech_rom_code_find(&TEST_CATALOG, (MoTechRomKind)k, table->codes[i].code, &found),
                MOTECH_OK);
            CHECK(found.code == table->codes[i].code && found.label == table->codes[i].label);
        }
    }
}

/* A catalog with a bad platform table is refused by every call, which then writes nothing. */
static void check_bad_table(MoTechRomCodeTable table, int status) {
    MoTechRomCatalog bad = TEST_CATALOG;
    bad.tables[MOTECH_ROM_PLATFORM] = table;
    MoTechRomCode out = {0};
    MoTechRomScreen s = {.safe = {.w = 3.0f}};
    CHECK_EQ(motech_rom_catalog_check(&bad), status);
    CHECK_EQ(motech_rom_code_find(&bad, MOTECH_ROM_REGION, "R", &out), status);
    CHECK_EQ(motech_rom_screen_layout(&bad, WEIRD_MID_W, WEIRD_MID_H, &s), status);
    CHECK(out.code == nullptr);
    CHECK_EQ(s.safe.w, 3.0f);
}

static void check_bad_entry(const char *code, const char *label) {
    const MoTechRomCode entry = {code, label};
    check_bad_table((MoTechRomCodeTable){&entry, 1}, MOTECH_ERR_INVALID);
}

static void test_bad_catalogs(void) {
    check_bad_table((MoTechRomCodeTable){nullptr, 0}, MOTECH_ERR_INVALID);
    check_bad_table((MoTechRomCodeTable){nullptr, 1}, MOTECH_ERR_INVALID);
    check_bad_table((MoTechRomCodeTable){TEST_PLATFORMS, 0}, MOTECH_ERR_INVALID);
    check_bad_entry(nullptr, "label");
    check_bad_entry("", "label");
    check_bad_entry("EIGHTLEN", "label");
    check_bad_entry("A\n", "label");
    check_bad_entry("\x7f", "label");
    check_bad_entry("A", nullptr);
    check_bad_entry("A", "");
    static const MoTechRomCode twice[] = {{"A", "one"}, {"A", "two"}};
    check_bad_table((MoTechRomCodeTable){twice, 2}, MOTECH_ERR_INVALID);
    static const MoTechRomCode wide[] = {{"AAAAAAA", "a"}, {"BBBBBBB", "b"}, {"CCCCCCC", "c"},
                                         {"DDDDDDD", "d"}, {"EEEEEEE", "e"}, {"FFFFFFF", "f"},
                                         {"GGGGGGG", "g"}};
    check_bad_table((MoTechRomCodeTable){wide, 7}, MOTECH_ERR_FULL);
    CHECK_EQ(motech_rom_catalog_check(nullptr), MOTECH_ERR_INVALID);
    MoTechRomScreen s = {0};
    CHECK_EQ(motech_rom_screen_layout(nullptr, WEIRD_MID_W, WEIRD_MID_H, &s), MOTECH_ERR_INVALID);
}

/* A kind that no enumerator names, as a caller with a corrupt field would pass it. */
static MoTechRomKind raw_kind(int raw) {
    static_assert(sizeof(MoTechRomKind) == sizeof raw, "the kind has the size of an int");
    MoTechRomKind kind = MOTECH_ROM_PLATFORM;
    memcpy(&kind, &raw, sizeof kind);
    return kind;
}

static int find(MoTechRomKind kind, const char *code, MoTechRomCode *out) {
    return motech_rom_code_find(&TEST_CATALOG, kind, code, out);
}

static void test_hostile_codes(void) {
    MoTechRomCode out = {0};
    CHECK_EQ(find(MOTECH_ROM_REGION, nullptr, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(find(MOTECH_ROM_REGION, "", &out), MOTECH_ERR_INVALID);
    CHECK_EQ(find(MOTECH_ROM_REGION, "R", nullptr), MOTECH_ERR_INVALID);
    /* no NUL inside the capacity: the sanitizer proves that nothing past it is read */
    char open[MOTECH_ROM_CODE_CAP];
    memset(open, 'R', sizeof open);
    CHECK_EQ(find(MOTECH_ROM_REGION, open, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(find(MOTECH_ROM_REGION, "RRRRRRRRRRRRRRRR", &out), MOTECH_ERR_INVALID);
    CHECK_EQ(find(MOTECH_ROM_REGION, "RRRRRRR", &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(find(MOTECH_ROM_REGION, "r", &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(find(MOTECH_ROM_PLATFORM, "P", &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(find(MOTECH_ROM_PLATFORM, "PAX", &out), MOTECH_ERR_NOT_FOUND);
    static const int bad[] = {-1, (int)MOTECH_ROM_KIND_COUNT, 1000};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(find(raw_kind(bad[i]), "R", &out), MOTECH_ERR_INVALID);
    }
    CHECK(out.code == nullptr);
}

/* Each code line names every code of its kind. */
static void test_screen_text(void) {
    MoTechRomScreen s = {0};
    CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, WEIRD_MID_W, WEIRD_MID_H, &s), MOTECH_OK);
    CHECK_EQ(s.lines[0].role, MOTECH_ROM_LINE_LOGO);
    CHECK(strstr(s.lines[0].text, "MoTech") != nullptr);
    CHECK(s.lines[0].size > s.lines[1].size);
    CHECK_EQ(s.lines[MOTECH_ROM_SCREEN_LINES - 1].role, MOTECH_ROM_LINE_PROMPT);
    int kind = 0;
    for (size_t i = 0; i < MOTECH_ROM_SCREEN_LINES; i++) {
        if (s.lines[i].role != MOTECH_ROM_LINE_CODES) {
            continue;
        }
        const MoTechRomCodeTable *table = &TEST_CATALOG.tables[kind];
        for (size_t c = 0; c < table->count; c++) {
            CHECK(strstr(s.lines[i].text, table->codes[c].code) != nullptr);
        }
        kind++;
    }
    CHECK_EQ(kind, (int)MOTECH_ROM_KIND_COUNT);
}

/* Every line and the cursor stay in the safe rectangle, and the block fills one of its sides. */
static void check_fit(float w, float h) {
    MoTechRomScreen s = {0};
    CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, w, h, &s), MOTECH_OK);
    double right = wd(s.safe.x) + wd(s.safe.w);
    double bottom = wd(s.safe.y) + wd(s.safe.h);
    double slack = 1.0 + 1e-5;
    double widest = 0.0;
    double above = wd(s.safe.y);
    for (size_t i = 0; i < MOTECH_ROM_SCREEN_LINES; i++) {
        const MoTechRomLine *line = &s.lines[i];
        float width = 0.0f;
        CHECK_EQ(motech_font_measure(line->text, line->size, &width), MOTECH_OK);
        CHECK(line->size > 0.0f);
        CHECK(wd(line->x) >= wd(s.safe.x));
        CHECK(wd(line->x) + wd(width) <= right * slack);
        double top = wd(line->baseline_y) - wd(motech_font_ascent(line->size));
        CHECK(top * slack >= above);
        above = wd(line->baseline_y) + wd(motech_font_descent(line->size));
        CHECK(above <= bottom * slack);
        widest = fmax(widest, wd(width));
    }
    CHECK(wd(s.cursor.x) + wd(s.cursor.w) <= right * slack);
    CHECK(wd(s.cursor.y) + wd(s.cursor.h) <= bottom * slack);
    CHECK(s.cursor.w > 0.0f && s.cursor.h > 0.0f);
    widest = fmax(widest, wd(s.cursor.x) + wd(s.cursor.w) - wd(s.safe.x));
    bool fills_width = widest >= wd(s.safe.w) / slack;
    /* the spacing after the last line is the only unused height */
    bool fills_height = above - wd(s.safe.y) >= wd(s.safe.h) * 0.9;
    CHECK(fills_width || fills_height);
}

static void test_odd_viewports(void) {
    for (unsigned i = 0; i < 40; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        check_fit(w, h);
    }
    check_fit(FLT_MAX, FLT_MAX);
    check_fit(FLT_MAX, WEIRD_MID_H);
    check_fit(WEIRD_MID_W, FLT_MAX);
    check_fit(1.0f, 1.0f);
    check_fit(1e-30f, 1e-30f);
    check_fit(FLT_MAX, 1e-30f);
    check_fit(1.0f, WEIRD_MAX_H);
    check_fit(WEIRD_MAX_W, 1.0f);
}

/* A surface of twice the sides holds the same block at twice the size. */
static void test_layout_scales(void) {
    MoTechRomScreen one = {0};
    MoTechRomScreen two = {0};
    CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, WEIRD_MID_W, WEIRD_MID_H, &one), MOTECH_OK);
    CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, 2.0f * WEIRD_MID_W, 2.0f * WEIRD_MID_H, &two),
             MOTECH_OK);
    for (size_t i = 0; i < MOTECH_ROM_SCREEN_LINES; i++) {
        CHECK_REL(two.lines[i].size, 2.0 * wd(one.lines[i].size), 1e-5);
        CHECK_REL(two.lines[i].baseline_y, 2.0 * wd(one.lines[i].baseline_y), 1e-5);
    }
    CHECK_REL(two.cursor.x, 2.0 * wd(one.cursor.x), 1e-5);
}

/* Heap texts of their exact size: the sanitizer proves that a lookup stops at the NUL. */
static void test_exact_buffers(void) {
    MoTechRomCode out = {0};
    char *empty = calloc(1, 1);
    char *region = calloc(2, 1);
    CHECK(empty != nullptr && region != nullptr);
    if (empty != nullptr && region != nullptr) {
        region[0] = 'R';
        CHECK_EQ(find(MOTECH_ROM_REGION, empty, &out), MOTECH_ERR_INVALID);
        CHECK_EQ(find(MOTECH_ROM_REGION, region, &out), MOTECH_OK);
    }
    free(empty);
    free(region);
}

/* The cursor hides from the half of a period on, and the smallest steps are taken. */
static void test_blink_edges(void) {
    MoTechRomBlink half = {0.5};
    CHECK(!motech_rom_blink_visible(&half));
    MoTechRomBlink before = {nextafter(0.5, 0.0)};
    CHECK(motech_rom_blink_visible(&before));
    MoTechRomBlink last = {nextafter(1.0, 0.0)};
    CHECK(!motech_rom_blink_visible(&last));
    CHECK_EQ(motech_rom_blink_advance(&last, DBL_TRUE_MIN), MOTECH_OK);
    CHECK(last.phase >= 0.0 && last.phase < 1.0);
    MoTechRomBlink zero = {-0.0};
    CHECK_EQ(motech_rom_blink_advance(&zero, -0.0), MOTECH_OK);
    CHECK(motech_rom_blink_visible(&zero));
    /* at 1 Hz every frame is a whole period and moves nothing */
    MoTechRomBlink slow = {0.25};
    for (int i = 0; i < 37; i++) {
        CHECK_EQ(motech_rom_blink_advance(&slow, 1.0), MOTECH_OK);
    }
    CHECK_EQ(slow.phase, 0.25);
}

/* Sizes whose font units would be subnormal are refused, never laid out as a collapsed block. */
static void test_collapsing_surfaces(void) {
    static const float small[] = {1e-37f, 1e-40f, 1e-43f};
    MoTechRomScreen s = {.safe = {.w = 3.0f}};
    for (size_t i = 0; i < sizeof small / sizeof small[0]; i++) {
        CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, small[i], small[i], &s),
                 MOTECH_ERR_INVALID);
        CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, WEIRD_MID_W, small[i], &s),
                 MOTECH_ERR_INVALID);
        CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, small[i], WEIRD_MID_H, &s),
                 MOTECH_ERR_INVALID);
    }
    CHECK_EQ(s.safe.w, 3.0f);
}

/* After ten million seconds a frame still moves the phase at any refresh rate. */
static void test_long_blink(void) {
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        MoTechRomBlink blink = {0};
        CHECK_EQ(motech_rom_blink_advance(&blink, 1e7 + 0.25), MOTECH_OK);
        CHECK_NEAR(blink.phase, 0.25, 1e-8);
        CHECK_EQ(motech_rom_blink_advance(&blink, 1.0 / rates[r]), MOTECH_OK);
        CHECK_NEAR(blink.phase, 0.25 + 1.0 / rates[r], 1e-8);
    }
}

static void test_hostile_surfaces(void) {
    static const float bad[] = {0.0f, -0.0f, -1.0f, NAN, INFINITY, -INFINITY};
    MoTechRomScreen s = {.safe = {.w = 3.0f}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, bad[i], WEIRD_MID_H, &s),
                 MOTECH_ERR_INVALID);
        CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, WEIRD_MID_W, bad[i], &s),
                 MOTECH_ERR_INVALID);
    }
    float tiny = nextafterf(0.0f, 1.0f);
    CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, tiny, tiny, &s), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rom_screen_layout(&TEST_CATALOG, WEIRD_MID_W, WEIRD_MID_H, nullptr),
             MOTECH_ERR_INVALID);
    CHECK_EQ(s.safe.w, 3.0f);
    CHECK_EQ(s.lines[0].text[0], '\0');
}

/* Over three seconds the cursor shows half of the time at any refresh rate. */
static void test_blink_rates(void) {
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        MoTechRomBlink blink = {0};
        unsigned steps = (unsigned)(rates[r] * 3.0);
        unsigned shown = 0;
        for (unsigned i = 0; i < steps; i++) {
            shown += motech_rom_blink_visible(&blink) ? 1 : 0;
            CHECK_EQ(motech_rom_blink_advance(&blink, 1.0 / rates[r]), MOTECH_OK);
        }
        CHECK_NEAR((double)shown / (double)steps, 0.5, 0.02);
    }
    MoTechRomBlink blink = {0};
    CHECK_EQ(motech_rom_blink_advance(&blink, 0.75), MOTECH_OK);
    CHECK(!motech_rom_blink_visible(&blink));
    CHECK_EQ(motech_rom_blink_advance(&blink, 0.5), MOTECH_OK);
    CHECK_NEAR(blink.phase, 0.25, 1e-12);
    CHECK_EQ(motech_rom_blink_advance(&blink, DBL_MAX), MOTECH_OK);
    CHECK(blink.phase >= 0.0 && blink.phase < 1.0);
}

static void test_hostile_blink(void) {
    static const double bad[] = {-0.5, (double)NAN, (double)INFINITY, -(double)INFINITY};
    MoTechRomBlink blink = {0.25};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_rom_blink_advance(&blink, bad[i]), MOTECH_ERR_INVALID);
        CHECK_EQ(blink.phase, 0.25);
        MoTechRomBlink lost = {bad[i]};
        CHECK_EQ(motech_rom_blink_advance(&lost, 0.25), MOTECH_ERR_INVALID);
        CHECK(!motech_rom_blink_visible(&lost));
    }
    MoTechRomBlink full = {1.0};
    CHECK_EQ(motech_rom_blink_advance(&full, 0.25), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rom_blink_advance(nullptr, 0.25), MOTECH_ERR_INVALID);
    CHECK(!motech_rom_blink_visible(nullptr));
}

int main(void) {
    test_begin();
    test_caller_codes();
    test_bad_catalogs();
    test_hostile_codes();
    test_screen_text();
    test_odd_viewports();
    test_hostile_surfaces();
    test_blink_rates();
    test_hostile_blink();
    test_collapsing_surfaces();
    test_long_blink();
    test_layout_scales();
    test_exact_buffers();
    test_blink_edges();
    return test_finish();
}
