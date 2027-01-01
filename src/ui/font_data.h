#ifndef MOTECH_UI_FONT_DATA_H
#define MOTECH_UI_FONT_DATA_H

#include <stdint.h>

#include "motech/font.h"

/* Private tables of the built in font, defined in font_data.c. */

#define MOTECH_FONT_KERN_COUNT 2952u

/** The kerning adjustment for one pair of glyphs. */
typedef struct MoTechFontKern {
    uint16_t key; /* (left - first) * glyph count + (right - first) */
    int16_t value;
} MoTechFontKern;

extern const unsigned char motech_font_atlas_data[MOTECH_FONT_ATLAS_W * MOTECH_FONT_ATLAS_H];
extern const MoTechFontGlyph motech_font_glyph_data[MOTECH_FONT_GLYPH_COUNT];
extern const MoTechFontGlyph motech_font_check_data;
extern const MoTechFontKern motech_font_kern_data[MOTECH_FONT_KERN_COUNT];

#endif
