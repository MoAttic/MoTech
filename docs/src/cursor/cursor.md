<!-- motech:generated, do not edit by hand -->
[Prev](../core/weapon.md) | [Up](../../Home.md) | [Next](../decal/decal.md)

# cursor

The custom mouse cursor: two pack images, a hotspot, the draw choice and the quad. A decoder MUST supply both of its callbacks.

- Module: `cursor`
- Header: `include/motech/cursor.h`
- Source: `src/cursor/cursor.c`

## Types

- `MoTechCursorKind`: Names the cursor choice: nothing, the normal image or the hover image.
- `MoTechCursorDecoder`: Turns the bytes of one pack file into a MoTechImage through `decode`, and frees the pixels of an image that `decode` made through `release`.
- `MoTechCursorHotspot`: Holds the pointer tip as fractions of the image width and height.
- `MoTechCursorPlace`: Holds the pointer position in surface units and the integer scale of the image.
- `MoTechCursorSet`: Holds the normal and the hover image, the hotspot as fractions of the image size and the pack generation the images came from. It also holds the decoder that owns their pixels.

## Functions

- `motech_cursor_load`: Reads MOTECH_CURSOR_PATH_NORMAL and MOTECH_CURSOR_PATH_HOVER through the pack, decodes each through the decoder and stores them with the hotspot and the generation. A missing file gives MOTECH_ERR_NOT_FOUND, a missing callback MOTECH_ERR_CONTRACT and an empty file or an empty or oversize image MOTECH_ERR_FORMAT. A null set or a hotspot outside 0 to 1 gives MOTECH_ERR_INVALID. A failed read or decode passes its negative status through, and any other failing result reads as MOTECH_ERR_IO for a read and MOTECH_ERR_FORMAT for a decode.
- `motech_cursor_reload_if`: Does nothing when the set is loaded from the same generation and sets `reloaded` to false. Otherwise it loads again with the stored hotspot and sets `reloaded` to true. An empty or null set or a null `reloaded` gives MOTECH_ERR_INVALID.
- `motech_cursor_unload`: Releases both images through the stored decoder and empties the set.
- `motech_cursor_scale`: Returns the larger of 1 and the nearest integer of target_height divided by reference_height, with halves rounded up.
- `motech_cursor_decide`: Returns MOTECH_CURSOR_HIDDEN when the pointer is absent, the custom cursor is off or the pointer is captured. Otherwise it returns MOTECH_CURSOR_HOVER over a hoverable target and MOTECH_CURSOR_NORMAL elsewhere.
- `motech_cursor_quad`: Writes a white textured quad of the chosen image at `scale` times its size, moved so the hotspot sits on the pointer position.

---

## Related

- Module: `cursor`
- Uses:
  - [status](../../include/motech/status.md)
  - [vfs](../pack/vfs.md)
  - [render](../render/render.md)
- Used By: none
