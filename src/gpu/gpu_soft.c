#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "motech/profiler.h"

/**
 * @module The software backend of the GPU device. One machine MUST give the same pixels every run.
 */

/* The software device. Its core holds the surfaces, so the device adds only the output size. */

constexpr uint32_t BLACK = 0xff000000u;
constexpr size_t ALPHA = 3; /* the last channel of a color */
constexpr size_t MAX_BYTES = (size_t)PTRDIFF_MAX;

/** The software device. */
struct MoTechGpuSoft {
    MoTechGpuCore core;
    int32_t output_width, output_height;
};

/** Accepts every list, since the rasterizer reads the vertices in place. */
static int soft_begin([[maybe_unused]] void *device, [[maybe_unused]] const MoTechGpuList *list) {
    return MOTECH_OK;
}

/** Counts the pixels of every level of a surface. */
static uint64_t pixel_count(const MoTechGpuSurface *s) {
    uint64_t count = 0;
    for (uint32_t level = 0; level < s->levels; level++) {
        count += (uint64_t)motech_gpu_level_side(s->width, level) *
                 (uint64_t)motech_gpu_level_side(s->height, level);
    }
    return count;
}

/** Frees the pixels of a surface. */
static void soft_drop([[maybe_unused]] void *device, MoTechGpuSurface *surface) {
    free(surface->color);
    free(surface->depth);
    surface->color = nullptr;
    surface->depth = nullptr;
}

/** Allocates zeroed pixels and, for a target with depth, a zeroed depth plane. */
static int soft_make(void *device, MoTechGpuSurface *surface, [[maybe_unused]] bool is_target) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)device;
    uint64_t count = pixel_count(surface);
    if (count > 0 && count <= MAX_BYTES / sizeof(uint32_t)) {
        surface->color = (uint32_t *)calloc((size_t)count, sizeof(uint32_t));
        surface->depth =
            surface->with_depth ? (float *)calloc((size_t)count, sizeof(float)) : nullptr;
    }
    if (!surface->color || (surface->with_depth && !surface->depth)) {
        soft_drop(soft, surface);
        return motech_gpu_fail(&soft->core, MOTECH_ERR_NOMEM, "no memory for the pixels");
    }
    return MOTECH_OK;
}

/** Copies the rows both sizes share. */
static int soft_keep([[maybe_unused]] void *device, const MoTechGpuSurface *old,
                     const MoTechGpuSurface *fresh) {
    size_t width = (size_t)(old->width < fresh->width ? old->width : fresh->width);
    int32_t height = old->height < fresh->height ? old->height : fresh->height;
    for (int32_t y = 0; y < height; y++) {
        size_t from = (size_t)y * (size_t)old->width;
        size_t to = (size_t)y * (size_t)fresh->width;
        memcpy(fresh->color + to, old->color + from, width * sizeof(uint32_t));
        if (old->depth) {
            memcpy(fresh->depth + to, old->depth + from, width * sizeof(float));
        }
    }
    return MOTECH_OK;
}

/** Writes an upload into a level of a texture or into a target. */
static int soft_upload([[maybe_unused]] void *device, const MoTechGpuSurface *surface,
                       const MoTechGpuUploadCommand *up, [[maybe_unused]] bool is_target) {
    uint32_t *pixels = surface->color;
    for (uint32_t level = 0; level < up->level; level++) {
        pixels += (size_t)motech_gpu_level_side(surface->width, level) *
                  (size_t)motech_gpu_level_side(surface->height, level);
    }
    size_t stride = (size_t)motech_gpu_level_side(surface->width, up->level);
    motech_gpu_stretch(up, pixels + (size_t)up->rect.y * stride + (size_t)up->rect.x, stride);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BYTES,
                         (uint64_t)up->rect.width * (uint64_t)up->rect.height * sizeof(uint32_t));
    return MOTECH_OK;
}

/** Copies rows of a rectangle of a surface to rows that are `stride` pixels apart. */
static void copy_rows(const MoTechGpuSurface *from, MoTechGpuRect rect, uint32_t *to,
                      size_t stride) {
    for (int32_t y = 0; y < rect.height; y++) {
        size_t at = (size_t)(rect.y + y) * (size_t)from->width + (size_t)rect.x;
        memcpy(to + (size_t)y * stride, from->color + at, (size_t)rect.width * sizeof(uint32_t));
    }
}

