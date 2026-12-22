<!-- motech:generated, do not edit by hand -->
[Prev](status.md) | [Up](../../Home.md) | [Next](../../src/audio/audio.md)

# vec3

The 3D vector type and its float math, shared by physics and the scene renderer.

- Module: `contracts`
- Header: `include/motech/vec3.h`

## Types

- `MoTechVec3`: Holds three float components x, y and z.

## Functions

- `motech_vec3`: Returns the vector with the given components.
- `motech_vec3_add`: Returns a plus b, component by component.
- `motech_vec3_sub`: Returns a minus b, component by component.
- `motech_vec3_scale`: Returns a with every component multiplied by s.
- `motech_vec3_dot`: Returns the sum of the component products of a and b.
- `motech_vec3_cross`: Returns a cross b, a vector perpendicular to both in a right handed frame.
- `motech_vec3_length`: Returns the Euclidean length of a.
- `motech_vec3_normalize`: Returns a divided by its length. A zero or non finite vector gives {0, 0, 0}.

---

## Related

- Module: `contracts`
- Uses: none
- Used By: [interp](../../src/interp/interp.md), [physics](../../src/physics/physics.md), [scene](../../src/render/scene.md)
