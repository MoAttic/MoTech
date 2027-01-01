#version 450
#extension GL_GOOGLE_include_directive : require
/* A surface of a level as a game draws it, with every feature on: a picture, a normal map, fog, and for a lit one a bake or
 * the light from all sides, lamps and their shadows. DRAW_ROLE names the surface, DRAW_COMBINER 1 mixes its color by two cycles
 * and DRAW_CUTOUT 1 drops its clear texels. The light comes first and the texel last, so the loop over the lamps keeps as little
 * as it can beside it. */
#define DRAW_PLAIN 0
#define DRAW_WALL 1
#define DRAW_BODY 2
#define DRAW_HELD 3
#define DRAW_LIT (DRAW_ROLE != DRAW_PLAIN)
#ifndef MOTECH_SHADOW_TAPS
#define MOTECH_SHADOW_TAPS 9
#endif
#define MOTECH_LIGHT_SPECULAR 0
layout(location = 0) in vec4 vertex_color;
layout(location = 1) in vec2 vertex_uv;
layout(location = 2) in vec2 vertex_clip;
layout(location = 4) in vec3 vertex_world;
layout(location = 5) in vec3 vertex_normal;
layout(location = 0) out vec4 output_color;
layout(set = 2, binding = 0) uniform sampler2D color_texture;
#if DRAW_LIT
layout(set = 2, binding = 1) uniform sampler2D shadow_atlas;
layout(set = 2, binding = 2) uniform sampler2D bake_light;
layout(set = 2, binding = 3) uniform sampler2D bake_visibility;
layout(set = 2, binding = 4) uniform sampler2D normal_map;
layout(set = 2, binding = 8, std430) readonly buffer Lights {
    vec4 data[];
} lights;
layout(set = 2, binding = 9, std430) readonly buffer Tiles {
    vec4 data[];
} tiles;
#endif
layout(set = 3, binding = 0, std140) uniform Material {
    vec4 eye;       /* w the number of lights */
    vec4 fog;       /* rgb its color, a 1 for fog */
    vec4 range;     /* x where fog starts, y where it is full, z the alpha below which a texel is dropped */
    vec4 tint;      /* rgb a color over the surface, a how much of it */
    vec4 level;     /* x the exposure, y the ceiling, z the scale of the bake */
    vec4 sky;
    vec4 ground;
    vec4 rim;
    vec4 rim_way;
    vec4 primary;
    vec4 environment;
    vec4 combine[4]; /* the selectors: color and alpha of the first cycle, then of the second */
} material;

#if DRAW_LIT
vec4 motech_light_at(int row) { return lights.data[row]; }
vec4 motech_tile_at(int row) { return tiles.data[row]; }
float motech_shadow_depth(ivec2 texel) { return texelFetch(shadow_atlas, texel, 0).r; }
int motech_shadow_side() { return textureSize(shadow_atlas, 0).x; }
vec4 wall_visibility = vec4(1.0);
float motech_light_visibility(int light) { return wall_visibility[light & 3]; }
#include "light_surface.glsl"

/* The normal of the map. The tangents follow the texture on the screen. */
vec3 surface_normal(vec3 normal) {
    vec3 tilt = (texture(normal_map, vertex_uv).xyz * 255.0 - 128.0) / 127.0;
    vec3 across = dFdx(vertex_world);
    vec3 down = dFdy(vertex_world);
    vec3 first = cross(down, normal);
    vec3 second = cross(normal, across);
    vec2 uv_across = dFdx(vertex_uv);
    vec2 uv_down = dFdy(vertex_uv);
    float side = sign(dot(across, first));
    vec3 right = side * (uv_across.x * first + uv_down.x * second);
    vec3 up = -side * (uv_across.y * first + uv_down.y * second);
    float longest = max(dot(right, right), dot(up, up));
    return normalize((right * tilt.x + up * tilt.y) * inversesqrt(max(longest, 1e-24)) + normal * tilt.z);
}

/* All light on the surface. Its color multiplies every part of it. */
vec3 surface_light() {
    vec3 normal = surface_normal(normalize(vertex_normal));
    vec3 to_eye = normalize(material.eye.xyz - vertex_world);
#if DRAW_ROLE == DRAW_WALL
    vec3 stored = textureLod(bake_light, vertex_color.rg, 0.0).rgb;
    vec3 around = stored * stored * material.level.z;
    wall_visibility = textureLod(bake_visibility, vertex_color.rg, 0.0);
#else
    vec3 around = motech_light_ambient(normal, material.sky.rgb, material.ground.rgb);
#endif
#if DRAW_ROLE == DRAW_BODY
    around += motech_light_rim(normal, to_eye, material.rim.rgb, material.rim_way.xyz);
#endif
    vec3 lamps = motech_light_surface(0, int(material.eye.w), vertex_world, normal, to_eye, vec3(1.0), 1.0, 0.0, vec3(0.0));
#if DRAW_ROLE == DRAW_HELD
    lamps = motech_light_bend(lamps, material.level.y * 0.5);
#endif
    return (around + lamps) * material.level.x;
}
vec3 to_linear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }
vec3 to_screen(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}
#endif

#if DRAW_COMBINER
#include "combiner.glsl"
#endif

void main() {
#if DRAW_LIT
    vec3 light = surface_light();
    vec4 shade = vec4(1.0);
#else
    vec4 shade = vertex_color;
#endif
    vec4 texel = texture(color_texture, vertex_uv);
#if DRAW_COMBINER
    MoTechCombine from = MoTechCombine(texel, shade, material.primary, material.environment);
    vec4 color = motech_combine_cycle(material.combine[0], material.combine[1], from, vec4(0.0));
    color = motech_combine_cycle(material.combine[2], material.combine[3], from, color);
#else
    vec4 color = texel * shade;
#endif
    color.rgb = mix(color.rgb, material.tint.rgb, material.tint.a);
#if DRAW_CUTOUT
    if (color.a < material.range.z) discard;
#endif
#if DRAW_LIT
    color.rgb = to_screen(motech_light_bend(to_linear(color.rgb) * light, material.level.y));
#endif
    float along = vertex_clip.x / max(vertex_clip.y, 1e-6);
    float fog = clamp((along - material.range.x) / max(material.range.y - material.range.x, 1e-6), 0.0, 1.0);
    color.rgb = mix(color.rgb, material.fog.rgb, fog * material.fog.a);
    output_color = color;
}
