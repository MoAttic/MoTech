#ifndef MOTECH_WORDMARK_H
#define MOTECH_WORDMARK_H

#include <stdint.h>

/**
 * @module The MoTech wordmark: the lowercase chamfer `motech` of the README banner as one single
 * channel signed distance field. It needs no image file at run time. The stylized m and the other
 * letters are two ranges of columns, so a caller colors each on its own.
 */

#define MOTECH_WORDMARK_ATLAS_W 250u
#define MOTECH_WORDMARK_ATLAS_H 57u
#define MOTECH_WORDMARK_SPLIT 57u    /* first atlas column after the stylized m */
#define MOTECH_WORDMARK_SPREAD 3u    /* atlas pixels from the edge to the 0 and 255 ends */

/**
 * Reads the wordmark.
 * @behavior Returns the single channel 8 bit pixels, MOTECH_WORDMARK_ATLAS_W by
 * MOTECH_WORDMARK_ATLAS_H, row by row.
 * @invariant 128 is the letter edge, larger values are inside and the data is read only. The
 * letters lie MOTECH_WORDMARK_SPREAD pixels inside the sides of the atlas, within one pixel.
 */
[[nodiscard]] const uint8_t *motech_wordmark_atlas(void);

#endif
