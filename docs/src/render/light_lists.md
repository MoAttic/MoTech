<!-- motech:generated, do not edit by hand -->
[Prev](light.md) | [Up](../../Home.md) | [Next](light_reach.md)

# light_lists

The lists of numbers that the draws of a picture hand their shader, such as the lights that reach a draw. They lie in rows of four floats behind the light rows, where the shader reads them, so no uniform block holds a list and no list has a fixed length. Draws with equal lists share one, such as one wall in many views. Nothing here locks.

- Module: `render`
- Header: `include/motech/light_lists.h`
- Source: `src/render/light_lists.c`

## Types

- `MoTechLightLists`: Holds rows of four floats and finds a list by its content in constant time.

## Functions

- `motech_light_lists_create`: Allocates the holder alone.
- `motech_light_lists_destroy`: Frees the rows with them.
- `motech_light_lists_begin`: Forgets every list and keeps the memory.
- `motech_light_lists_add`: Writes the row the list starts in, counted from the first row of the lists. A list whose count and bits are those of one before takes the place of that one. The rest of a last row is zero. An empty list takes no row and starts in row 0.
- `motech_light_lists_rows`: Returns the first float and writes the count of rows.

---

## Related

- Module: `render`
- Uses:
  - [status](../../include/motech/status.md)
- Used By: none
