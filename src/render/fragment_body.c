#include "motech/fragment_body.h"

/* The choice of a fragment body, from what a draw needs. */

/** The texels of the two wider shadow edges. */
enum : uint32_t { SQUARE_OF_TWO = 4, SQUARE_OF_THREE = 9 };

/** The body of a lit draw without a combiner. */
static MoTechFragmentBody lit_body(uint32_t texels) {
    if (texels >= SQUARE_OF_THREE) {
        return MOTECH_FRAGMENT_LIT_9;
    }
    return texels >= SQUARE_OF_TWO ? MOTECH_FRAGMENT_LIT_4 : MOTECH_FRAGMENT_LIT_1;
}

/** True when a draw only multiplies one filtered texel with its shade. */
static bool is_flat(const MoTechFragmentNeeds *needs) {
    const bool whole = !needs->drops_pixels && !needs->soft;
    const bool one_texel = !needs->filters && !needs->fades;
    return needs->color == MOTECH_FRAGMENT_MODULATES && whole && one_texel;
}

MoTechFragmentBody motech_fragment_body(const MoTechFragmentNeeds *needs) {
    switch (needs->color) {
    case MOTECH_FRAGMENT_WRITES:
        return MOTECH_FRAGMENT_GLYPH;
    case MOTECH_FRAGMENT_SMOOTHS:
        return MOTECH_FRAGMENT_SMOOTHING;
    case MOTECH_FRAGMENT_COMBINES:
        return needs->lit ? MOTECH_FRAGMENT_LIT_COMBINER : MOTECH_FRAGMENT_COMBINER;
    case MOTECH_FRAGMENT_MODULATES:
    case MOTECH_FRAGMENT_BLENDS:
        break;
    }
    if (needs->lit) {
        return lit_body(needs->shadow_texels);
    }
    return is_flat(needs) ? MOTECH_FRAGMENT_FLAT : MOTECH_FRAGMENT_PLAIN;
}
