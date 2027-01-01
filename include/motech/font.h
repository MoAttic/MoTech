#ifndef MOTECH_FONT_H
#define MOTECH_FONT_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"

/**
 * @module Built in default font: a prebaked single channel signed distance field atlas of
 * Metropolis SemiBold for printable ASCII 32 through 126. It has proportional metrics, kerning,
 * measure and quad layout. The atlas also holds one check mark, which is no character of a text and
 * has a call of its own. The atlas is static read only data and needs no font file at run time.
 * Text MUST stay inside that range, or the call returns MOTECH_ERR_NOT_FOUND. A pixel size is valid
 * when it is finite and at least FLT_MIN, so a subnormal size is refused like 0.
 */

#define MOTECH_FONT_FIRST 32u
#define MOTECH_FONT_LAST 126u
#define MOTECH_FONT_GLYPH_COUNT 95u
#define MOTECH_FONT_ATLAS_W 256u
#define MOTECH_FONT_ATLAS_H 144u
#define MOTECH_FONT_BAKE_PX 20u        /* pixel size of one em in the atlas */
#define MOTECH_FONT_SDF_SPREAD 3u      /* atlas pixels from the edge to the 0 and 255 ends */
#define MOTECH_FONT_UNITS_PER_EM 1000u /* unit of advance and kerning values */
#define MOTECH_FONT_CHECK_ADVANCE 566u /* of the check mark, in the same unit */

/**
 * One glyph of the atlas.
 * @behavior Holds the atlas rectangle x, y, w, h in pixels and the advance in em units of
 * MOTECH_FONT_UNITS_PER_EM. The offset xoff, yoff places the rectangle from the pen on the baseline
 * in baked pixels (y grows down).
 * @invariant A glyph without ink, such as the space, has w and h of 0.
 */
typedef struct MoTechFontGlyph {
    uint16_t x, y;
    uint8_t w, h;
    int8_t xoff, yoff;
    uint16_t advance;
} MoTechFontGlyph;

/**
 * One textured quad of a laid out string.
 * @behavior Holds the screen corners x0, y0, x1, y1 and the atlas texture corners u0, v0, u1, v1.
 * @invariant The texture corners are normalized to 0..1 and y grows down.
 */
typedef struct MoTechFontQuad {
    float x0, y0, x1, y1;
    float u0, v0, u1, v1;
} MoTechFontQuad;

/**
 * Where and how large a string is laid out.
 * @behavior Holds the pixel size, the x of the pen and the y of the baseline.
 * @invariant The values are checked by the call that reads them.
 */
typedef struct MoTechFontPen {
    float size;
    float x, baseline_y;
} MoTechFontPen;

/**
 * Reads the atlas.
 * @behavior Returns the single channel 8 bit pixels, MOTECH_FONT_ATLAS_W by MOTECH_FONT_ATLAS_H,
 * row by row.
 * @invariant 128 is the glyph edge, larger values are inside and the data is read only.
 */
[[nodiscard]] const uint8_t *motech_font_atlas(void);

/**
 * Looks up a glyph.
 * @behavior Copies the glyph of a printable ASCII code point into out.
 * @invariant Returns MOTECH_ERR_NOT_FOUND outside 32 through 126 and MOTECH_ERR_INVALID for a null
 * out.
 */
[[nodiscard]] int motech_font_glyph(uint32_t codepoint, MoTechFontGlyph *out);

/**
 * Reads the kerning of a pair.
 * @behavior Stores the pen shift between two code points at the pixel size in out.
 * @invariant Returns MOTECH_ERR_NOT_FOUND for an unsupported code point and MOTECH_ERR_INVALID for
 * a bad size or out.
 */
[[nodiscard]] int motech_font_kerning(uint32_t left, uint32_t right, float size, float *out);

/**
 * Reads the vertical metrics.
 * @behavior Returns the distance from the baseline up to the line top at the pixel size.
 * @invariant The value is positive for a valid size and 0 for any other.
 */
[[nodiscard]] float motech_font_ascent(float size);
/**
 * Reads the vertical metrics.
 * @behavior Returns the distance from the baseline down to the line bottom at the pixel size.
 * @invariant The value is positive for a valid size and 0 for any other.
 */
[[nodiscard]] float motech_font_descent(float size);
/**
 * Reads the line distance.
 * @behavior Returns the distance between two baselines at the pixel size.
 * @invariant The value equals the ascent plus the descent.
 */
[[nodiscard]] float motech_font_line_height(float size);

/**
 * Reads the distance field range.
 * @behavior Returns the number of screen pixels from the glyph edge to the end of the field at the
 * pixel size.
 * @invariant A shader smooths the edge over this range around the value 128. A size that is not
 * valid gives 0.
 */
[[nodiscard]] float motech_font_sdf_range(float size);

/**
 * Measures a string.
 * @behavior Stores the advance width of the NUL terminated string at the pixel size, kerning
 * included.
 * @invariant Returns MOTECH_ERR_NOT_FOUND for a byte outside 32 through 126 and
 * MOTECH_ERR_INVALID for a null argument, a size that is not valid or a width beyond the float
 * range, and writes nothing then.
 */
[[nodiscard]] int motech_font_measure(const char *text, float size, float *width);

/**
 * Lays out a string.
 * @behavior Writes one quad per glyph with ink for the string with the pen starting at pen.x on
 * the baseline pen.baseline_y.
 * @invariant On success and on MOTECH_ERR_FULL, which means cap is too small, count receives the
 * quads needed, and FULL writes no quad. out may be null when cap is 0. Returns
 * MOTECH_ERR_NOT_FOUND for a byte outside 32 through 126. Returns MOTECH_ERR_INVALID for a null
 * text or count, a null out with a cap, a size that is not valid, an origin that is not finite, or
 * a corner or an advance beyond the float range. Both write nothing.
 */
[[nodiscard]] int motech_font_layout(const char *text, MoTechFontPen pen, MoTechFontQuad *out,
                                     size_t cap, size_t *count);

/**
 * Places the check mark.
 * @behavior Writes the quad of the check mark with the pen at pen.x on the baseline
 * pen.baseline_y. Its ink starts at the pen, stands on the baseline and is
 * MOTECH_FONT_CHECK_ADVANCE wide.
 * @invariant Draws from the atlas of this font beside a text in any font. Returns
 * MOTECH_ERR_INVALID for a null out, a size that is not valid, an origin that is not finite or a
 * corner beyond the float range, and writes nothing then.
 */
[[nodiscard]] int motech_font_check(MoTechFontPen pen, MoTechFontQuad *out);

#endif
