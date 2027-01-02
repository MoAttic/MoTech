<!-- motech:generated, do not edit by hand -->
[Prev](text.md) | [Up](../../Home.md) | [Next](tick.md)

# text_run

The texts that were read before. A screen draws the same few texts in every frame. This cache keeps the run of items that each of them was read into, so a text is checked, decoded and looked up in its font once, and again only when it changes. The caller says what an item is: a glyph with its metrics, a cell of an atlas or a byte of another text. An item SHOULD hold no place and no scale, so a text that moves or grows is still the same run. A run is found by the hash of its text in a table that grows, so a read costs the same with ten texts and with a million, and nothing bounds the texts or their length. A new text frees the runs that no read wanted for a whole second. A cache has no lock: a caller with several threads MUST hold its own until it is done with a run.

- Module: `contracts`
- Header: `include/motech/text_run.h`
- Source: `src/core/text_run.c`

## Types

- `MoTechTextRun`: Holds count items one after another, and MOTECH_OK or why the text was read no further.
- `MoTechTextCache`: Counts every read and those that had to make their run, which a caller may read.
- `MoTechTextKey`: Names size bytes of text, which need no end mark, and a tag for everything else that the items depend on, such as the font and the language.
- `MoTechTextMakeFn`: Adds each item with motech_text_run_push and returns MOTECH_OK, or a negative status for a text that cannot be read.

## Functions

- `motech_text_run_push`: Copies item_size bytes behind the items there. The room at least doubles when it grows.
- `motech_text_cache_read`: Returns the run that is held, or calls make for a text that is new or changed. A text that failed has the items before the failure and its status, and the next read makes it again, since a font can still get the glyph that it lacked.
- `motech_text_cache_clear`: Frees all memory of the cache and zeroes it, so it can be used on.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [glyph_cache](../glyph_cache/glyph_cache.md)
