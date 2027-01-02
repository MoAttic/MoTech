#ifndef MOTECH_FRAGMENT_BODY_H
#define MOTECH_FRAGMENT_BODY_H

#include <stdint.h>

#include "motech/safety.h"

/**
 * @module Which fragment body a draw runs, for a renderer that builds one surface shader in several
 * sizes. A body that can do all a draw might ask for steps every pixel over branches that the draw
 * never takes, and a phone runs out of registers in it. So each draw runs the smallest body that
 * holds what it needs. The choice knows no device and no shader text.
 */

/**
 * The sizes that a renderer builds its surface shader in.
 * @behavior Names what each can do beside sampling one texture. The lit ones add the lights and
 * their shadows, with the texels that a shadow edge reads (MOTECH_SHADOW_TAPS of
 * src/render/light_surface.glsl).
 * @invariant The values are consecutive from 0 and MOTECH_FRAGMENT_BODIES is their number, so a
 * renderer indexes its shaders and pipelines by them.
 */
typedef enum MoTechFragmentBody : uint32_t {
    MOTECH_FRAGMENT_LIT_COMBINER = 0, /* lights, any shadow edge and a combiner (combiner.h) */
    MOTECH_FRAGMENT_PLAIN,            /* a fixed blend of texel and shade */
    MOTECH_FRAGMENT_COMBINER,
    MOTECH_FRAGMENT_GLYPH,
    MOTECH_FRAGMENT_SMOOTHING, /* the edge smoothing of a finished picture */
    MOTECH_FRAGMENT_LIT_1,
    MOTECH_FRAGMENT_LIT_4,
    MOTECH_FRAGMENT_LIT_9,
    MOTECH_FRAGMENT_FLAT, /* texel times shade and nothing else */
    MOTECH_FRAGMENT_BODIES
} MoTechFragmentBody;

/**
 * How a draw makes its color.
 * @behavior Names the one source of the color before light and fog.
 */
typedef enum MoTechFragmentColor : uint32_t {
    MOTECH_FRAGMENT_MODULATES = 0, /* texel times shade */
    MOTECH_FRAGMENT_BLENDS,        /* another fixed blend of the two */
    MOTECH_FRAGMENT_COMBINES,      /* a combiner that the draw brings */
    MOTECH_FRAGMENT_WRITES,        /* a glyph */
    MOTECH_FRAGMENT_SMOOTHS        /* the edges of a finished picture */
} MoTechFragmentColor;

/**
 * What a draw asks of its shader.
 * @behavior Holds the color and each step that the flat body leaves out.
 * @invariant shadow_texels is read for a lit draw alone. A glyph and a smoothing draw read no other
 * member.
 */
typedef struct MoTechFragmentNeeds {
    MoTechFragmentColor color;
    uint32_t shadow_texels; /* that a shadow edge reads: 1, 4 or 9 */
    bool lit;
    bool drops_pixels; /* an alpha compare can drop a pixel */
    bool filters;      /* the shader blends the texels, not the sampler */
    bool fades;        /* into a second image */
    bool soft;         /* thins out near the scene behind it */
} MoTechFragmentNeeds;

/**
 * Picks the smallest body that holds what a draw asks for.
 * @behavior A lit draw with a combiner has one body for every shadow edge. Any other lit draw takes
 * the body of the most texels at or under those it asks for, and that of one texel for none.
 * @invariant The flat body draws a pixel as the plain one does, so it is only the faster choice.
 */
[[nodiscard]] MoTechFragmentBody motech_fragment_body(MOTECH_NONNULL(const MoTechFragmentNeeds *)
                                                          needs);

#endif
