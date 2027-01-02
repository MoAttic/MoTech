#include "motech/glyph_cache.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "motech/utf8.h"

/** The odd numbers that spread the font and the code point over a hash. */
constexpr uint64_t FONT_MIX = 0x9E3779B97F4A7C15;
constexpr uint64_t CODE_MIX = 0xC2B2AE3D27D4EB4F;
constexpr unsigned HASH_FOLD = 29;

/** The slots of the first glyph. They double from there. */
constexpr size_t FIRST_SLOTS = 64;

/** One slot of the glyph table. It is free while it has no texels. Its glyph points at them. */
struct MoTechGlyphSlot {
    MoTechGlyphKey key;
    MoTechGlyph glyph;
    uint8_t *texels;
};

/** One letter of a line as its font has it, with no place and no scale. A space has no size. */
typedef struct LineGlyph {
    uint32_t code;
    uint32_t number;
    float cell_width;
    float width, height;
    float pull;
} LineGlyph;

/** Finds the slot of a key, or the free one where it belongs. The table has free slots. */
static struct MoTechGlyphSlot *slot_of(const MoTechGlyphCache *cache, MoTechGlyphKey key) {
    uint64_t hash = (uint64_t)(uint32_t)key.font * FONT_MIX ^ (uint64_t)key.code * CODE_MIX;
    hash ^= hash >> HASH_FOLD;
    for (size_t at = (size_t)hash;; at++) {
        struct MoTechGlyphSlot *slot = &cache->slots[at & (cache->slot_count - 1)];
        const bool held = slot->key.font == key.font && slot->key.code == key.code;
        if (!slot->texels || held) {
            return slot;
        }
    }
}

/** Keeps half of the slots free, so a search stays short. */
static bool reserve_slot(MoTechGlyphCache *cache) {
    if ((cache->count + 1) * 2 <= cache->slot_count) {
        return true;
    }
    MoTechGlyphCache grown = *cache;
    grown.slot_count = cache->slot_count ? cache->slot_count * 2 : FIRST_SLOTS;
    grown.slots = calloc(grown.slot_count, sizeof *grown.slots);
    if (!grown.slots) {
        return false;
    }
    for (size_t i = 0; i < cache->slot_count; i++) {
        if (cache->slots[i].texels) {
            *slot_of(&grown, cache->slots[i].key) = cache->slots[i];
        }
    }
    free(cache->slots);
    cache->slots = grown.slots;
    cache->slot_count = grown.slot_count;
    return true;
}

int motech_glyph_cache_keep(MoTechGlyphCache *cache, MoTechGlyphKey key, const MoTechGlyph *glyph) {
    const bool pictured = glyph->texels && glyph->texel_bytes > 0;
    const bool sized = glyph->width > 0 && glyph->height > 0;
    if (!pictured || !sized || glyph->cell_width <= 0) {
        return MOTECH_ERR_INVALID;
    }
    if (!reserve_slot(cache)) {
        return MOTECH_ERR_NOMEM;
    }
    struct MoTechGlyphSlot *slot = slot_of(cache, key);
    if (slot->texels) {
        return MOTECH_OK;
    }
    uint8_t *texels = malloc(glyph->texel_bytes);
    if (!texels) {
        return MOTECH_ERR_NOMEM;
    }
    memcpy(texels, glyph->texels, glyph->texel_bytes);
    slot->key = key;
    slot->texels = texels;
    slot->glyph = *glyph;
    slot->glyph.texels = texels;
    slot->glyph.number = (uint32_t)cache->count;
    cache->count++;
    return MOTECH_OK;
}

const MoTechGlyph *motech_glyph_cache_find(const MoTechGlyphCache *cache, MoTechGlyphKey key) {
    if (cache->slot_count == 0) {
        return nullptr;
    }
    const struct MoTechGlyphSlot *slot = slot_of(cache, key);
    return slot->texels ? &slot->glyph : nullptr;
}

