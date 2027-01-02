<!-- motech:generated, do not edit by hand -->
[Prev](scene.md) | [Up](../../Home.md) | [Next](shadow.md)

# shader_set

The programs that a renderer builds from one shader text. Each row of a set is a choice of defines. A GPU that draws in tiles skips a pixel behind a nearer surface, but only when the program in front has no discard in its text. So a row whose draws may drop pixels gives two programs, and a draw that keeps all of its own runs the one without the discard. The set makes the lines that stand before the text, and no game writes each pair by hand.

- Module: `render`
- Header: `include/motech/shader_set.h`
- Source: `src/render/shader_set.c`

## Types

- `MoTechShaderRow`: Holds whole lines, each with its line end. `drops_pixels` says that some of its draws drop pixels, so the row has a second program that keeps them all.
- `MoTechShaderSet`: Holds the version line, the line that takes the discard out of the text and the rows.

## Functions

- `motech_shader_program`: Returns the number of the program that draws with a row, for a draw that keeps all of its pixels or for one that may drop some.
- `motech_shader_exists`: Returns false for the second number of a row with one program and past the last row.
- `motech_shader_count`: Returns one for each row and one more for each that drops pixels.
- `motech_shader_head`: Writes the version line, the defines of the row and, for the second program of a row, the line that keeps every pixel.

---

## Related

- Module: `render`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By: none
