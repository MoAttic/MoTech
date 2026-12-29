<!-- motech:generated, do not edit by hand -->
[Prev](ui_screen.md) | [Up](../../Home.md) | [Next](../viewport/viewport.md)

# wordmark

The MoTech wordmark: the lowercase chamfer `motech` of the README banner as one single channel signed distance field. It needs no image file at run time. The stylized m and the other letters are two ranges of columns, so a caller colors each on its own.

- Module: `ui`
- Header: `include/motech/wordmark.h`
- Source: `src/ui/wordmark.c`

## Functions

- `motech_wordmark_atlas`: Returns the single channel 8 bit pixels, MOTECH_WORDMARK_ATLAS_W by MOTECH_WORDMARK_ATLAS_H, row by row.

---

## Related

- Module: `ui`
- Uses: none
- Used By:
  - [extract_screen](extract_screen.md)
