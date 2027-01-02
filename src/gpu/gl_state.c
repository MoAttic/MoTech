#include "gl_state.h"

#include <string.h>

/**
 * @module The tests, the blend and the written pixels of a draw on the GL device. A setter MUST
 * call the driver only for state that differs from what the driver holds.
 */

constexpr uint8_t ON = 1;
constexpr uint32_t CHANNELS = 4;
constexpr uint32_t ALPHA_CHANNEL = 3;

/** True when two blends combine alike. */
static bool same_blend(const MoTechGpuBlend *a, const MoTechGpuBlend *b) {
    bool inputs = a->enabled == b->enabled && a->equation == b->equation && a->source == b->source;
    bool outputs = a->destination == b->destination && a->constant == b->constant &&
                   a->source_scale == b->source_scale;
    return inputs && outputs;
}

/** True when two samplers read the same part of their texture. */
static bool same_part(const MoTechGpuSampler *a, const MoTechGpuSampler *b) {
    bool across = a->min_u == b->min_u && a->max_u == b->max_u;
    return across && a->min_v == b->min_v && a->max_v == b->max_v;
}

/** True when two samplers read one texture alike. */
static bool same_sampler(const MoTechGpuSampler *a, const MoTechGpuSampler *b) {
    bool filtered =
        a->texture == b->texture && a->linear == b->linear && a->mip_linear == b->mip_linear;
    bool wrapped = a->wrap_u == b->wrap_u && a->wrap_v == b->wrap_v;
    bool sampled = a->function == b->function && a->alpha_from_texture == b->alpha_from_texture;
    bool scaled = a->lod_bias == b->lod_bias && a->uv_scale == b->uv_scale;
    bool modes = filtered && wrapped && sampled;
    return modes && scaled && same_part(a, b);
}

/** True when two pipelines test and write depth alike. */
static bool same_depth(const MoTechGpuPipeline *a, const MoTechGpuPipeline *b) {
    return a->depth_test == b->depth_test && a->depth_compare == b->depth_compare &&
           a->depth_write == b->depth_write;
}

/** True when two rectangles cover the same pixels. */
static bool same_rect(const MoTechGpuRect *a, const MoTechGpuRect *b) {
    bool placed = a->x == b->x && a->y == b->y;
    return placed && a->width == b->width && a->height == b->height;
}

/** True when two pipelines run the same tests and write the same channels and pixels. */
static bool same_tests(const MoTechGpuPipeline *a, const MoTechGpuPipeline *b) {
    bool tested = a->alpha_test == b->alpha_test && a->alpha_compare == b->alpha_compare;
    bool forced = a->alpha_reference == b->alpha_reference && a->force_alpha == b->force_alpha;
    bool shown = forced && a->depth_color == b->depth_color;
    bool alike = tested && shown && same_depth(a, b);
    return alike && same_rect(&a->scissor, &b->scissor) && a->color_mask == b->color_mask;
}

/** True when two pipelines fade into the same fog. */
static bool same_fog(const MoTechGpuPipeline *a, const MoTechGpuPipeline *b) {
    bool fog = a->fog == b->fog && a->fog_color[0] == b->fog_color[0];
    return fog && a->fog_color[1] == b->fog_color[1] && a->fog_color[2] == b->fog_color[2];
}

bool motech_gl_same_pipeline(const MoTechGpuPipeline *a, const MoTechGpuPipeline *b) {
    bool sampled = !a->textured || same_sampler(&a->sampler, &b->sampler);
    bool lit = !a->lightmapped || same_sampler(&a->lightmap, &b->lightmap);
    bool albedo = a->textured == b->textured && sampled;
    bool texture = albedo && a->lightmapped == b->lightmapped && lit;
    bool shaped = a->space == b->space && a->one == b->one && same_fog(a, b);
    bool drawn = shaped && texture && same_tests(a, b);
    return drawn && same_blend(&a->blend, &b->blend);
}

bool motech_gl_same_look(const MoTechGlHeld *held, const MoTechGpuPipeline *next) {
    /* the scissor and the placement are the last members */
    return held->pipeline && !held->writes_opened &&
           memcmp((const unsigned char *)held->pipeline, (const unsigned char *)next,
                  offsetof(MoTechGpuPipeline, scissor)) == 0;
}

/*
 * Each setter takes the pipeline whose state the driver holds, or nullptr, and calls the driver
 * only when its state differs.
 */

/** Sets the depth test. A write needs the test on, so it runs with a compare that always passes. */
static void set_depth(const MoTechGlFns *fn, const MoTechGpuPipeline *last,
                      const MoTechGpuPipeline *p) {
    static const uint32_t compares[] = {GLV_NEVER, GLV_ALWAYS, GLV_LESS,    GLV_LEQUAL,
                                        GLV_EQUAL, GLV_GEQUAL, GLV_GREATER, GLV_NOTEQUAL};
    if (last && same_depth(last, p)) {
        return;
    }
    if (!p->depth_test && !p->depth_write) {
        fn->disable(GLV_DEPTH_TEST);
        return;
    }
    fn->enable(GLV_DEPTH_TEST);
    fn->depth_func(p->depth_test ? compares[p->depth_compare] : GLV_ALWAYS);
    fn->depth_mask(p->depth_write ? ON : 0);
}

