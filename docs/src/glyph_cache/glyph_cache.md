<!-- motech:generated, do not edit by hand -->
[Prev](../frame_limit/frame_limit.md) | [Up](../../Home.md) | [Next](../gpu/gl_api.md)

# glyph_cache

The glyphs of bitmap fonts that arrive one by one, and the lines laid out with them. A title hands a glyph over when it first draws it and the cache keeps a copy, as many as there are. A line of UTF-8 is read once into its glyphs and placed from them in every frame. The pen adds up as floats from the start of the line in each call and is never rounded, so a line that was read before lands on the same bits as a new one. Every glyph has a number, by which a renderer finds its texture with no search. A cache has no lock.

- Module: `glyph_cache`
- Header: `include/motech/glyph_cache.h`
- Source: `src/glyph_cache/glyph_cache.c`

## Types

- `MoTechGlyphKey`: Holds the font, by any number that the title gives it, and the code point.
- `MoTechGlyph`: Holds its size in texels, the cell that the pen moves by, its image in the format of the title and its number, which counts the glyphs kept before it.
- `MoTechGlyphPullFn`: Returns 1 for a font without pairs. next is the code point after it, or 0 at the end.
- `MoTechGlyphCache`: A title sets pull and blank before the first line and reads generation, which counts the clears.
- `MoTechGlyphLine`: Names size bytes of UTF-8 in one font, the left and top of the line and both scales.
- `MoTechGlyphPlace`: Holds its code point, its exact rectangle and its number in the cache.

## Functions

- `motech_glyph_cache_keep`: Copies the texels and gives the glyph the next number. The first glyph of a key stays, and a later one is not read.
- `motech_glyph_cache_find`: Returns the glyph, or null for a key that has none.
- `motech_glyph_cache_layout`: Writes one place for each glyph and their number. A null out counts alone. The text is read into its glyphs when it is new, and not again at another place or scale.
- `motech_glyph_cache_clear`: Frees all memory, adds one to generation and leaves pull and blank as they are.

---

## Related

- Module: `glyph_cache`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [text_run](../core/text_run.md)
  - [utf8](../core/utf8.md)
- Used By: none