/** Copies pixels of a target into level 0 of a texture. */
static int soft_copy([[maybe_unused]] void *device, const MoTechGpuSurface *target,
                     const MoTechGpuSurface *texture, MoTechGpuRect rect) {
    copy_rows(target, rect, texture->color, (size_t)texture->width);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_COPIES, 1);
    return MOTECH_OK;
}

/** Copies pixels of a target out. */
static int soft_read([[maybe_unused]] void *device, const MoTechGpuSurface *target,
                     const MoTechGpuReadback *readback) {
    copy_rows(target, readback->rect, readback->pixels, (size_t)readback->rect.width);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_READBACKS, 1);
    return MOTECH_OK;
}

/** Runs the clears of a pass and then its draws. */
static int soft_pass(void *device, const MoTechGpuPass *pass) {
    const MoTechGpuSoft *soft = (const MoTechGpuSoft *)device;
    const MoTechGpuPassCommand *c = pass->command;
    size_t count = (size_t)pass->color->width * (size_t)pass->color->height;
    for (size_t i = 0; c->clears_color && i < count; i++) {
        pass->color->color[i] = c->clear_color;
    }
    for (size_t i = 0; c->clears_depth && i < count; i++) {
        pass->depth->depth[i] = c->clear_depth;
    }
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PASSES, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_CLEARS, (c->clears_color != 0) + (c->clears_depth != 0));
    for (size_t i = 0; i < c->draw_count; i++) {
        const MoTechGpuDraw *draw = &c->draws[i];
        if (draw->vertex_count == 0) {
            continue;
        }
        const MoTechGpuPipeline *p = &draw->pipeline;
        MoTechGpuRaster job = {
            .color = pass->color,
            .depth = pass->depth,
            .texture =
                p->textured ? motech_gpu_find(&soft->core.textures, p->sampler.texture) : nullptr,
            .pipeline = p,
            .vertices = pass->list->vertices + draw->first_vertex,
            .vertex_count = draw->vertex_count};
        motech_gpu_raster(&job);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PIPELINE_CHANGES, 1);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, draw->vertex_count);
    }
    return MOTECH_OK;
}

/** Reads the output size. */
static void soft_output_size(void *device, int32_t *width, int32_t *height) {
    const MoTechGpuSoft *soft = (const MoTechGpuSoft *)device;
    *width = soft->output_width;
    *height = soft->output_height;
}

/* Show. */

/** Pixels that a show samples: one surface, or two woven by row, and the block it may read. */
typedef struct Picture {
    const MoTechGpuSurface *even; /* the rows of parity 0 */
    const MoTechGpuSurface *odd;
    MoTechGpuRect box;
    bool linear;
} Picture;

/** Limits an index to a range of `count` from `first` on. */
static int32_t limited(int32_t i, int32_t first, int32_t count) {
    int32_t last = first + count - 1;
    return i < first ? first : (i > last ? last : i);
}

/** Reads one pixel of a picture, limited to its block. */
static MoTechGpuColor picture_pixel(const Picture *p, int32_t x, int32_t y) {
    int32_t column = limited(x, p->box.x, p->box.width);
    int32_t row = limited(y, p->box.y, p->box.height);
    const MoTechGpuSurface *s = row % 2 == 0 ? p->even : p->odd;
    return motech_gpu_unpack(s->color[(size_t)row * (size_t)s->width + (size_t)column]);
}

/** Rounds a place in pixels down to an index. */
static int32_t floor_index(float at) {
    float whole = floorf(at);
    return (int32_t)whole;
}

/** Samples a picture at a place in pixels, nearest or bilinear. */
static MoTechGpuColor picture_sample(const Picture *p, float x, float y) {
    if (!p->linear) {
        return picture_pixel(p, floor_index(x + MOTECH_GPU_TIE), floor_index(y + MOTECH_GPU_TIE));
    }
    x -= 0.5f;
    y -= 0.5f;
    int32_t x0 = floor_index(x);
    int32_t y0 = floor_index(y);
    float across = x - (float)x0;
    MoTechGpuColor top =
        motech_gpu_mix(picture_pixel(p, x0, y0), picture_pixel(p, x0 + 1, y0), across);
    MoTechGpuColor low =
        motech_gpu_mix(picture_pixel(p, x0, y0 + 1), picture_pixel(p, x0 + 1, y0 + 1), across);
    return motech_gpu_mix(top, low, y - (float)y0);
}

/** The place in a source range that the center of an output pixel shows. */
static float source_at(int32_t pixel, int32_t dest, int32_t dest_size, int32_t source,
                       int32_t source_size) {
    float step = (float)((int64_t)pixel - dest) + 0.5f;
    return (float)source + step * (float)source_size / (float)dest_size;
}