/** True when the driver state of one blend already serves the next. */
static bool blend_is_set(const MoTechGpuBlend *a, const MoTechGpuBlend *b) {
    if (!b->enabled) {
        return !a->enabled;
    }
    bool inputs = a->enabled && a->equation == b->equation && a->source == b->source;
    return inputs && a->destination == b->destination && a->constant == b->constant;
}

/** Sets the blend. The alpha of the fragment replaces the stored one. */
static void set_blend(const MoTechGlFns *fn, const MoTechGpuPipeline *last,
                      const MoTechGpuPipeline *p) {
    static const uint32_t equations[] = {GLV_FUNC_ADD, GLV_FUNC_SUBTRACT,
                                         GLV_FUNC_REVERSE_SUBTRACT};
    static const uint32_t factors[] = {GLV_ZERO,           GLV_ONE,
                                       GLV_SRC_ALPHA,      GLV_ONE_MINUS_SRC_ALPHA,
                                       GLV_DST_ALPHA,      GLV_ONE_MINUS_DST_ALPHA,
                                       GLV_CONSTANT_COLOR, GLV_ONE_MINUS_CONSTANT_COLOR,
                                       GLV_DST_COLOR};
    const MoTechGpuBlend *b = &p->blend;
    const MoTechGpuBlend *a = last ? &last->blend : nullptr;
    /* the source scale is a uniform, and a disabled blend reads none of its terms */
    if (a && blend_is_set(a, b)) {
        return;
    }
    if (!b->enabled) {
        fn->disable(GLV_BLEND);
        return;
    }
    float k = 0.0f;
    if (b->constant > 0.0f) {
        k = b->constant < 1.0f ? b->constant : 1.0f;
    }
    fn->enable(GLV_BLEND);
    fn->blend_color(k, k, k, k);
    fn->blend_equation_separate(equations[b->equation], GLV_FUNC_ADD);
    fn->blend_func_separate(factors[b->source], factors[b->destination], GLV_ONE, GLV_ZERO);
}

/** Sets the channels a draw may write. */
static void set_color_mask(const MoTechGlFns *fn, const MoTechGpuPipeline *last,
                           const MoTechGpuPipeline *p) {
    if (last && last->color_mask == p->color_mask) {
        return;
    }
    uint8_t mask[CHANNELS];
    for (uint32_t i = 0; i < CHANNELS; i++) {
        mask[i] = (uint8_t)((p->color_mask >> i) & 1u);
    }
    fn->color_mask(mask[0], mask[1], mask[2], mask[ALPHA_CHANNEL]);
}

/** Limits an edge of a scissor to a side of its target. */
static int32_t on_side(int64_t edge, int32_t side) {
    if (edge < 0) {
        return 0;
    }
    return edge < side ? (int32_t)edge : side;
}

/** True when a pipeline writes inside a box alone. */
static bool boxed(const MoTechGpuPipeline *p) {
    return p->scissor.width != 0 && p->scissor.height != 0;
}

/** Sets the pixels a draw may write. A driver adds the sides of a scissor in 32 bits, so the box it
 * gets lies inside the target. */
static void set_scissor(const MoTechGlFns *fn, const MoTechGpuSurface *target,
                        const MoTechGpuPipeline *last, const MoTechGpuPipeline *p) {
    if (last && same_rect(&last->scissor, &p->scissor)) {
        return;
    }
    if (!boxed(p)) {
        fn->disable(GLV_SCISSOR_TEST);
        return;
    }
    int32_t x = on_side(p->scissor.x, target->width);
    int32_t y = on_side(p->scissor.y, target->height);
    int32_t right = on_side((int64_t)p->scissor.x + p->scissor.width, target->width);
    int32_t bottom = on_side((int64_t)p->scissor.y + p->scissor.height, target->height);
    if (!last || !boxed(last)) {
        fn->enable(GLV_SCISSOR_TEST); /* the next view of a split screen has it on */
    }
    fn->scissor(x, y, right - x, bottom - y);
}

void motech_gl_open_writes(const MoTechGlFns *fn) {
    fn->disable(GLV_SCISSOR_TEST);
    fn->color_mask(ON, ON, ON, ON);
    fn->depth_mask(ON);
}

void motech_gl_set_state(const MoTechGlFns *fn, const MoTechGpuSurface *target,
                         const MoTechGlHeld *held, const MoTechGpuPipeline *next) {
    const MoTechGpuPipeline *writes = held->writes_opened ? nullptr : held->pipeline;
    set_depth(fn, writes, next);
    set_blend(fn, held->pipeline, next);
    set_color_mask(fn, writes, next);
    set_scissor(fn, target, writes, next);
}
