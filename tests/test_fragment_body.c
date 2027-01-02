#include "check.h"
#include "motech/fragment_body.h"

/* Every draw gets the smallest body that holds it, over all that a draw can ask for. */

enum : uint32_t { LIT = 1, DROPS = 2, FILTERS = 4, FADES = 8, SOFT = 16, ALL = 32 };

static MoTechFragmentBody body_of(MoTechFragmentColor color, uint32_t asks, uint32_t texels) {
    const MoTechFragmentNeeds needs = {.color = color,
                                       .shadow_texels = texels,
                                       .lit = (asks & LIT) != 0,
                                       .drops_pixels = (asks & DROPS) != 0,
                                       .filters = (asks & FILTERS) != 0,
                                       .fades = (asks & FADES) != 0,
                                       .soft = (asks & SOFT) != 0};
    return motech_fragment_body(&needs);
}

static void test_every_draw(void) {
    for (uint32_t asks = 0; asks < ALL; asks++) {
        const bool lit = (asks & LIT) != 0;
        CHECK_EQ(body_of(MOTECH_FRAGMENT_WRITES, asks, 4), MOTECH_FRAGMENT_GLYPH);
        CHECK_EQ(body_of(MOTECH_FRAGMENT_SMOOTHS, asks, 4), MOTECH_FRAGMENT_SMOOTHING);
        CHECK_EQ(body_of(MOTECH_FRAGMENT_COMBINES, asks, 4),
                 lit ? MOTECH_FRAGMENT_LIT_COMBINER : MOTECH_FRAGMENT_COMBINER);
        CHECK_EQ(body_of(MOTECH_FRAGMENT_BLENDS, asks, 4),
                 lit ? MOTECH_FRAGMENT_LIT_4 : MOTECH_FRAGMENT_PLAIN);
        const MoTechFragmentBody unlit = asks == 0 ? MOTECH_FRAGMENT_FLAT : MOTECH_FRAGMENT_PLAIN;
        CHECK_EQ(body_of(MOTECH_FRAGMENT_MODULATES, asks, 4), lit ? MOTECH_FRAGMENT_LIT_4 : unlit);
    }
}

static void test_shadow_edges(void) {
    static const struct {
        uint32_t texels;
        MoTechFragmentBody body;
    } ROWS[] = {{0, MOTECH_FRAGMENT_LIT_1},         {1, MOTECH_FRAGMENT_LIT_1},
                {3, MOTECH_FRAGMENT_LIT_1},         {4, MOTECH_FRAGMENT_LIT_4},
                {8, MOTECH_FRAGMENT_LIT_4},         {9, MOTECH_FRAGMENT_LIT_9},
                {UINT32_MAX, MOTECH_FRAGMENT_LIT_9}};
    for (size_t i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++) {
        CHECK_EQ(body_of(MOTECH_FRAGMENT_MODULATES, LIT, ROWS[i].texels), ROWS[i].body);
        CHECK_EQ(body_of(MOTECH_FRAGMENT_COMBINES, LIT, ROWS[i].texels),
                 MOTECH_FRAGMENT_LIT_COMBINER);
        CHECK_EQ(body_of(MOTECH_FRAGMENT_MODULATES, 0, ROWS[i].texels), MOTECH_FRAGMENT_FLAT);
    }
}

int main(void) {
    test_begin();
    test_every_draw();
    test_shadow_edges();
    return test_finish();
}
