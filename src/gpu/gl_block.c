#include "gl_block.h"

#include <string.h>

/**
 * @module The values that one draw of the GL device hands to its shaders. Equal draws MUST give
 * equal bytes, so the device uploads a block only when it changes.
 */

/** The last level that a sampler may pick. */
static int32_t last_level(const MoTechGpuSampler *s, const MoTechGpuSurface *texture) {
    return texture && s->mip_linear ? (int32_t)texture->levels - 1 : 0;
}

/** Writes what the lightmap reads into a block, which stays 0 there without one. */
static void light_block(MoTechGlDrawBlock *block, const MoTechGpuSampler *s,
                        const MoTechGpuSurface *lightmap) {
    if (!lightmap) {
        return;
    }
    const float numbers[MOTECH_GL_VECTOR] = {s->lod_bias, s->uv_scale};
    const int32_t modes[MOTECH_GL_VECTOR] = {1, 0, s->linear != 0, last_level(s, lightmap)};
    const int32_t wraps[MOTECH_GL_VECTOR] = {(int32_t)s->wrap_u, (int32_t)s->wrap_v};
    const int32_t region[MOTECH_GL_VECTOR] = {s->min_u, s->max_u, s->min_v, s->max_v};
    memcpy(block->lit, numbers, sizeof numbers);
    memcpy(block->lit_mode, modes, sizeof modes);
    memcpy(block->lit_wrap, wraps, sizeof wraps);
    memcpy(block->lit_region, region, sizeof region);
}

/** Writes the matrix and the color of a placement into a block, or what changes nothing. */
static void place_block(MoTechGlDrawBlock *block, const MoTechGpuPlacement *placement) {
    static const MoTechGpuPlacement none = {.to_clip = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                                                        0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
                                                        0.0f, 1.0f},
                                            .color = {1.0f, 1.0f, 1.0f, 1.0f}};
    const MoTechGpuPlacement *at = placement ? placement : &none;
    memcpy(block->to_clip, at->to_clip, sizeof block->to_clip);
    memcpy(block->tint, at->color, sizeof block->tint);
}

MoTechGlDrawBlock motech_gl_draw_block(const MoTechGpuSurface *target, const MoTechGpuPipeline *p,
                                       const MoTechGpuSurface *texture,
                                       const MoTechGpuSurface *lightmap,
                                       const MoTechGpuPlacement *placement) {
    const MoTechGpuSampler *s = &p->sampler;
    MoTechGlDrawBlock block = {
        .frame = {(float)target->width, (float)target->height,
                  (float)(p->space == MOTECH_GPU_SPACE_CLIP),
                  p->blend.enabled ? p->blend.source_scale : 1.0f},
        .scale = {p->one, p->alpha_reference, s->lod_bias, s->uv_scale},
        .fog = {p->fog_color[0], p->fog_color[1], p->fog_color[2], (float)(p->fog != 0)},
        .tests = {p->alpha_test != 0, (int32_t)p->alpha_compare, p->force_alpha != 0,
                  texture != nullptr},
        .mode = {(int32_t)s->function, s->alpha_from_texture != 0, s->linear != 0,
                 last_level(s, texture)},
        .wrap = {(int32_t)s->wrap_u, (int32_t)s->wrap_v, p->depth_color != 0, 0},
        .region = {s->min_u, s->max_u, s->min_v, s->max_v}};
    light_block(&block, &p->lightmap, lightmap);
    place_block(&block, placement);
    return block;
}

bool motech_gl_keeps_pixels(const MoTechGpuFrame *f) {
    const MoTechGpuRect *source = &f->show->source;
    const MoTechGpuRect *dest = &f->show->dest;
    bool same_size = source->width == dest->width && source->height == dest->height;
    return same_size && f->other == f->shown;
}

MoTechGlCopyStart motech_gl_copy_start(const MoTechGpuFrame *f) {
    const MoTechGpuShow *show = f->show;
    int32_t column = show->source.x - show->dest.x;
    int32_t row = f->height - 1 - show->dest.y + show->source.y; /* counted from the top */
    if (f->shown->bottom_up) {
        return (MoTechGlCopyStart){.column = column, .row = f->shown->height - 1 - row, .step = 1};
    }
    return (MoTechGlCopyStart){.column = column, .row = row, .step = -1};
}
