<!-- motech:generated, do not edit by hand -->
[Prev](../input/input.md) | [Up](../../Home.md) | [Next](../look/look.md)

# interp

Generic previous/current interpolation primitives driven only by the engine alpha in 0 to 1. An interpolated pose MUST NOT go back into a simulation.

- Module: `interp`
- Header: `include/motech/interp.h`
- Source: `src/interp/interp.c`

## Types

- `MoTechInterpVec2`: Holds two float components x and y.
- `MoTechInterpTransform`: Holds the position, the yaw around the vertical axis and the per axis scale.
- `MoTechInterpPictureWindow`: Holds dt in seconds and alpha from 0 to 1.

## Functions

- `motech_interp_alpha_valid`: Returns true when alpha is finite and from 0 to 1 inclusive.
- `motech_interp_scalar`: Writes prev at alpha 0, curr at alpha 1 and the blend between them.
- `motech_interp_vec3`: Blends every component like motech_interp_scalar.
- `motech_interp_vec2`: Blends x and y like motech_interp_scalar.
- `motech_interp_wrap_angle`: Writes the angle in radians wrapped into the range from minus pi up to pi.
- `motech_interp_angle`: Writes the blended angle in radians, wrapped into the range from minus pi up to pi.
- `motech_interp_quat`: Writes the normalized blend of two unit rotations. At the turn of one tick it differs from an even turn by less than a pixel can show. Two rotations exactly half a turn apart are accepted: both ways are equally short and the sign of their dot product picks one.
- `motech_interp_pose`: Blends the position in a straight line and the rotation like motech_interp_quat.
- `motech_interp_transform`: Blends position and scale linearly and the yaw along the shortest arc. The yaw is written wrapped like motech_interp_angle.
- `motech_interp_progress`: Writes how far value lies from start toward end, so a bar or a timeline can use it.
- `motech_interp_progress2`: Writes the fraction of each axis like motech_interp_progress.
- `motech_interp_cadence_due`: Writes how many authored frames at authored_hz have come due after ticks steps of fixed_hz, beyond the last_frame the caller already showed. The caller stores the total (last_frame plus the written count) as its next last_frame, so no state lives here. A fixed rate above the authored rate yields 0 or 1 per tick and a lower one yields several.
- `motech_interp_picture_window`: Writes dt as now minus previous, both in seconds, and alpha as accumulator divided by fixed_dt.

---

## Related

- Module: `interp`
- Uses:
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
- Used By:
  - [conformance_timing](../core/conformance_timing.md)
