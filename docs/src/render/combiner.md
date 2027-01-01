<!-- motech:generated, do not edit by hand -->
[Prev](../prompt/prompt.md) | [Up](../../Home.md) | [Next](light.md)

# combiner

A color combiner of one or two cycles, as the consoles of the nineties had it. A cycle gives (a - b) * c + d for the color and for the alpha, each from a source that the draw names. The names are resolved here once for a draw, so a - b, c and d reach the shader as sums of the texel, the shade and the result of the cycle before. src/render/combiner.glsl only multiplies and adds.

- Module: `render`
- Header: `include/motech/combiner.h`
- Source: `src/render/combiner.c`

## Types

- `MoTechCombineSource`: Names the color or the alpha of a source. In the alpha of a cycle both stand for the alpha.
- `MoTechCombineCycle`: Holds the sources of a, b, c and d for the color and for the alpha.
- `MoTechCombineForms`: Holds a - b, c and d in this order. Row 2i of the color weighs the color of the texel, of the shade and of the last cycle and then the alpha of the texel. Row 2i + 1 is an even color and then the weight of the alpha of the shade. Row 6 weighs the alpha of the last cycle for each of the three. The last three rows weigh the alphas of the texel, the shade and the last cycle, then add an even one.

## Functions

- `motech_combine_pack`: Fills the forms of the cycle under the primary and the environment color of the draw. Returns MOTECH_ERR_INVALID for a null argument or an unknown source.

---

## Related

- Module: `render`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [mat4](mat4.md)
- Used By: none
