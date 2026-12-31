<!-- motech:generated, do not edit by hand -->
[Prev](gpu_overlay.md) | [Up](../../Home.md) | [Next](pack_fault.md)

# oled_care

The settings of the OLED health filter, an optional decorator of a GPU device. It moves the picture and its overlay by a few pixels over time and lowers their brightness a little, so that no static element holds the same pixels at full drive. It works through the fields of a show only: no shader and no pass of its own.

- Module: `gpu`
- Header: `include/motech/oled_care.h`

## Types

- `MoTechOledCareMode`: Off hands every show through untouched. Gentle is hard to see. Strong protects more and can be seen.
- `MoTechOledCareConfig`: shift_px is the radius of the square orbit that dest walks, one pixel in every step_ns. picture_scale multiplies the brightness of the show. overlay_scale multiplies the rgb of every overlay quad and leaves its alpha.

---

## Related

- Module: `gpu`
- Uses:
  - [plugin](../../src/core/plugin.md)
- Used By: none
