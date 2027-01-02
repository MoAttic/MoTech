<!-- motech:generated, do not edit by hand -->
[Prev](gamemode_hud.md) | [Up](../../Home.md) | [Next](gpu_overlay.md)

# gpu_draw

What one GPU draw is made of: the vertex, the blend, the sampler and the pipeline. A title includes motech/gpu.h, which includes this header. Every vertex field MUST be finite and w MUST be above 0. A draw takes its vertices from its list, or from a static mesh of the device that a matrix places and up to three bones may pose and light.

- Module: `gpu`
- Header: `include/motech/gpu_draw.h`

## Types

- `MoTechGpuRect`: Names a block of pixels of a target, a texture or the output.
- `MoTechGpuBlendEquation`: `ADD` sums both, `SUBTRACT` is fragment minus pixel and `REVERSE_SUBTRACT` pixel minus fragment.
- `MoTechGpuBlendFactor`: Takes the weight from the fragment, the stored pixel or the constant of the blend. DESTINATION_COLOR weights each channel by the same channel of the stored pixel. As the source factor over a ZERO destination it multiplies the fragment into the pixel.
- `MoTechGpuCompare`: Compares the value of the fragment on the left with the reference or the stored depth on the right.
- `MoTechGpuTexFunction`: Names one of four functions. MoTechGpuPipeline says how `one` scales T and V.
- `MoTechGpuWrap`: Maps an index to one inside the level, for each axis on its own.
- `MoTechGpuSpace`: `TARGET` takes x and y in target pixels and z as the depth. `CLIP` takes x, y, z and w with +y up, z 0 at the near plane and w at the far plane. It stores 1 - z / w as the depth.
- `MoTechGpuBlend`: rgb is fragment * source_scale * source, combined with pixel * destination.
- `MoTechGpuSampler`: Coordinates are s / q and t / q times the size of the level. Linear filtering is bilinear inside one level. With mip_linear the level is the nearest whole number to the log2 of the texel step plus lod_bias. Without it the level is 0.
- `MoTechGpuSkinVertex`: Binds the vertex to one whole bone and holds its normal in the space of that bone.
- `MoTechGpuBone`: to_model is column major and takes a position of the bone to the model. Each direction points to one light, in the space of the bone.
- `MoTechGpuSkin`: Each vertex follows its one bone: clip = to_clip * to_model[bone] * (x, y, z, w). L[i] is max(0, dot(directions[i], normal)) with the directions of that bone. Then rgb is min(rgb * (L[0] * light_colors[0] + L[1] * light_colors[1] + L[2] * light_colors[2] + ambient), most) and alpha is min(alpha, most). The color of the placement multiplies after that. Both sides of a triangle are drawn.
- `MoTechGpuPlacement`: The device takes clip = to_clip * (x, y, z, w) of each vertex, with to_clip column major and clip in the CLIP space, and multiplies the vertex color by `color`, channel by channel. Every other field of the vertex stays. With a skin, its bones pose and light the vertex first.
- `MoTechGpuPipeline`: The order is texture, fog, alpha test, forced alpha, depth as color, depth test, blend, mask. `one` is the stored value that counts as 1 in vertex colors and texel alpha. It is 1 for a usual title and 128 / 255 where 128 stands for full. Without a texture rgb is V * one and alpha is V. With one, texel rgb is the stored value and texel alpha is the stored value / one. The V.a term of the highlights is then V.a * one. A lightmap multiplies the rgb of the result by its texel rgb, before the fog, and keeps the alpha. It reads u2 and v2 of the vertex, which q does not divide. Fog mixes from fog_color at 0 to the fragment at 1. With depth_color the fragment takes the color that motech_gpu_depth_color gives for its depth in place of its own, so a pass shows the depth of lists and placed meshes alike.
- `MoTechGpuVertex`: Attributes are interpolated with perspective from w. In `TARGET` space w is 1.
- `MoTechGpuDraw`: Without a placement in the pipeline it draws the vertices of its list three at a time, in order. With one it draws the mesh of the placement: first_vertex and vertex_count then count in the indices of that mesh.

---

## Related

- Module: `gpu`
- Uses:
  - [safety](safety.md)
- Used By:
  - [gpu_overlay](gpu_overlay.md)
  - [gpu](../../src/gpu/gpu.md)
  - [world](../../src/render/world.md)
