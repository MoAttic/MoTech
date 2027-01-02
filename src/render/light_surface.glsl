/*
 * The light of a surface and the shadow maps of motech/shadow.h, one body for GLSL 450 and GLSL ES
 * 3.00. It has no version line, no binding and no derivative. It is the shader form of light.c,
 * light_style.c and shadow.c, and MoTechSoftScene is the reference for its result.
 *
 * The host defines these before it:
 *   vec4 motech_light_at(int row)          row of the MoTechLightRow array, four for each light
 *   vec4 motech_tile_at(int row)           row of the MoTechShadowTile array, eight for each tile
 *   float motech_shadow_depth(ivec2 texel) raw depth of the atlas at a texel, row 0 on top
 *   int motech_shadow_side()               the side of the atlas in texels
 *   float motech_light_visibility(int light)
 *                                          share of a light that the walls let through, 1 for all
 *   #define MOTECH_TILE_BALLS             only by a host with a vec4 motech_tile_ball(int tile) of its own, the last
 *                                          row of a tile, for balls that it keeps nearer than the tiles
 *   #define MOTECH_SHADOW_TAPS            1, 4 or 9
 *   #define MOTECH_LIGHT_SPECULAR          1, or 0 to leave the highlights out
 *
 * A surface color in linear light is
 *   motech_light_bend(exposure * (albedo * around + motech_light_surface(...) +
 *                                 motech_light_rim(...)), ceiling) + emissive
 * around is the bake on a surface that has one, and motech_light_ambient or a probe on any other. A
 * bake holds the sky already, so never add both. exposure scales all light and comes before the
 * bend. The bake is one more light and never a floor. A surface without a normal takes only around.
 * A wall with a bake keeps the brightness of that bake best with its highlights off.
 */

const float MOTECH_PI = 3.14159265358979;
const int MOTECH_LIGHT_ROWS = 4;
const int MOTECH_TILE_ROWS = 8;
/* MOTECH_LIGHT_ROW_CONSTANT_FALLOFF of the row flags. */
const int MOTECH_ROW_CONSTANT_FALLOFF = 256;

/* The share of its light that one tile lets through to a point, from 0 to 1. The light of a lamp spreads and that of
 * a sun does not. The place and the normal go through the matrix side by side, one column after the other, so a phone
 * GPU holds one column in its registers and not all four. Every texel is read by its number, so none outside the tile
 * is. */
mediump float motech_shadow_tile(int row, bool sun, vec3 world, mediump vec3 normal) {
    vec4 column = motech_tile_at(row);
    vec4 clip = column * world.x;
    vec4 along_normal = column * normal.x;
    column = motech_tile_at(row + 1);
    clip += column * world.y;
    along_normal += column * normal.y;
    column = motech_tile_at(row + 2);
    clip += column * world.z;
    along_normal += column * normal.z;
    clip += motech_tile_at(row + 3);
    vec4 fit = motech_tile_at(row + 5);
    float w = clip.w;
    clip += along_normal * (fit.y * w);
    vec3 ndc = clip.xyz / clip.w;
    bool held = w > 0.0 && clip.w > 0.0 && abs(ndc.x) < 1.0 && abs(ndc.y) < 1.0 && ndc.z > 0.0 && ndc.z < 1.0;
    if (!held) return 1.0;
    vec4 place = motech_tile_at(row + 4); /* xy the corner, z the side, w the strength */
    vec4 mark = motech_tile_at(row + 6);
    /* Clip w is the distance from a lamp. A sun has w 1 and depth in even steps. */
    float along = sun ? mix(fit.z, fit.w, ndc.z) : clip.w;
    mediump float strength = clamp((fit.w - along) / (mark.w * 0.25), 0.0, 1.0) * place.w;
    float depth = ndc.z - fit.x;
    float side = float(motech_shadow_side());
    ivec2 low = ivec2(place.xy * side + 0.5);
    ivec2 high = low + int(place.z * side + 0.5) - 1;
    vec2 at = ((ndc.xy * vec2(0.5, -0.5) + 0.5) * place.z + place.xy) * side;
#if MOTECH_SHADOW_TAPS == 1
    mediump float lit = step(depth, motech_shadow_depth(clamp(ivec2(at), low, high)));
#elif MOTECH_SHADOW_TAPS == 4
    /* Four neighbors weighed by where the point lies between them. */
    mediump vec2 part = fract(at - 0.5);
    ivec2 first = ivec2(floor(at - 0.5));
    ivec2 a = clamp(first, low, high);
    ivec2 b = clamp(first + 1, low, high);
    mediump vec2 over = vec2(step(depth, motech_shadow_depth(a)), step(depth, motech_shadow_depth(ivec2(b.x, a.y))));
    mediump vec2 under = vec2(step(depth, motech_shadow_depth(ivec2(a.x, b.y))), step(depth, motech_shadow_depth(b)));
    mediump vec2 both = mix(over, under, part.y);
    mediump float lit = mix(both.x, both.y, part.x);
#else
    mediump float lit = 0.0;
    for (int tap = 0; tap < 9; ++tap) {
        vec2 to = at + vec2(float(tap % 3 - 1), float(tap / 3 - 1)) * mark.z;
        lit += step(depth, motech_shadow_depth(clamp(ivec2(floor(to)), low, high)));
    }
    lit /= 9.0;
#endif
    return mix(1.0, lit, strength);
}