/** The part of the clip that lies inside the capture. */
static MoTechGpuRect captured_part(const MoTechGpuFrame *f) {
    MoTechGpuRect a = f->clip;
    MoTechGpuRect b = f->show->capture->rect;
    int32_t x0 = a.x > b.x ? a.x : b.x;
    int32_t y0 = a.y > b.y ? a.y : b.y;
    int32_t x1 = a.x + a.width < b.x + b.width ? a.x + a.width : b.x + b.width;
    int32_t y1 = a.y + a.height < b.y + b.height ? a.y + a.height : b.y + b.height;
    bool empty = x1 <= x0 || y1 <= y0;
    return empty ? (MoTechGpuRect){0, 0, 0, 0} : (MoTechGpuRect){x0, y0, x1 - x0, y1 - y0};
}

/** The captured pixel of a place on the output. */
static uint32_t *captured(const MoTechGpuFrame *f, int32_t x, int32_t y) {
    const MoTechGpuReadback *c = f->show->capture;
    return &c->pixels[(size_t)(y - c->rect.y) * (size_t)c->rect.width + (size_t)(x - c->rect.x)];
}

/** Draws the shown target into the captured pixels. */
static void draw_shown(const MoTechGpuFrame *f, MoTechGpuRect part) {
    const MoTechGpuShow *show = f->show;
    bool swapped = show->parity != 0;
    Picture picture = {.even = swapped ? f->other : f->shown,
                       .odd = swapped ? f->shown : f->other,
                       .box = show->source,
                       .linear = show->linear != 0};
    for (int32_t y = part.y; y < part.y + part.height; y++) {
        float v =
            source_at(y, show->dest.y, show->dest.height, show->source.y, show->source.height);
        for (int32_t x = part.x; x < part.x + part.width; x++) {
            float u =
                source_at(x, show->dest.x, show->dest.width, show->source.x, show->source.width);
            MoTechGpuColor c = picture_sample(&picture, u, v);
            *captured(f, x, y) = motech_gpu_pack((MoTechGpuColor){
                c.r * show->brightness, c.g * show->brightness, c.b * show->brightness, 1.0f});
        }
    }
}

/** Rounds a place on the output up to the first pixel whose center lies at or past it. */
static int32_t first_center(double at, int32_t low, int32_t high) {
    double pixel = ceil(at - 0.5);
    return pixel > low ? (pixel < high ? (int32_t)pixel : high) : low;
}

/** An overlay quad placed on the output in pixels. Doubles hold every int32_t pixel and every
 *  finite float quad, which floats do not. */
typedef struct PlacedQuad {
    const MoTechGpuOverlayQuad *quad;
    const Picture *texture; /* nullptr for none */
    float range;            /* of a distance field, or 0 */
    double left, top, width, height;
} PlacedQuad;

/** Limits a value to 0 to 1. */
static float unit(float v) {
    return fminf(fmaxf(v, 0.0f), 1.0f);
}

/** The texel or the cover of a quad at the center of an output pixel times its color. */
static MoTechGpuColor quad_color(const PlacedQuad *p, int32_t x, int32_t y) {
    const MoTechGpuOverlayQuad *q = p->quad;
    MoTechGpuColor c = {1.0f, 1.0f, 1.0f, 1.0f};
    if (p->texture) {
        float u = q->u0 + (float)((x + 0.5 - p->left) / p->width) * (q->u1 - q->u0);
        float v = q->v0 + (float)((y + 0.5 - p->top) / p->height) * (q->v1 - q->v0);
        c = picture_sample(p->texture, unit(u) * (float)p->texture->box.width,
                           unit(v) * (float)p->texture->box.height);
    }
    if (p->range > 0.0f) {
        float cover = unit((c.a - MOTECH_GPU_FIELD_EDGE) * p->range + 0.5f);
        c = (MoTechGpuColor){1.0f, 1.0f, 1.0f, cover};
    }
    return (MoTechGpuColor){unit(c.r * q->color[0]), unit(c.g * q->color[1]),
                            unit(c.b * q->color[2]), unit(c.a * q->color[ALPHA])};
}

