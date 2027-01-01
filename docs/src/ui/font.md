<!-- motech:generated, do not edit by hand -->
[Prev](extract_screen.md) | [Up](../../Home.md) | [Next](font_data.md)

# font

Built in default font: a prebaked single channel signed distance field atlas of Metropolis SemiBold for printable ASCII 32 through 126. It has proportional metrics, kerning, measure and quad layout. The atlas also holds one check mark, which is no character of a text and has a call of its own. The atlas is static read only data and needs no font file at run time. Text MUST stay inside that range, or the call returns MOTECH_ERR_NOT_FOUND. A pixel size is valid when it is finite and at least FLT_MIN, so a subnormal size is refused like 0.

- Module: `ui`
- Header: `include/motech/font.h`
- Source: `src/ui/font.c`

## Types

- `MoTechFontGlyph`: Holds the atlas rectangle x, y, w, h in pixels and the advance in em units of MOTECH_FONT_UNITS_PER_EM. The offset xoff, yoff places the rectangle from the pen on the baseline in baked pixels (y grows down).
- `MoTechFontQuad`: Holds the screen corners x0, y0, x1, y1 and the atlas texture corners u0, v0, u1, v1.
- `MoTechFontPen`: Holds the pixel size, the x of the pen and the y of the baseline.

## Functions

- `motech_font_atlas`: Returns the single channel 8 bit pixels, MOTECH_FONT_ATLAS_W by MOTECH_FONT_ATLAS_H, row by row.
- `motech_font_glyph`: Copies the glyph of a printable ASCII code point into out.
- `motech_font_kerning`: Stores the pen shift between two code points at the pixel size in out.
- `motech_font_ascent`: Returns the distance from the baseline up to the line top at the pixel size.
- `motech_font_descent`: Returns the distance from the baseline down to the line bottom at the pixel size.
- `motech_font_line_height`: Returns the distance between two baselines at the pixel size.
- `motech_font_sdf_range`: Returns the number of screen pixels from the glyph edge to the end of the field at the pixel size.
- `motech_font_measure`: Stores the advance width of the NUL terminated string at the pixel size, kerning included.
- `motech_font_layout`: Writes one quad per glyph with ink for the string with the pen starting at pen.x on the baseline pen.baseline_y.
- `motech_font_check`: Writes the quad of the check mark with the pen at pen.x on the baseline pen.baseline_y. Its ink starts at the pen, stands on the baseline and is MOTECH_FONT_CHECK_ADVANCE wide.

---

## Related

- Module: `ui`
- Uses:
  - [status](../../include/motech/status.md)
- Used By:
  - [extract_screen](extract_screen.md)
  - [inset_screen](inset_screen.md)