#ifndef MOTECH_TILE_BALLS
/* The ball around all that tile number `tile` shades: xyz its middle, w its radius squared. */
vec4 motech_tile_ball(int tile) { return motech_tile_at(tile * MOTECH_TILE_ROWS + 7); }
#endif

/* How much of a light passes the casters of the tiles from number `first` up to `last`, from 0 to 1, without `last`. Each caster holds
 * off the strength of its tile and no more. A host that knows the run of tiles that reaches its draw
 * (motech_light_row_tiles) gives that one, and the light of a sun does not spread. A point outside the ball of a tile
 * reads one row of it. The search for the next ball is a loop of its own: a processor that steps many points at once
 * then runs the lookup as often as its busiest point needs it, and not once for every tile. */
mediump float motech_shadow_run(int first, int last, bool sun, vec3 world, mediump vec3 normal) {
    int tile = first;
    mediump float visible = 1.0;
    while (tile < last) {
        bool inside = false;
        for (; tile < last && !inside; ++tile) {
            vec4 ball = motech_tile_ball(tile);
            vec3 away = world - ball.xyz;
            inside = dot(away, away) < ball.w;
        }
        if (inside) visible *= motech_shadow_tile((tile - 1) * MOTECH_TILE_ROWS, sun, world, normal);
    }
    return visible;
}

/* The same for all tiles of light number `light`. */
mediump float motech_shadow(int light, vec3 world, mediump vec3 normal) {
    vec2 span = motech_light_at(light * MOTECH_LIGHT_ROWS + 3).yz;
    bool sun = motech_light_at(light * MOTECH_LIGHT_ROWS).w <= 0.0;
    return motech_shadow_run(int(span.x), int(span.x) + int(span.y), sun, world, normal);
}

/* The radiance of light number `light` at a point before any shadow. toward is the unit vector to
 * the light. It is black out of range and outside the cone. A lamp out of range reads its first row
 * alone and leaves toward zero. */
vec3 motech_light_reach(int light, vec3 world, out vec3 toward) {
    int row = light * MOTECH_LIGHT_ROWS;
    vec4 place = motech_light_at(row);
    if (place.w <= 0.0) {
        toward = -motech_light_at(row + 2).xyz;
        return motech_light_at(row + 1).rgb;
    }
    vec3 offset = place.xyz - world;
    float square = dot(offset, offset);
    float far = square * place.w * place.w;
    toward = vec3(0.0);
    if (far >= 1.0 || square <= 0.0) return vec3(0.0);
    vec4 glow = motech_light_at(row + 1);
    vec4 aim = motech_light_at(row + 2);
    toward = offset * inversesqrt(square);
    float window = 1.0 - far * far;
    vec4 span = motech_light_at(row + 3);
    bool constant = (int(span.w) & MOTECH_ROW_CONSTANT_FALLOFF) != 0;
    float share = window * window / (constant ? 1.0 : max(square + glow.w * glow.w, 1e-4));
    if (aim.w > -1.5) {
        float inner = span.x;
        float t = clamp((dot(-toward, aim.xyz) - aim.w) / max(inner - aim.w, 1e-6), 0.0, 1.0);
        share *= t * t * (3.0 - 2.0 * t);
    }
    return glow.rgb * share;
}

