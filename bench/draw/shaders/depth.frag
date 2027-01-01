#version 450
/* The fragment stage of a shadow tile. DRAW_CUTOUT 1 leaves out the clear texels of a caster, and 0 is for a solid one. */
layout(location = 0) in vec2 vertex_uv;
#if DRAW_CUTOUT
layout(set = 2, binding = 0) uniform sampler2D color_texture;
#endif
void main() {
#if DRAW_CUTOUT
    if (texture(color_texture, vertex_uv).a < 0.25) discard;
#endif
}
