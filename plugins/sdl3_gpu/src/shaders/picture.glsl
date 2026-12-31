// Samples a block of two textures that are woven by row, step by step as the OpenGL device does. A
// turned picture has its lowest row first, and `turned` is then its height.
const float TIE = 1.0 / 256.0;

struct View {
    ivec4 box;
    bool linear;
    bool wraps;
    int turned;
};

// a wrapped place is at most one pixel outside of the block
vec4 pixel(sampler2D even, sampler2D odd, ivec2 at, View view) {
    ivec4 box = view.box;
    ivec2 p = view.wraps ? (at - box.xy + box.zw) % box.zw + box.xy
                         : clamp(at, box.xy, box.xy + box.zw - 1);
    ivec2 stored = ivec2(p.x, view.turned > 0 ? view.turned - 1 - p.y : p.y);
    return p.y % 2 == 0 ? texelFetch(even, stored, 0) : texelFetch(odd, stored, 0);
}

vec4 picture(sampler2D even, sampler2D odd, vec2 at, View view) {
    if (!view.linear) {
        return pixel(even, odd, ivec2(floor(at + TIE)), view);
    }
    at -= 0.5;
    ivec2 p = ivec2(floor(at));
    vec2 part = at - vec2(p);
    vec4 top = mix(pixel(even, odd, p, view), pixel(even, odd, p + ivec2(1, 0), view), part.x);
    vec4 low = mix(pixel(even, odd, p + ivec2(0, 1), view),
                   pixel(even, odd, p + ivec2(1, 1), view), part.x);
    return mix(top, low, part.y);
}
