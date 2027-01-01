/*
 * A color combiner of one or two cycles, each (a - b) * c + d for the color and for the alpha, one
 * body for GLSL 450 and GLSL ES 3.00. It has no version line and no binding.
 *
 * A selector is a whole number in a float. Each input is a sum over all sources with one weight of 1.
 * The weights and the constant sources hang on the draw alone, so a driver works them out once for a
 * draw and no pixel steps a chain of branches.
 */

const float MOTECH_COMBINE_LAST = 0.0;
const float MOTECH_COMBINE_TEXEL = 1.0;
const float MOTECH_COMBINE_PRIMARY = 2.0;
const float MOTECH_COMBINE_SHADE = 3.0;
const float MOTECH_COMBINE_ENVIRONMENT = 4.0;
const float MOTECH_COMBINE_ONE = 5.0;
const float MOTECH_COMBINE_ZERO = 6.0;
const float MOTECH_COMBINE_TEXEL_ALPHA = 7.0;
const float MOTECH_COMBINE_SHADE_ALPHA = 8.0;
const float MOTECH_COMBINE_PRIMARY_ALPHA = 9.0;
const float MOTECH_COMBINE_ENVIRONMENT_ALPHA = 10.0;
const float MOTECH_COMBINE_LAST_ALPHA = 11.0;

/* What the inputs of a cycle choose from. */
struct MoTechCombine {
    vec4 texel;
    vec4 shade;
    vec4 primary;
    vec4 environment;
};

float motech_combine_is(float selector, float source) {
    return selector == source ? 1.0 : 0.0;
}

vec3 motech_combine_color(float selector, MoTechCombine from, vec4 last) {
    vec3 even = from.primary.rgb * motech_combine_is(selector, MOTECH_COMBINE_PRIMARY) +
                from.environment.rgb * motech_combine_is(selector, MOTECH_COMBINE_ENVIRONMENT) +
                motech_combine_is(selector, MOTECH_COMBINE_ONE) +
                from.primary.a * motech_combine_is(selector, MOTECH_COMBINE_PRIMARY_ALPHA) +
                from.environment.a * motech_combine_is(selector, MOTECH_COMBINE_ENVIRONMENT_ALPHA);
    return from.texel.rgb * motech_combine_is(selector, MOTECH_COMBINE_TEXEL) +
           from.shade.rgb * motech_combine_is(selector, MOTECH_COMBINE_SHADE) +
           last.rgb * motech_combine_is(selector, MOTECH_COMBINE_LAST) +
           (from.texel.a * motech_combine_is(selector, MOTECH_COMBINE_TEXEL_ALPHA) +
            from.shade.a * motech_combine_is(selector, MOTECH_COMBINE_SHADE_ALPHA) +
            last.a * motech_combine_is(selector, MOTECH_COMBINE_LAST_ALPHA)) +
           even;
}

/* The alpha of a source stands for both of its selectors. */
float motech_combine_alpha(float selector, MoTechCombine from, vec4 last) {
    float texel = motech_combine_is(selector, MOTECH_COMBINE_TEXEL) +
                  motech_combine_is(selector, MOTECH_COMBINE_TEXEL_ALPHA);
    float shade = motech_combine_is(selector, MOTECH_COMBINE_SHADE) +
                  motech_combine_is(selector, MOTECH_COMBINE_SHADE_ALPHA);
    float before = motech_combine_is(selector, MOTECH_COMBINE_LAST) +
                   motech_combine_is(selector, MOTECH_COMBINE_LAST_ALPHA);
    float even = from.primary.a * (motech_combine_is(selector, MOTECH_COMBINE_PRIMARY) +
                                   motech_combine_is(selector, MOTECH_COMBINE_PRIMARY_ALPHA)) +
                 from.environment.a * (motech_combine_is(selector, MOTECH_COMBINE_ENVIRONMENT) +
                                       motech_combine_is(selector, MOTECH_COMBINE_ENVIRONMENT_ALPHA)) +
                 motech_combine_is(selector, MOTECH_COMBINE_ONE);
    return from.texel.a * texel + from.shade.a * shade + last.a * before + even;
}

/* One cycle. color and alpha hold the selectors of a, b, c and d. */
vec4 motech_combine_cycle(vec4 color, vec4 alpha, MoTechCombine from, vec4 last) {
    vec3 rgb = (motech_combine_color(color.x, from, last) - motech_combine_color(color.y, from, last)) *
                   motech_combine_color(color.z, from, last) +
               motech_combine_color(color.w, from, last);
    float a = (motech_combine_alpha(alpha.x, from, last) - motech_combine_alpha(alpha.y, from, last)) *
                  motech_combine_alpha(alpha.z, from, last) +
              motech_combine_alpha(alpha.w, from, last);
    return clamp(vec4(rgb, a), 0.0, 1.0);
}
