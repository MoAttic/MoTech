#version 450
#extension GL_GOOGLE_include_directive : require
#include "picture.glsl"

// Draws the texel of an overlay quad times its color. A range above 0 turns the alpha of the texel,
// which is then a distance, into the cover of the pixel.
layout(set = 2, binding = 0) uniform sampler2D atlas;
layout(set = 3, binding = 0, std140) uniform Kind {
    ivec4 kind; // textured, linear, repeated
};
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_tint;
layout(location = 2) flat in float v_range;
layout(location = 0) out vec4 o_color;
const float EDGE = 128.0 / 255.0;

void main() {
    vec4 c = vec4(1.0);
    if (kind.x != 0) {
        ivec2 size = textureSize(atlas, 0);
        vec2 uv = kind.z != 0 ? v_uv - floor(v_uv) : v_uv;
        vec2 at = clamp(uv, 0.0, 1.0) * vec2(size);
        c = picture(atlas, atlas, at, View(ivec4(0, 0, size), kind.y != 0, kind.z != 0, 0));
    }
    if (v_range > 0.0) {
        c = vec4(1.0, 1.0, 1.0, clamp((c.a - EDGE) * v_range + 0.5, 0.0, 1.0));
    }
    o_color = c * v_tint;
}
