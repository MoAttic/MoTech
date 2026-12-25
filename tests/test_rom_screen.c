#include <float.h>

#include "check.h"
#include "motech/font.h"
#include "motech/rom_screen.h"
#include "weird.h"

/* Every table has entries that are short, printable, unique and found by their own spelling. */
static void test_code_tables(void) {
    for (int k = 0; k < (int)MOTECH_ROM_KIND_COUNT; k++) {
        MoTechRomKind kind = (MoTechRomKind)k;
        size_t count = 0;
        CHECK_EQ(motech_rom_code_count(kind, &count), MOTECH_OK);
        CHECK(count > 0);
        for (size_t i = 0; i < count; i++) {
            MoTechRomCode at = {0};
            MoTechRomCode found = {0};
            CHECK_EQ(motech_rom_code_at(kind, i, &at), MOTECH_OK);
            CHECK(strlen(at.code) > 0 && strlen(at.code) < MOTECH_ROM_CODE_CAP);
            CHECK(strlen(at.label) > 0);
            CHECK_EQ(motech_rom_code_find(kind, at.code, &found), MOTECH_OK);
            CHECK(found.code == at.code && found.label == at.label);
        }
        MoTechRomCode past = {0};
        CHECK_EQ(motech_rom_code_at(kind, count, &past), MOTECH_ERR_NOT_FOUND);
        CHECK(past.code == nullptr);
    }
}

static void check_label(MoTechRomKind kind, const char *code, const char *label) {
    MoTechRomCode found = {0};
    CHECK_EQ(motech_rom_code_find(kind, code, &found), MOTECH_OK);
    CHECK(found.label != nullptr && strcmp(found.label, label) == 0);
}

static void test_official_codes(void) {
    check_label(MOTECH_ROM_PLATFORM, "NUS", "Nintendo 64");
    check_label(MOTECH_ROM_GAME, "N", "Cartridge");
    check_label(MOTECH_ROM_REGION, "E", "North America");
    check_label(MOTECH_ROM_REGION, "P", "Europe");
    check_label(MOTECH_ROM_REGION, "J", "Japan");
    check_label(MOTECH_ROM_REVISION, "00", "Revision 1.0");
    check_label(MOTECH_ROM_FORMAT, "z64", "Big endian cartridge image");
    check_label(MOTECH_ROM_FORMAT, "v64", "Byte swapped cartridge image");
    check_label(MOTECH_ROM_FORMAT, "n64", "Little endian cartridge image");
}

/* A kind that no enumerator names, as a caller with a corrupt field would pass it. */
static MoTechRomKind raw_kind(int raw) {
    static_assert(sizeof(MoTechRomKind) == sizeof raw, "the kind has the size of an int");
    MoTechRomKind kind = MOTECH_ROM_PLATFORM;
    memcpy(&kind, &raw, sizeof kind);
    return kind;
}

