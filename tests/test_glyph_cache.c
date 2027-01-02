#include <math.h>
#include <stdint.h>
#include <string.h>

#include "check.h"
#include "motech/glyph_cache.h"
#include "motech/status.h"

static const uint8_t TEXELS[] = {0x12, 0x34, 0x56, 0x78};

/* The pairs of the test: an A before a T, in font 0 alone. */
static float pull(int32_t font, uint32_t code, uint32_t next) {
    return font == 0 && code == 'A' && next == 'T' ? 0.8f : 1.0f;
}

static MoTechGlyphCache cache = {.pull = pull, .blank = '0'};

static int keep(int32_t font, uint32_t code, int32_t width) {
    const MoTechGlyph glyph = {.width = width,
                               .height = 16,
                               .cell_width = width + 2,
                               .texels = TEXELS,
                               .texel_bytes = sizeof TEXELS};
    return motech_glyph_cache_keep(&cache, (MoTechGlyphKey){font, code}, &glyph);
}

static MoTechGlyphLine line_of(int32_t font, const char *text, float x, float scale) {
    return (MoTechGlyphLine){.font = font,
                             .text = text,
                             .size = strlen(text),
                             .x = x,
                             .y = 4.11f,
                             .scale_x = scale,
                             .scale_y = scale * 0.5f};
}

static int layout(const MoTechGlyphLine *line, MoTechGlyphPlace *out, size_t room, size_t *count) {
    return motech_glyph_cache_layout(&cache, line, out, room, count);
}

static void test_the_first_glyph_of_a_key_stays(void) {
    CHECK(motech_glyph_cache_find(&cache, (MoTechGlyphKey){0, 'A'}) == nullptr);
    CHECK_EQ(keep(0, 'A', 10), MOTECH_OK);
    CHECK_EQ(keep(0, 'A', 99), MOTECH_OK);
    const MoTechGlyph *glyph = motech_glyph_cache_find(&cache, (MoTechGlyphKey){0, 'A'});
    CHECK(glyph != nullptr);
    if (glyph) {
        CHECK_EQ(glyph->width, 10);
        CHECK_EQ(glyph->number, 0);
        CHECK(glyph->texels != TEXELS);
        CHECK(memcmp(glyph->texels, TEXELS, sizeof TEXELS) == 0);
    }
    CHECK(motech_glyph_cache_find(&cache, (MoTechGlyphKey){1, 'A'}) == nullptr);
    CHECK_EQ(keep(0, 'B', 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_glyph_cache_keep(&cache, (MoTechGlyphKey){0, 'B'}, &(MoTechGlyph){}),
             MOTECH_ERR_INVALID);
    CHECK_EQ(cache.count, 1);
}

static void test_the_cache_grows(void) {
    bool kept = true;
    for (uint32_t code = 1000; code < 6000; code++) {
        kept = kept && keep(-1, code, 8) == MOTECH_OK;
    }
    CHECK(kept);
    CHECK_EQ(cache.count, 5001);
    bool found = true;
    for (uint32_t code = 1000; code < 6000; code++) {
        const MoTechGlyph *glyph = motech_glyph_cache_find(&cache, (MoTechGlyphKey){-1, code});
        found = found && glyph && glyph->number == code - 999;
    }
    CHECK(found);
}

/* Lays "A AT" out by hand and compares the bits, at a new place and scale each time. */
static void test_a_line_read_before_lands_on_the_same_bits(void) {
    CHECK_EQ(keep(0, 'T', 7), MOTECH_OK);
    CHECK_EQ(keep(0, '0', 9), MOTECH_OK);
    const uint64_t made = cache.lines.made;
    for (int i = 0; i < 200; i++) {
        const float x = -31.7f + 1.37f * (float)i;
        const float scale = 0.3333f + 0.01f * (float)i;
        const MoTechGlyphLine line = line_of(0, "A AT", x, scale);
        MoTechGlyphPlace places[4];
        size_t count = 0;
        CHECK_EQ(layout(&line, places, 4, &count), MOTECH_OK);
        CHECK_EQ(count, 3);
        float pen = x;
        CHECK(places[0].x == pen);
        pen += 12.0f * scale;
        pen += 11.0f * scale * 0.5f;
        CHECK(places[1].x == pen);
        const float step = 12.0f * scale * 0.8f;
        pen += step;
        CHECK(places[2].x == pen);
        CHECK(places[2].w == 7.0f * scale);
        CHECK(places[2].h == 16.0f * line.scale_y);
        CHECK(places[0].number == places[1].number);
    }
    CHECK_EQ(cache.lines.made, made + 1);
}

static void test_bad_lines_are_refused(void) {
    MoTechGlyphPlace places[4];
    size_t count = 77;
    MoTechGlyphLine line = line_of(0, "AT", 0.0f, 1.0f);
    CHECK_EQ(layout(&line, places, 1, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(layout(nullptr, places, 4, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(layout(&line, places, 4, nullptr), MOTECH_ERR_INVALID);
    line = line_of(0, "AT", INFINITY, 1.0f);
    CHECK_EQ(layout(&line, places, 4, &count), MOTECH_ERR_INVALID);
    line = line_of(0, "AT", 0.0f, 0.0f);
    CHECK_EQ(layout(&line, places, 4, &count), MOTECH_ERR_INVALID);
    line = line_of(0, "AT", 0.0f, 3.0e38f);
    CHECK_EQ(layout(&line, places, 4, &count), MOTECH_ERR_INVALID);
    line = line_of(0, "A\xC3", 0.0f, 1.0f);
    CHECK_EQ(layout(&line, places, 4, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(count, 77);
}

static void test_a_line_draws_once_its_last_glyph_is_kept(void) {
    const MoTechGlyphLine line = line_of(2, "\xC3\x89T", 0.0f, 1.0f);
    size_t count = 0;
    CHECK_EQ(keep(2, 'T', 5), MOTECH_OK);
    CHECK_EQ(layout(&line, nullptr, 0, &count), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(keep(2, 0xC9, 6), MOTECH_OK);
    CHECK_EQ(layout(&line, nullptr, 0, &count), MOTECH_OK);
    CHECK_EQ(count, 2);
}

static void test_a_clear_forgets_glyphs_and_lines(void) {
    const MoTechGlyphLine line = line_of(0, "AT", 0.0f, 1.0f);
    MoTechGlyphPlace places[2];
    size_t count = 0;
    CHECK_EQ(layout(&line, places, 2, &count), MOTECH_OK);
    const uint32_t generation = cache.generation;
    motech_glyph_cache_clear(&cache);
    CHECK_EQ(cache.generation, generation + 1);
    CHECK_EQ(cache.count, 0);
    CHECK_EQ(layout(&line, places, 2, &count), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(keep(0, 'T', 20), MOTECH_OK);
    CHECK_EQ(keep(0, 'A', 30), MOTECH_OK);
    CHECK_EQ(layout(&line, places, 2, &count), MOTECH_OK);
    CHECK(places[0].w == 30.0f);
    CHECK_EQ(places[0].number, 1);
    CHECK(places[1].x == 32.0f * 0.8f);
    motech_glyph_cache_clear(&cache);
}

int main(void) {
    test_begin();
    test_the_first_glyph_of_a_key_stays();
    test_the_cache_grows();
    test_a_line_read_before_lands_on_the_same_bits();
    test_bad_lines_are_refused();
    test_a_line_draws_once_its_last_glyph_is_kept();
    test_a_clear_forgets_glyphs_and_lines();
    return test_finish();
}
