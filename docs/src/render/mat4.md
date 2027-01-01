<!-- motech:generated, do not edit by hand -->
[Prev](lighting.md) | [Up](../../Home.md) | [Next](material.md)

# mat4

The 4x4 matrix that places a mesh in a scene. Matrices are column major and affine, and the last row of one MUST be 0 0 0 1.

- Module: `render`
- Header: `include/motech/mat4.h`
- Source: `src/render/mat4.c`

## Types

- `MoTechMat4`: Holds 16 floats of a 4x4 matrix.

## Functions

- `motech_mat4_identity`: Returns the matrix that changes nothing.
- `motech_mat4_translation`: Returns the matrix that moves a point by the offset.
- `motech_mat4_scaling`: Returns the matrix that scales each axis by its factor.
- `motech_mat4_rotation_y`: Returns the rotation matrix around Y.
- `motech_mat4_mul`: Returns the product of a and b.
- `motech_mat4_point`: Returns the point moved by the matrix.
- `motech_mat4_direction`: Returns the direction turned by the matrix.

---

## Related

- Module: `render`
- Uses:
  - [vec3](../../include/motech/vec3.md)
- Used By:
  - [gpu_draw](../../include/motech/gpu_draw.md)
  - [combiner](combiner.md)
  - [scene](scene.md)
  - [world](world.md)
