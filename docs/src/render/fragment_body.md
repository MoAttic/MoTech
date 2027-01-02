<!-- motech:generated, do not edit by hand -->
[Prev](fill.md) | [Up](../../Home.md) | [Next](light.md)

# fragment_body

Which fragment body a draw runs, for a renderer that builds one surface shader in several sizes. A body that can do all a draw might ask for steps every pixel over branches that the draw never takes, and a phone runs out of registers in it. So each draw runs the smallest body that holds what it needs. The choice knows no device and no shader text.

- Module: `render`
- Header: `include/motech/fragment_body.h`
- Source: `src/render/fragment_body.c`

## Types

- `MoTechFragmentBody`: Names what each can do beside sampling one texture. The lit ones add the lights and their shadows, with the texels that a shadow edge reads (MOTECH_SHADOW_TAPS of src/render/light_surface.glsl).
- `MoTechFragmentColor`: Names the one source of the color before light and fog.
- `MoTechFragmentNeeds`: Holds the color and each step that the flat body leaves out.

## Functions

- `motech_fragment_body`: A lit draw with a combiner has one body for every shadow edge. Any other lit draw takes the body of the most texels at or under those it asks for, and that of one texel for none.

---

## Related

- Module: `render`
- Uses:
  - [safety](../../include/motech/safety.md)
- Used By: none