/* What a surface sends to the eye for a radiance from `toward`: Lambert, and GGX when it is on. */
vec3 motech_light_shade(vec3 normal, vec3 toward, vec3 to_eye, vec3 albedo, float roughness,
                        float metallic) {
    float ndl = dot(normal, toward);
    if (ndl <= 0.0) return vec3(0.0);
#if MOTECH_LIGHT_SPECULAR
    vec3 middle = normalize(to_eye + toward);
    float ndv = max(dot(normal, to_eye), 1e-4);
    float ndh = max(dot(normal, middle), 0.0);
    float rough = max(roughness, 0.04);
    float a2 = rough * rough * rough * rough;
    float denom = ndh * ndh * (a2 - 1.0) + 1.0;
    float spread = a2 / (MOTECH_PI * denom * denom);
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float hidden = (ndl / (ndl * (1.0 - k) + k)) * (ndv / (ndv * (1.0 - k) + k));
    float edge = 1.0 - max(dot(to_eye, middle), 0.0);
    float edge2 = edge * edge;
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    vec3 fresnel = f0 + (1.0 - f0) * (edge2 * edge2 * edge);
    vec3 diffuse = (1.0 - fresnel) * (1.0 - metallic) * albedo / MOTECH_PI;
    return (diffuse + spread * hidden * fresnel / (4.0 * ndv * ndl)) * ndl;
#else
    return albedo * (ndl / MOTECH_PI);
#endif
}

/* The light of `count` lights from number `first` on a surface, each with its own shadow. normal
 * and to_eye have unit length. shadow_tint is what is left of a sun that a caster holds off. What a
 * light gives is complete before its shadow is read, so little waits in a register beside the lookup. */
vec3 motech_light_surface(int first, int count, vec3 world, vec3 normal, vec3 to_eye, vec3 albedo,
                          float roughness, float metallic, vec3 shadow_tint) {
    vec3 sum = vec3(0.0);
    for (int light = first; light < first + count; ++light) {
        vec3 toward;
        vec3 reach = motech_light_reach(light, world, toward);
        /* A point that no light reaches reads no tile. */
        if (dot(normal, toward) <= 0.0 || max(reach.r, max(reach.g, reach.b)) <= 0.0) continue;
        float sun = step(motech_light_at(light * MOTECH_LIGHT_ROWS).w, 0.0);
        vec3 shade = motech_light_shade(normal, toward, to_eye, albedo, roughness, metallic);
        vec3 whole = reach * motech_light_visibility(light) * shade;
        vec3 left = shadow_tint * sun * shade;
        sum += mix(left, whole, motech_shadow(light, world, normal));
    }
    return sum;
}

/* The light from all sides. sky and ground come from motech_light_style_weigh. */
vec3 motech_light_ambient(vec3 normal, vec3 sky, vec3 ground) {
    return mix(ground, sky, normal.y * 0.5 + 0.5);
}

/* The outline of a character, a weapon or a projectile. rim is weighed, direction has unit length
 * and is the way the rim light travels. */
vec3 motech_light_rim(vec3 normal, vec3 to_eye, vec3 rim, vec3 direction) {
    float edge = 1.0 - clamp(dot(normal, to_eye), 0.0, 1.0);
    return rim * (edge * edge * edge * max(-dot(normal, direction), 0.0));
}

/* Bends bright light under the ceiling and keeps its hue, so no pool of light goes flat. */
vec3 motech_light_bend(vec3 color, float ceiling) {
    float knee = ceiling * 0.6;
    float peak = max(color.r, max(color.g, color.b));
    if (peak <= knee) return color;
    float room = ceiling - knee;
    return color * ((knee + room * (1.0 - exp((knee - peak) / room))) / peak);
}
