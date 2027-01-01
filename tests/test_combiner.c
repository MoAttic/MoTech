#include "check.h"
#include "motech/combiner.h"

/*
 * The forms of a combiner cycle against the cycle itself: the sums that combiner.glsl adds up give
 * what the sources give one by one.
 */

enum : size_t { CHANNELS = 4, ALPHA_CHANNEL = 3, FORM_COUNT = 3 };

static const float TEXEL[CHANNELS] = {0.25f, 0.5f, 0.75f, 0.375f};
static const float SHADE[CHANNELS] = {1.0f, 0.125f, 0.625f, 0.875f};
static const float LAST[CHANNELS] = {0.0625f, 0.9375f, 0.3125f, 0.6875f};
static const float PRIMARY[CHANNELS] = {0.1875f, 0.4375f, 0.8125f, 0.5625f};
static const float ENVIRONMENT[CHANNELS] = {0.6f, 0.3f, 0.9f, 0.7f};

/* One channel of a source, as its name says. The alpha of a cycle reads the alpha of every source.
 */
static float source_at(MoTechCombineSource source, size_t channel) {
    switch (source) {
    case MOTECH_COMBINE_LAST:
        return LAST[channel];
    case MOTECH_COMBINE_TEXEL:
        return TEXEL[channel];
    case MOTECH_COMBINE_PRIMARY:
        return PRIMARY[channel];
    case MOTECH_COMBINE_SHADE:
        return SHADE[channel];
    case MOTECH_COMBINE_ENVIRONMENT:
        return ENVIRONMENT[channel];
    case MOTECH_COMBINE_ONE:
        return 1.0f;
    case MOTECH_COMBINE_TEXEL_ALPHA:
        return TEXEL[ALPHA_CHANNEL];
    case MOTECH_COMBINE_SHADE_ALPHA:
        return SHADE[ALPHA_CHANNEL];
    case MOTECH_COMBINE_PRIMARY_ALPHA:
        return PRIMARY[ALPHA_CHANNEL];
    case MOTECH_COMBINE_ENVIRONMENT_ALPHA:
        return ENVIRONMENT[ALPHA_CHANNEL];
    case MOTECH_COMBINE_LAST_ALPHA:
        return LAST[ALPHA_CHANNEL];
    case MOTECH_COMBINE_ZERO:
    case MOTECH_COMBINE_SOURCES:
        break;
    }
    return 0.0f;
}

/* One form of one channel, as combiner.glsl adds it up. */
static float form_at(const MoTechCombineForms *forms, size_t form, size_t channel) {
    if (channel == ALPHA_CHANNEL) {
        const float *by = forms->rows[7 + form];
        return TEXEL[3] * by[0] + SHADE[3] * by[1] + LAST[3] * by[2] + by[3];
    }
    const float *by = forms->rows[form * 2];
    const float *even = forms->rows[form * 2 + 1];
    const float grey = TEXEL[3] * by[3] + SHADE[3] * even[3] + LAST[3] * forms->rows[6][form];
    return TEXEL[channel] * by[0] + SHADE[channel] * by[1] + LAST[channel] * by[2] + grey +
           even[channel];
}

static void check_cycle(const MoTechCombineCycle *cycle) {
    MoTechCombineForms forms = {0};
    CHECK_EQ(motech_combine_pack(cycle, PRIMARY, ENVIRONMENT, &forms), MOTECH_OK);
    for (size_t channel = 0; channel < CHANNELS; channel++) {
        const MoTechCombineSource *in = channel == ALPHA_CHANNEL ? cycle->alpha : cycle->color;
        const float expected[FORM_COUNT] = {source_at(in[0], channel) - source_at(in[1], channel),
                                            source_at(in[2], channel), source_at(in[3], channel)};
        for (size_t form = 0; form < FORM_COUNT; form++) {
            CHECK_NEAR(form_at(&forms, form, channel), expected[form], 1e-6);
        }
    }
}

/* Every source in every place, beside every other source in the place that it is taken from. */
static void test_sources(void) {
    for (uint32_t i = 0; i < MOTECH_COMBINE_SOURCES * MOTECH_COMBINE_SOURCES; i++) {
        const MoTechCombineSource a = (MoTechCombineSource)(i % MOTECH_COMBINE_SOURCES);
        const MoTechCombineSource b = (MoTechCombineSource)(i / MOTECH_COMBINE_SOURCES);
        check_cycle(&(MoTechCombineCycle){.color = {a, b, b, a}, .alpha = {b, a, a, b}});
    }
}

static void test_refused(void) {
    const MoTechCombineCycle good = {0};
    MoTechCombineCycle bad[2] = {0};
    bad[0].color[3] = MOTECH_COMBINE_SOURCES;
    bad[1].alpha[0] = MOTECH_COMBINE_SOURCES;
    MoTechCombineForms kept = {.rows = {{5.0f}}};
    CHECK_EQ(motech_combine_pack(nullptr, PRIMARY, ENVIRONMENT, &kept), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_combine_pack(&good, nullptr, ENVIRONMENT, &kept), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_combine_pack(&good, PRIMARY, nullptr, &kept), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_combine_pack(&good, PRIMARY, ENVIRONMENT, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_combine_pack(&bad[0], PRIMARY, ENVIRONMENT, &kept), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_combine_pack(&bad[1], PRIMARY, ENVIRONMENT, &kept), MOTECH_ERR_INVALID);
    CHECK_NEAR(kept.rows[0][0], 5.0, 0.0);
}

int main(void) {
    test_begin();
    test_sources();
    test_refused();
    return test_finish();
}