/** Reads a line into its glyphs. The context is the glyph cache and the tag is the font. */
static int make_line(void *context, MoTechTextRun *run, const MoTechTextKey *key) {
    const MoTechGlyphCache *cache = context;
    const int32_t font = (int32_t)(uint32_t)key->tag;
    for (size_t at = 0; at < key->size;) {
        const uint32_t code = motech_utf8_next(key->text, key->size, &at);
        if (code == MOTECH_UTF8_BROKEN) {
            return MOTECH_ERR_INVALID;
        }
        const MoTechGlyph *glyph = motech_glyph_cache_find(
            cache, (MoTechGlyphKey){.font = font, .code = code == ' ' ? cache->blank : code});
        if (!glyph) {
            return MOTECH_ERR_NOT_FOUND;
        }
        size_t behind = at;
        const uint32_t next = at < key->size ? motech_utf8_next(key->text, key->size, &behind) : 0;
        const LineGlyph item = {.code = code,
                                .number = glyph->number,
                                .cell_width = (float)glyph->cell_width,
                                .width = (float)glyph->width,
                                .height = (float)glyph->height,
                                .pull = cache->pull ? cache->pull(font, code, next) : 1.0f};
        const int status = motech_text_run_push(run, &item, sizeof item);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    return MOTECH_OK;
}

/** True for a scale that a glyph can have. */
static bool scale_ok(float scale) {
    return isfinite(scale) && scale > 0.0f;
}

/** True for a line that can be laid out, before its text is read. */
static bool line_ok(const MoTechGlyphLine *line) {
    const bool placed = isfinite(line->x) && isfinite(line->y);
    const bool scaled = scale_ok(line->scale_x) && scale_ok(line->scale_y);
    return line->text && placed && scaled;
}

/** Where the places of a line go. A null out counts alone. */
typedef struct Places {
    MoTechGlyphPlace *out;
    size_t capacity;
    size_t count;
} Places;

/** True for a place that a float can hold. A huge scale or start runs past that. */
static bool place_ok(const MoTechGlyphPlace *place) {
    return isfinite(place->x) && isfinite(place->w) && isfinite(place->h);
}

/** Adds a place. False when there is no room for it. */
static bool add_place(Places *places, const MoTechGlyphPlace *place) {
    if (places->out) {
        if (places->count >= places->capacity) {
            return false;
        }
        places->out[places->count] = *place;
    }
    places->count++;
    return true;
}

/** Places the glyphs of a run. The pen adds up from the start of the line in every call. */
static bool place_run(const MoTechTextRun *run, const MoTechGlyphLine *line, Places *places) {
    const LineGlyph *glyphs = run->items;
    float pen = line->x;
    for (size_t i = 0; i < run->count; i++) {
        const LineGlyph *glyph = &glyphs[i];
        const float cell = glyph->cell_width * line->scale_x;
        if (glyph->code == ' ') {
            pen += cell * 0.5f;
            continue;
        }
        const MoTechGlyphPlace place = {.code = glyph->code,
                                        .x = pen,
                                        .y = line->y,
                                        .w = glyph->width * line->scale_x,
                                        .h = glyph->height * line->scale_y,
                                        .number = glyph->number};
        if (!place_ok(&place) || !add_place(places, &place)) {
            return false;
        }
        const float step = cell * glyph->pull;
        pen += step;
    }
    return true;
}

int motech_glyph_cache_layout(MoTechGlyphCache *cache, const MoTechGlyphLine *line,
                              MoTechGlyphPlace *out, size_t capacity, size_t *count) {
    if (!cache || !line || !count) {
        return MOTECH_ERR_INVALID;
    }
    if (!line_ok(line)) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechTextKey key = {.tag = (uint32_t)line->font, .text = line->text, .size = line->size};
    const MoTechTextRun *run = motech_text_cache_read(&cache->lines, &key, make_line, cache);
    Places places = {.out = out, .capacity = capacity};
    if (!place_run(run, line, &places)) {
        return MOTECH_ERR_INVALID;
    }
    if (run->status == MOTECH_OK) {
        *count = places.count;
    }
    return run->status;
}

void motech_glyph_cache_clear(MoTechGlyphCache *cache) {
    for (size_t i = 0; i < cache->slot_count; i++) {
        free(cache->slots[i].texels);
    }
    free(cache->slots);
    motech_text_cache_clear(&cache->lines);
    *cache = (MoTechGlyphCache){
        .pull = cache->pull, .blank = cache->blank, .generation = cache->generation + 1};
}
