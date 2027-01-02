#ifndef MOTECH_GLYPH_CACHE_H
#define MOTECH_GLYPH_CACHE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"
#include "motech/text_run.h"

/**
 * @module The glyphs of bitmap fonts that arrive one by one, and the lines laid out with them. A
 * title hands a glyph over when it first draws it and the cache keeps a copy, as many as there are.
 * A line of UTF-8 is read once into its glyphs and placed from them in every frame. The pen adds up
 * as floats from the start of the line in each call and is never rounded, so a line that was read
 * before lands on the same bits as a new one. Every glyph has a number, by which a renderer finds
 * its texture with no search. A cache has no lock.
 */

/**
 * The name of a glyph.
 * @behavior Holds the font, by any number that the title gives it, and the code point.
 * @invariant Two fonts share no glyph.
 */
typedef struct MoTechGlyphKey {
    int32_t font;
    uint32_t code;
} MoTechGlyphKey;

/**
 * One kept glyph.
 * @behavior Holds its size in texels, the cell that the pen moves by, its image in the format of
 * the title and its number, which counts the glyphs kept before it.
 * @invariant A kept glyph never changes. Its texels and its number are valid until
 * motech_glyph_cache_clear.
 */
typedef struct MoTechGlyph {
    int32_t width, height;
    int32_t cell_width;
    uint32_t number;
    const uint8_t *texels MOTECH_COUNTED_BY(texel_bytes);
    size_t texel_bytes;
} MoTechGlyph;

/**
 * The share of its cell that the pen moves over a glyph.
 * @behavior Returns 1 for a font without pairs. next is the code point after it, or 0 at the end.
 * @invariant The result depends on the arguments alone, since a line keeps it.
 */
typedef float (*MoTechGlyphPullFn)(int32_t font, uint32_t code, uint32_t next);

/**
 * The kept glyphs and the lines read with them.
 * @behavior A title sets pull and blank before the first line and reads generation, which counts
 * the clears.
 * @invariant All zero is an empty cache without pairs. A space has no glyph: it moves the pen by
 * half the cell of the glyph that blank names, such as the digit 0.
 */
typedef struct MoTechGlyphCache {
    MoTechGlyphPullFn pull;
    uint32_t blank;
    uint32_t generation;
    size_t count; /* glyphs */
    struct MoTechGlyphSlot *slots;
    size_t slot_count; /* a power of two, or 0 before the first glyph */
    MoTechTextCache lines;
} MoTechGlyphCache;

/**
 * One line of text and where it starts.
 * @behavior Names size bytes of UTF-8 in one font, the left and top of the line and both scales.
 * @invariant The line is one line: no byte breaks it.
 */
typedef struct MoTechGlyphLine {
    int32_t font;
    const char *text;
    size_t size;
    float x, y;
    float scale_x, scale_y;
} MoTechGlyphLine;

/**
 * One glyph of a laid out line.
 * @behavior Holds its code point, its exact rectangle and its number in the cache.
 * @invariant A space has no place.
 */
typedef struct MoTechGlyphPlace {
    uint32_t code;
    float x, y, w, h;
    uint32_t number;
} MoTechGlyphPlace;

/**
 * Keeps a copy of a glyph.
 * @behavior Copies the texels and gives the glyph the next number. The first glyph of a key stays,
 * and a later one is not read.
 * @invariant Returns MOTECH_ERR_INVALID for a glyph without texels, size or cell and
 * MOTECH_ERR_NOMEM, and keeps nothing then. The number of the argument is not read.
 */
[[nodiscard]] int motech_glyph_cache_keep(MOTECH_NONNULL(MoTechGlyphCache *) cache,
                                          MoTechGlyphKey key,
                                          MOTECH_NONNULL(const MoTechGlyph *) glyph);

/**
 * Finds a kept glyph.
 * @behavior Returns the glyph, or null for a key that has none.
 * @invariant The glyph is valid until the next motech_glyph_cache_keep or clear.
 */
[[nodiscard]] const MoTechGlyph *motech_glyph_cache_find(MOTECH_NONNULL(const MoTechGlyphCache *)
                                                             cache MOTECH_BORROWED,
                                                         MoTechGlyphKey key);

/**
 * Lays out one line.
 * @behavior Writes one place for each glyph and their number. A null out counts alone. The text is
 * read into its glyphs when it is new, and not again at another place or scale.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument, a scale that is not above 0, a number
 * that is not finite, bad UTF-8 or too small a capacity, MOTECH_ERR_NOT_FOUND for a glyph that is
 * not kept and MOTECH_ERR_NOMEM. A refused call writes no count. The places never outnumber the
 * bytes of the text.
 */
[[nodiscard]] int motech_glyph_cache_layout(MoTechGlyphCache *cache, const MoTechGlyphLine *line,
                                            MoTechGlyphPlace *out, size_t capacity, size_t *count);

/**
 * Forgets every glyph and every line.
 * @behavior Frees all memory, adds one to generation and leaves pull and blank as they are.
 * @invariant Every glyph and number that the cache gave is gone.
 */
void motech_glyph_cache_clear(MOTECH_NONNULL(MoTechGlyphCache *) cache);

#endif
