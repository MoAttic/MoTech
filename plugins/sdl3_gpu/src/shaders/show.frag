#version 450
#extension GL_GOOGLE_include_directive : require
#include "picture.glsl"

// Shows a block of the target, or of two targets, stretched over dest.
layout(set = 2, binding = 0) uniform sampler2D even;
layout(set = 2, binding = 1) uniform sampler2D odd;
layout(set = 3, binding = 0, std140) uniform Look {
    ivec4 source;
    ivec4 dest;
    vec4 look;  // brightness
    ivec4 view; // linear, height of a turned picture
};
layout(location = 0) out vec4 o_color;

void main() {
    vec2 at = vec2(ivec2(gl_FragCoord.xy) - dest.xy) + 0.5;
    at = vec2(source.xy) + at * vec2(source.zw) / vec2(dest.zw);
    vec4 c = picture(even, odd, at, View(source, view.x != 0, false, view.y));
    o_color = vec4(c.rgb * look.x, 1.0);
}
