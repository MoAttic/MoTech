<!-- motech:generated, do not edit by hand -->
[Prev](../ui/ui_screen.md) | [Up](../../Home.md) | Next

# viewport

Generic normalized layout, aspect derivation and safe inset math for any surface size. A surface size MUST be finite and positive.

- Module: `viewport`
- Header: `include/motech/viewport.h`
- Source: `src/viewport/viewport.c`

## Types

- `MoTechViewportRect`: Holds the origin x, y and the size w, h as floats.
- `MoTechNormRect`: Holds the origin x, y and the size w, h as fractions of the surface.
- `MoTechNormInsets`: Holds the four normalized insets.
- `MoTechViewportOrientation`: Names whether a surface is wider than tall, taller than wide or square.
- `MoTechViewportSize`: Holds the width and the height.
- `MoTechViewportLimit`: Holds the longest side and the most pixels.

## Functions

- `motech_viewport_aspect`: Writes width divided by height.
- `motech_viewport_orientation`: Writes whether the size is wide, tall or square.
- `motech_viewport_width_for`: Writes height times aspect.
- `motech_viewport_height_for`: Writes width divided by aspect.
- `motech_viewport_unit`: Writes the smaller of width and height.
- `motech_viewport_fit`: Writes the fitted rectangle in surface units.
- `motech_viewport_clamp`: Writes the size unchanged when it fits. Otherwise it writes the same shape at the largest scale, rounded down, whose sides are at most max_side and whose pixels are at most max_pixels.
- `motech_viewport_resolve`: Scales x and w by the width and y and h by the height.
- `motech_viewport_normalize`: Divides x and w by the width and y and h by the height.
- `motech_viewport_safe_insets`: Writes the same normalized fraction on all four sides.
- `motech_viewport_inset`: Writes the rectangle left inside the insets, in surface units.

---

## Related

- Module: `viewport`
- Uses:
  - [status](../../include/motech/status.md)
- Used By:
  - [conformance_timing](../core/conformance_timing.md)
  - [pointer](../pointer/pointer.md)
  - [touch](../touch/touch.md)