/** Draws one overlay quad into the captured pixels. */
static void draw_quad(const MoTechGpuFrame *f, MoTechGpuRect part, const MoTechGpuOverlayQuad *q,
                      const Picture *texture, float range) {
    const MoTechGpuShow *show = f->show;
    double scale_x = (double)show->dest.width / show->design_width;
    double scale_y = (double)show->dest.height / show->design_height;
    PlacedQuad placed = {.quad = q,
                         .texture = texture,
                         .range = range,
                         .left = show->dest.x + (double)q->x * scale_x,
                         .top = show->dest.y + (double)q->y * scale_y,
                         .width = (double)q->width * scale_x,
                         .height = (double)q->height * scale_y};
    int32_t x0 = first_center(placed.left, part.x, part.x + part.width);
    int32_t y0 = first_center(placed.top, part.y, part.y + part.height);
    int32_t x1 = first_center(placed.left + placed.width, part.x, part.x + part.width);
    int32_t y1 = first_center(placed.top + placed.height, part.y, part.y + part.height);
    for (int32_t y = y0; y < y1; y++) {
        for (int32_t x = x0; x < x1; x++) {
            uint32_t *pixel = captured(f, x, y);
            MoTechGpuColor c = quad_color(&placed, x, y);
            MoTechGpuColor mixed = motech_gpu_mix(motech_gpu_unpack(*pixel), c, c.a);
            mixed.a = 1.0f;
            *pixel = motech_gpu_pack(mixed);
        }
    }
}

/** Draws every overlay run into the captured pixels. */
static void draw_overlay(const MoTechGpuSoft *soft, const MoTechGpuFrame *f, MoTechGpuRect part) {
    for (size_t i = 0; i < f->show->overlay_count; i++) {
        const MoTechGpuOverlayRun *run = &f->show->overlay[i];
        const MoTechGpuSurface *s =
            run->key != 0 ? motech_gpu_find(&soft->core.overlays, run->key) : nullptr;
        Picture texture = {
            .even = s, .odd = s, .linear = run->linear != 0 || run->field_spread > 0.0f};
        if (s) {
            texture.box = (MoTechGpuRect){0, 0, s->width, s->height};
        }
        for (size_t k = 0; k < run->quad_count; k++) {
            draw_quad(f, part, &run->quads[k], s ? &texture : nullptr,
                      motech_gpu_field_range(f->show, run, s, &run->quads[k]));
        }
    }
}

/** Computes the pixels of the capture. A show without one has nothing to compute. */
static int soft_show(void *device, const MoTechGpuFrame *f) {
    const MoTechGpuReadback *capture = f->show->capture;
    if (!capture) {
        return MOTECH_OK;
    }
    for (size_t i = 0; i < capture->pixel_count; i++) {
        capture->pixels[i] = BLACK;
    }
    MoTechGpuRect part = captured_part(f);
    if (f->shown) {
        draw_shown(f, part);
    }
    draw_overlay((const MoTechGpuSoft *)device, f, part);
    return MOTECH_OK;
}

/** The CPU has no GPU timer. */
static int soft_gpu_time([[maybe_unused]] void *device, [[maybe_unused]] uint64_t *ns) {
    return MOTECH_ERR_UNSUPPORTED;
}

/** Nothing outside the surfaces is lost with a context. */
static void soft_forget([[maybe_unused]] void *device) {
}

/** The software backend of the core. */
static const MoTechGpuBackend SOFT_BACKEND = {.begin = soft_begin,
                                              .make = soft_make,
                                              .drop = soft_drop,
                                              .keep = soft_keep,
                                              .upload = soft_upload,
                                              .copy = soft_copy,
                                              .pass = soft_pass,
                                              .read = soft_read,
                                              .output_size = soft_output_size,
                                              .show = soft_show,
                                              .gpu_time = soft_gpu_time,
                                              .forget = soft_forget};

MoTechGpuSoft *motech_gpu_soft_create(void) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)calloc(1, sizeof(MoTechGpuSoft));
    if (soft) {
        motech_gpu_core_init(&soft->core, &SOFT_BACKEND, soft);
        soft->core.surface_side = INT32_MAX;
        soft->core.output_side = INT32_MAX;
    }
    return soft;
}

void motech_gpu_soft_destroy(MoTechGpuSoft *soft) {
    if (soft) {
        motech_gpu_core_clear(&soft->core);
        free(soft);
    }
}

const MoTechGpuApi *motech_gpu_soft_api(const MoTechGpuSoft *soft) {
    return soft ? &soft->core.api : nullptr;
}

int motech_gpu_soft_set_output(MoTechGpuSoft *soft, int32_t width, int32_t height) {
    if (!soft || width < 1 || height < 1) {
        return MOTECH_ERR_INVALID;
    }
    soft->output_width = width;
    soft->output_height = height;
    return MOTECH_OK;
}
