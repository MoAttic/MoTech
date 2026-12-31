<!-- motech:generated, do not edit by hand -->
[Prev](achievement_observer.md) | [Up](../../Home.md) | [Next](gamemode_hud.md)

# crt

The settings of the CRT filter, an optional decorator of a GPU device. It draws the lines of an old television over the finished picture: each line is bright in its middle and dark at both ends. It works through the overlay of a show only: no shader and no pass of its own.

- Module: `gpu`
- Header: `include/motech/crt.h`

## Types

- `MoTechCrtMode`: Off hands every show through untouched. On draws the lines.
- `MoTechCrtConfig`: lines is the number of lines that the picture is meant to have. Each line gets the same whole number of output rows, at least MOTECH_CRT_MIN_ROWS, so the real number of lines is near it. depth is the share of its light in percent that the darkest place of a line loses.

---

## Related

- Module: `gpu`
- Uses:
  - [plugin](../../src/core/plugin.md)
- Used By: none