static void test_hostile_codes(void) {
    MoTechRomCode out = {0};
    size_t count = 7;
    CHECK_EQ(motech_rom_code_find(MOTECH_ROM_REGION, nullptr, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rom_code_find(MOTECH_ROM_REGION, "", &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rom_code_find(MOTECH_ROM_REGION, "E", nullptr), MOTECH_ERR_INVALID);
    /* no NUL inside the capacity: the sanitizer proves that nothing past it is read */
    char open[MOTECH_ROM_CODE_CAP];
    memset(open, 'E', sizeof open);
    CHECK_EQ(motech_rom_code_find(MOTECH_ROM_REGION, open, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rom_code_find(MOTECH_ROM_REGION, "EEEEEEEEEEEEEEEE", &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rom_code_find(MOTECH_ROM_REGION, "EEEEEEE", &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_rom_code_find(MOTECH_ROM_REGION, "e", &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_rom_code_find(MOTECH_ROM_PLATFORM, "NU", &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_rom_code_find(MOTECH_ROM_PLATFORM, "NUSX", &out), MOTECH_ERR_NOT_FOUND);
    static const int bad[] = {-1, (int)MOTECH_ROM_KIND_COUNT, 1000};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        MoTechRomKind kind = raw_kind(bad[i]);
        CHECK_EQ(motech_rom_code_count(kind, &count), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_rom_code_at(kind, 0, &out), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_rom_code_find(kind, "E", &out), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_rom_code_count(MOTECH_ROM_GAME, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rom_code_at(MOTECH_ROM_GAME, 0, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(count, 7u);
    CHECK(out.code == nullptr);
}

/* Each code line names every code of its kind. */
static void test_screen_text(void) {
    MoTechRomScreen s = {0};
    CHECK_EQ(motech_rom_screen_layout(WEIRD_MID_W, WEIRD_MID_H, &s), MOTECH_OK);
    CHECK_EQ(s.lines[0].role, MOTECH_ROM_LINE_LOGO);
    CHECK(strstr(s.lines[0].text, "MoTech") != nullptr);
    CHECK(s.lines[0].size > s.lines[1].size);
    CHECK_EQ(s.lines[MOTECH_ROM_SCREEN_LINES - 1].role, MOTECH_ROM_LINE_PROMPT);
    int kind = 0;
    for (size_t i = 0; i < MOTECH_ROM_SCREEN_LINES; i++) {
        if (s.lines[i].role != MOTECH_ROM_LINE_CODES) {
            continue;
        }
        size_t count = 0;
        CHECK_EQ(motech_rom_code_count((MoTechRomKind)kind, &count), MOTECH_OK);
        for (size_t c = 0; c < count; c++) {
            MoTechRomCode code = {0};
            CHECK_EQ(motech_rom_code_at((MoTechRomKind)kind, c, &code), MOTECH_OK);
            CHECK(strstr(s.lines[i].text, code.code) != nullptr);
        }
        kind++;
    }
    CHECK_EQ(kind, (int)MOTECH_ROM_KIND_COUNT);
}

/* Every line and the cursor stay in the safe rectangle, and the block fills one of its sides. */
static void check_fit(float w, float h) {
    MoTechRomScreen s = {0};
    CHECK_EQ(motech_rom_screen_layout(w, h, &s), MOTECH_OK);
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
    CHECK_EQ(motech_rom_screen_layout(WEIRD_MID_W, WEIRD_MID_H, &one), MOTECH_OK);
    CHECK_EQ(motech_rom_screen_layout(2.0f * WEIRD_MID_W, 2.0f * WEIRD_MID_H, &two), MOTECH_OK);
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
        region[0] = 'E';
        CHECK_EQ(motech_rom_code_find(MOTECH_ROM_REGION, empty, &out), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_rom_code_find(MOTECH_ROM_REGION, region, &out), MOTECH_OK);
    }
    free(empty);
    free(region);
    MoTechRomCode kept = out;
    CHECK_EQ(motech_rom_code_at(MOTECH_ROM_GAME, SIZE_MAX, &out), MOTECH_ERR_NOT_FOUND);
    CHECK(out.code == kept.code);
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
        CHECK_EQ(motech_rom_screen_layout(small[i], small[i], &s), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_rom_screen_layout(WEIRD_MID_W, small[i], &s), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_rom_screen_layout(small[i], WEIRD_MID_H, &s), MOTECH_ERR_INVALID);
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
        CHECK_EQ(motech_rom_screen_layout(bad[i], WEIRD_MID_H, &s), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_rom_screen_layout(WEIRD_MID_W, bad[i], &s), MOTECH_ERR_INVALID);
    }
    float tiny = nextafterf(0.0f, 1.0f);
    CHECK_EQ(motech_rom_screen_layout(tiny, tiny, &s), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rom_screen_layout(WEIRD_MID_W, WEIRD_MID_H, nullptr), MOTECH_ERR_INVALID);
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
    test_code_tables();
    test_official_codes();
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
