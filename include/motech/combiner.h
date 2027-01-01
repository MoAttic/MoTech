#ifndef MOTECH_COMBINER_H
#define MOTECH_COMBINER_H

#include <stddef.h>
#include <stdint.h>

#include "motech/mat4.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module A color combiner of one or two cycles, as the consoles of the nineties had it. A cycle
 * gives (a - b) * c + d for the color and for the alpha, each from a source that the draw names.
 * The names are resolved here once for a draw, so a - b, c and d reach the shader as sums of the
 * texel, the shade and the result of the cycle before. src/render/combiner.glsl only multiplies and
 * adds.
 */

/**
 * What an input of a cycle reads.
 * @behavior Names the color or the alpha of a source. In the alpha of a cycle both stand for the
 * alpha.
 * @invariant The values are consecutive from 0 and MOTECH_COMBINE_SOURCES is their number.
 */
typedef enum MoTechCombineSource : uint32_t {
    MOTECH_COMBINE_LAST = 0, /* the result of the cycle before, 0 in the first one */
    MOTECH_COMBINE_TEXEL,
    MOTECH_COMBINE_PRIMARY,
    MOTECH_COMBINE_SHADE,
    MOTECH_COMBINE_ENVIRONMENT,
    MOTECH_COMBINE_ONE,
    MOTECH_COMBINE_ZERO,
    MOTECH_COMBINE_TEXEL_ALPHA,
    MOTECH_COMBINE_SHADE_ALPHA,
    MOTECH_COMBINE_PRIMARY_ALPHA,
    MOTECH_COMBINE_ENVIRONMENT_ALPHA,
    MOTECH_COMBINE_LAST_ALPHA,
    MOTECH_COMBINE_SOURCES
} MoTechCombineSource;

/* The inputs a, b, c and d of a cycle, and the vec4 rows that a cycle takes in the shader. */
constexpr size_t MOTECH_COMBINE_INPUTS = 4;
constexpr size_t MOTECH_COMBINE_CYCLE_ROWS = 10;

/**
 * One cycle as a draw names it.
 * @behavior Holds the sources of a, b, c and d for the color and for the alpha.
 * @invariant Every source is under MOTECH_COMBINE_SOURCES.
 */
typedef struct MoTechCombineCycle {
    MoTechCombineSource color[MOTECH_COMBINE_INPUTS];
    MoTechCombineSource alpha[MOTECH_COMBINE_INPUTS];
} MoTechCombineCycle;

/**
 * One cycle as the shader reads it, ten vec4.
 * @behavior Holds a - b, c and d in this order. Row 2i of the color weighs the color of the texel,
 * of the shade and of the last cycle and then the alpha of the texel. Row 2i + 1 is an even color
 * and then the weight of the alpha of the shade. Row 6 weighs the alpha of the last cycle for each
 * of the three. The last three rows weigh the alphas of the texel, the shade and the last cycle,
 * then add an even one.
 * @invariant The primary and the environment color are in the even parts already.
 */
typedef struct MoTechCombineForms {
    float rows[MOTECH_COMBINE_CYCLE_ROWS][MOTECH_VEC4_FLOATS];
} MoTechCombineForms;
static_assert(sizeof(MoTechCombineForms) ==
              sizeof(float[MOTECH_COMBINE_CYCLE_ROWS * MOTECH_VEC4_FLOATS]));

/**
 * Resolves the sources of a cycle.
 * @behavior Fills the forms of the cycle under the primary and the environment color of the draw.
 * Returns MOTECH_ERR_INVALID for a null argument or an unknown source.
 * @invariant A refused call writes nothing.
 */
[[nodiscard]] int motech_combine_pack(const MoTechCombineCycle *cycle,
                                      const float primary[MOTECH_VEC4_FLOATS],
                                      const float environment[MOTECH_VEC4_FLOATS],
                                      MoTechCombineForms *out);

#endif
