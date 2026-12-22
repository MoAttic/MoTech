<!-- motech:generated, do not edit by hand -->
[Prev](../input/input.md) | [Up](../../Home.md) | [Next](../net/net.md)

# interp

Generic previous/current interpolation primitives driven only by the engine alpha in 0 to 1.

- Module: `interp`
- Header: `include/motech/interp.h`
- Source: `src/interp/interp.c`

## Types

- `MoTechInterpVec2`: Holds two float components x and y.
- `MoTechInterpTransform`: Holds the position, the yaw around the vertical axis and the per axis scale.

## Functions

- `motech_interp_alpha_valid`: Returns true when alpha is finite and from 0 to 1 inclusive.
- `motech_interp_scalar`: Writes prev at alpha 0, curr at alpha 1 and the blend between them.
- `motech_interp_vec3`: Blends every component like motech_interp_scalar.
- `motech_interp_vec2`: Blends x and y like motech_interp_scalar.
- `motech_interp_wrap_angle`: Writes the angle in radians wrapped into the range from minus pi up to pi.
- `motech_interp_angle`: Writes the blended angle in radians, wrapped into the range from minus pi up to pi.
- `motech_interp_transform`: Blends position and scale linearly and the yaw along the shortest arc.
- `motech_interp_progress`: Writes how far value lies from start toward end, so a bar or a timeline can use it.
- `motech_interp_progress2`: Writes the fraction of each axis like motech_interp_progress.

---

## Related

- Module: `interp`
- Uses: [status](../../include/motech/status.md), [vec3](../../include/motech/vec3.md)
- Used By: [conformance_timing](../core/conformance_timing.md)
