#include "motech/render.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

constexpr uint32_t MAX_DIMENSION = MOTECH_RENDER_MAX_DIMENSION;
constexpr size_t BYTES_PER_PIXEL = 4;
constexpr size_t ALPHA_OFFSET_BYTES = 3; /* red, green and blue come first */
constexpr uint32_t CHANNEL_MAX_LEVEL = 255;
constexpr uint32_t CHANNEL_HALF_LEVEL = CHANNEL_MAX_LEVEL / 2; /* rounds a division */
constexpr int NINE_SLICE_PARTS = 9;
constexpr uint32_t INDICES_PER_TRIANGLE = 3;
constexpr uint64_t FNV1A64_OFFSET_BASIS_HASH = 0xcbf29ce484222325ull;
constexpr uint64_t FNV1A64_PRIME_HASH = 0x100000001b3ull;
/*
 * A mesh vertex must land within this many pixels (2^21) of the origin. With 8 fractional bits
 * the span of two vertices is then at most 2^30, each product in the edge function at most 2^60
 * and the difference of two products at most 2^61, so 64 bit math cannot overflow whatever the
 * camera zoom is.
 */
constexpr float SCREEN_LIMIT = 2097152.0f;
constexpr unsigned FIX_SHIFT = 8;
constexpr int64_t FIX_ONE = (int64_t)(1u << FIX_SHIFT);

struct MoTechSoftRenderer {
    MoTechRendererApi api;
    uint8_t *pixels;
    uint32_t width;
    uint32_t height;
    size_t capacity;
    bool in_frame;
    bool have_frame;
    MoTechViewport viewport; /* resolved against the target */
    MoTechCamera camera;
};

bool motech_renderer_api_complete(const MoTechRendererApi *a) {
    return a && a->begin_frame && a->clear && a->set_viewport && a->set_camera && a->draw_quad &&
           a->draw_9slice && a->draw_mesh && a->end_frame && a->readback_rgba;
}

int motech_renderer_reload(const MoTechRendererApi *a) {
    if (!motech_renderer_api_complete(a)) {
        return MOTECH_ERR_CONTRACT;
    }
    return a->reload ? a->reload(a->self) : MOTECH_ERR_UNSUPPORTED;
}

uint64_t motech_render_hash(const uint8_t *rgba, size_t size) {
    uint64_t h = FNV1A64_OFFSET_BASIS_HASH;
    for (size_t i = 0; rgba && i < size; i++) {
        h ^= rgba[i];
        h *= FNV1A64_PRIME_HASH;
    }
    return h;
}

static uint32_t mul255(uint32_t a, uint32_t b) {
    return (a * b + CHANNEL_HALF_LEVEL) / CHANNEL_MAX_LEVEL;
}

/* Source over blend of one pixel. */
static void blend(uint8_t *dst, uint8_t r, uint8_t g, uint8_t b, uint32_t a) {
    if (a == 0) {
        return;
    }
    if (a == CHANNEL_MAX_LEVEL) {
        dst[0] = r;
        dst[1] = g;
        dst[2] = b;
        dst[ALPHA_OFFSET_BYTES] = CHANNEL_MAX_LEVEL;
        return;
    }
    uint32_t ia = CHANNEL_MAX_LEVEL - a;
    dst[0] = (uint8_t)((r * a + dst[0] * ia + CHANNEL_HALF_LEVEL) / CHANNEL_MAX_LEVEL);
    dst[1] = (uint8_t)((g * a + dst[1] * ia + CHANNEL_HALF_LEVEL) / CHANNEL_MAX_LEVEL);
    dst[2] = (uint8_t)((b * a + dst[2] * ia + CHANNEL_HALF_LEVEL) / CHANNEL_MAX_LEVEL);
    dst[ALPHA_OFFSET_BYTES] = (uint8_t)(a + mul255(dst[ALPHA_OFFSET_BYTES], ia));
}

typedef struct Clip {
    int32_t x0, y0, x1, y1; /* half open, inside the target */
} Clip;

static Clip clip_of(const MoTechSoftRenderer *r) {
    Clip c;
    int64_t x0 = r->viewport.x;
    int64_t y0 = r->viewport.y;
    int64_t x1 = x0 + r->viewport.width;
    int64_t y1 = y0 + r->viewport.height;
    c.x0 = (int32_t)(x0 < 0 ? 0 : x0);
    c.y0 = (int32_t)(y0 < 0 ? 0 : y0);
    c.x1 = (int32_t)(x1 > (int64_t)r->width ? (int64_t)r->width : x1);
    c.y1 = (int32_t)(y1 > (int64_t)r->height ? (int64_t)r->height : y1);
    return c;
}

/* World coordinates are not clamped, or a shape far off the target would move onto it. A result
 * beyond the float range is infinite and the callers refuse it. */
static float to_screen_x(const MoTechSoftRenderer *r, float wx) {
    return (float)r->viewport.x + (wx - r->camera.x) * r->camera.zoom;
}

static float to_screen_y(const MoTechSoftRenderer *r, float wy) {
    return (float)r->viewport.y + (wy - r->camera.y) * r->camera.zoom;
}

static bool image_valid(const MoTechImage *img) {
    return img && img->rgba && img->width > 0 && img->height > 0 && img->width <= MAX_DIMENSION &&
           img->height <= MAX_DIMENSION;
}

/** Tells whether every member of a rectangle is finite. */
static bool rect_finite(const MoTechRect *a) {
    return isfinite(a->x) && isfinite(a->y) && isfinite(a->w) && isfinite(a->h);
}

/** Picks the texel under an image coordinate, held to the image. A lost coordinate gives 0. */
static size_t texel_at(float at, uint32_t size) {
    float held = at > 0.0f ? fminf(at, (float)size - 1.0f) : 0.0f;
    return (size_t)held;
}

static int need_frame(const MoTechSoftRenderer *r) {
    return r && r->in_frame ? MOTECH_OK : MOTECH_ERR_INVALID;
}

static int sr_begin_frame(void *self, uint32_t width, uint32_t height) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    if (!r || r->in_frame || width == 0 || height == 0 || width > MAX_DIMENSION ||
        height > MAX_DIMENSION) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t pixels = (uint64_t)width * height;
    if (pixels > SIZE_MAX / BYTES_PER_PIXEL) {
        return MOTECH_ERR_INVALID;
    }
    size_t need = (size_t)pixels * BYTES_PER_PIXEL;
    if (need > r->capacity) {
        uint8_t *p = (uint8_t *)realloc(r->pixels, need);
        if (!p) {
            return MOTECH_ERR_NOMEM;
        }
        r->pixels = p;
        r->capacity = need;
    }
    if (width != r->width || height != r->height) {
        memset(r->pixels, 0, need);
    }
    r->width = width;
    r->height = height;
    r->viewport = (MoTechViewport){0, 0, (int32_t)width, (int32_t)height};
    r->camera = (MoTechCamera){0.0f, 0.0f, 1.0f};
    r->in_frame = true;
    return MOTECH_OK;
}

static int sr_clear(void *self, MoTechColor c) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    int rc = need_frame(r);
    if (rc != MOTECH_OK) {
        return rc;
    }
    size_t n = (size_t)r->width * r->height;
    for (size_t i = 0; i < n; i++) {
        uint8_t *p = r->pixels + i * BYTES_PER_PIXEL;
        p[0] = c.r;
        p[1] = c.g;
        p[2] = c.b;
        p[ALPHA_OFFSET_BYTES] = c.a;
    }
    return MOTECH_OK;
}

static int sr_set_viewport(void *self, MoTechViewport v) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    int rc = need_frame(r);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (v.width < 0 || v.height < 0) {
        return MOTECH_ERR_INVALID;
    }
    if (v.width == 0 || v.height == 0) {
        v = (MoTechViewport){0, 0, (int32_t)r->width, (int32_t)r->height};
    }
    r->viewport = v;
    return MOTECH_OK;
}

static int sr_set_camera(void *self, const MoTechCamera *cam) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    int rc = need_frame(r);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!cam || !(cam->zoom > 0.0f) || !isfinite(cam->x) || !isfinite(cam->y) ||
        !isfinite(cam->zoom)) {
        return MOTECH_ERR_INVALID;
    }
    r->camera = *cam;
    return MOTECH_OK;
}

static int sr_draw_quad(void *self, const MoTechQuad *q) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    int rc = need_frame(r);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!q || !rect_finite(&q->dst) ||
        (q->image && (!image_valid(q->image) || !rect_finite(&q->src)))) {
        return MOTECH_ERR_INVALID;
    }
    if (!(q->dst.w > 0.0f) || !(q->dst.h > 0.0f)) {
        return MOTECH_OK;
    }
    float sx0 = to_screen_x(r, q->dst.x);
    float sy0 = to_screen_y(r, q->dst.y);
    float sx1 = sx0 + q->dst.w * r->camera.zoom;
    float sy1 = sy0 + q->dst.h * r->camera.zoom;
    if (!isfinite(sx0) || !isfinite(sy0)) {
        return MOTECH_ERR_INVALID; /* the camera moves the quad out of the float range */
    }
    Clip c = clip_of(r);
    float fx0 = fmaxf(ceilf(sx0 - 0.5f), (float)c.x0);
    float fy0 = fmaxf(ceilf(sy0 - 0.5f), (float)c.y0);
    float fx1 = fminf(ceilf(sx1 - 0.5f), (float)c.x1);
    float fy1 = fminf(ceilf(sy1 - 0.5f), (float)c.y1);
    if (!(fx0 < fx1) || !(fy0 < fy1)) {
        return MOTECH_OK;
    }
    int32_t px0 = (int32_t)fx0, py0 = (int32_t)fy0, px1 = (int32_t)fx1, py1 = (int32_t)fy1;

    if (!q->image) {
        for (int32_t y = py0; y < py1; y++) {
            for (int32_t x = px0; x < px1; x++) {
                blend(r->pixels + ((size_t)y * r->width + (size_t)x) * BYTES_PER_PIXEL, q->color.r,
                      q->color.g, q->color.b, q->color.a);
            }
        }
        return MOTECH_OK;
    }

    const MoTechImage *img = q->image;
    float src_x = q->src.x, src_y = q->src.y, src_w = q->src.w, src_h = q->src.h;
    if (!(src_w > 0.0f) || !(src_h > 0.0f)) {
        src_x = 0.0f;
        src_y = 0.0f;
        src_w = (float)img->width;
        src_h = (float)img->height;
    }
    float inv_w = src_w / (sx1 - sx0);
    float inv_h = src_h / (sy1 - sy0);
    for (int32_t y = py0; y < py1; y++) {
        float v = src_y + ((float)y + 0.5f - sy0) * inv_h;
        size_t ty = texel_at(v, img->height);
        for (int32_t x = px0; x < px1; x++) {
            float u = src_x + ((float)x + 0.5f - sx0) * inv_w;
            const uint8_t *t =
                img->rgba + (ty * img->width + texel_at(u, img->width)) * BYTES_PER_PIXEL;
            blend(r->pixels + ((size_t)y * r->width + (size_t)x) * BYTES_PER_PIXEL,
                  (uint8_t)mul255(t[0], q->color.r), (uint8_t)mul255(t[1], q->color.g),
                  (uint8_t)mul255(t[2], q->color.b), mul255(t[ALPHA_OFFSET_BYTES], q->color.a));
        }
    }
    return MOTECH_OK;
}

static int sr_draw_9slice(void *self, const MoTech9Slice *s) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    int rc = need_frame(r);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!s || !image_valid(s->image) || !rect_finite(&s->dst)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechRect dst[NINE_SLICE_PARTS];
    MoTechRect src[NINE_SLICE_PARTS];
    motech_ui_nine_slice(s->dst, s->dst_border, dst);
    motech_ui_nine_slice((MoTechRect){0.0f, 0.0f, (float)s->image->width, (float)s->image->height},
                         s->src_border, src);
    for (int i = 0; i < NINE_SLICE_PARTS; i++) {
        if (!(src[i].w > 0.0f) || !(src[i].h > 0.0f) || !(dst[i].w > 0.0f) || !(dst[i].h > 0.0f)) {
            continue;
        }
        MoTechQuad q = {dst[i], src[i], s->image, s->color};
        rc = sr_draw_quad(self, &q);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

typedef struct FixPoint {
    int64_t x, y;
} FixPoint;

static FixPoint to_fix(const MoTechSoftRenderer *r, const MoTechVertex *v) {
    FixPoint p;
    p.x = (int64_t)lroundf(to_screen_x(r, v->x) * (float)FIX_ONE);
    p.y = (int64_t)lroundf(to_screen_y(r, v->y) * (float)FIX_ONE);
    return p;
}

/* Rounds toward negative infinity, like an arithmetic shift right by FIX_SHIFT. */
static int64_t fix_floor(int64_t v) {
    int64_t q = v / FIX_ONE;
    return v % FIX_ONE < 0 ? q - 1 : q;
}

static int64_t edge(FixPoint a, FixPoint b, int64_t px, int64_t py) {
    return (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
}

static bool top_left(FixPoint a, FixPoint b) {
    int64_t dx = b.x - a.x, dy = b.y - a.y;
    return dy < 0 || (dy == 0 && dx > 0);
}

static bool inside(int64_t e, bool tl) {
    return e > 0 || (e == 0 && tl);
}

static void fill_triangle(MoTechSoftRenderer *r, FixPoint a, FixPoint b, FixPoint c,
                          MoTechColor col) {
    int64_t area = edge(a, b, c.x, c.y);
    if (area == 0) {
        return;
    }
    if (area < 0) {
        FixPoint t = b;
        b = c;
        c = t;
    }
    Clip cl = clip_of(r);
    int64_t minx = a.x < b.x ? (a.x < c.x ? a.x : c.x) : (b.x < c.x ? b.x : c.x);
    int64_t maxx = a.x > b.x ? (a.x > c.x ? a.x : c.x) : (b.x > c.x ? b.x : c.x);
    int64_t miny = a.y < b.y ? (a.y < c.y ? a.y : c.y) : (b.y < c.y ? b.y : c.y);
    int64_t maxy = a.y > b.y ? (a.y > c.y ? a.y : c.y) : (b.y > c.y ? b.y : c.y);
    int64_t x0 = fix_floor(minx) - 1, x1 = fix_floor(maxx) + 1;
    int64_t y0 = fix_floor(miny) - 1, y1 = fix_floor(maxy) + 1;
    if (x0 < cl.x0) {
        x0 = cl.x0;
    }
    if (y0 < cl.y0) {
        y0 = cl.y0;
    }
    if (x1 > cl.x1 - 1) {
        x1 = cl.x1 - 1;
    }
    if (y1 > cl.y1 - 1) {
        y1 = cl.y1 - 1;
    }
    bool tl_ab = top_left(a, b), tl_bc = top_left(b, c), tl_ca = top_left(c, a);
    constexpr int64_t HALF = FIX_ONE / 2;
    constexpr int64_t ONE = FIX_ONE;
    for (int64_t y = y0; y <= y1; y++) {
        int64_t py = y * ONE + HALF;
        for (int64_t x = x0; x <= x1; x++) {
            int64_t px = x * ONE + HALF;
            if (inside(edge(a, b, px, py), tl_ab) && inside(edge(b, c, px, py), tl_bc) &&
                inside(edge(c, a, px, py), tl_ca)) {
                blend(r->pixels + ((size_t)y * r->width + (size_t)x) * BYTES_PER_PIXEL, col.r,
                      col.g, col.b, col.a);
            }
        }
    }
}

/**
 * Tells whether every index is in range and every vertex lands within SCREEN_LIMIT pixels.
 * @param r The renderer whose camera and viewport place the vertices.
 * @param m The mesh to check.
 * @param count The number of indices, or of vertices when the mesh has no indices.
 */
static bool mesh_drawable(const MoTechSoftRenderer *r, const MoTechMesh *m, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        if (m->indices && m->indices[i] >= m->vertex_count) {
            return false;
        }
    }
    for (uint32_t i = 0; i < count; i++) {
        const MoTechVertex *v = &m->vertices[m->indices ? m->indices[i] : i];
        if (!(fabsf(to_screen_x(r, v->x)) <= SCREEN_LIMIT) ||
            !(fabsf(to_screen_y(r, v->y)) <= SCREEN_LIMIT)) {
            return false;
        }
    }
    return true;
}

static int sr_draw_mesh(void *self, const MoTechMesh *m) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    int rc = need_frame(r);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!m || (m->vertex_count > 0 && !m->vertices)) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t count = m->indices ? m->index_count : m->vertex_count;
    if (count % INDICES_PER_TRIANGLE != 0 || !mesh_drawable(r, m, count)) {
        return MOTECH_ERR_INVALID; /* refused whole: nothing is drawn */
    }
    for (uint32_t i = 0; i < count; i += INDICES_PER_TRIANGLE) {
        uint32_t i0 = m->indices ? m->indices[i] : i;
        uint32_t i1 = m->indices ? m->indices[i + 1] : i + 1;
        uint32_t i2 = m->indices ? m->indices[i + 2] : i + 2;
        fill_triangle(r, to_fix(r, &m->vertices[i0]), to_fix(r, &m->vertices[i1]),
                      to_fix(r, &m->vertices[i2]), m->vertices[i0].color);
    }
    return MOTECH_OK;
}

static int sr_end_frame(void *self) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    int rc = need_frame(r);
    if (rc != MOTECH_OK) {
        return rc;
    }
    r->in_frame = false;
    r->have_frame = true;
    return MOTECH_OK;
}

static int sr_readback(void *self, uint8_t *out, size_t capacity, uint32_t *width,
                       uint32_t *height) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    if (!r || !r->have_frame || r->in_frame) {
        return MOTECH_ERR_INVALID;
    }
    if (width) {
        *width = r->width;
    }
    if (height) {
        *height = r->height;
    }
    size_t need = (size_t)r->width * r->height * BYTES_PER_PIXEL;
    if (!out || capacity < need) {
        return MOTECH_ERR_FULL;
    }
    memcpy(out, r->pixels, need);
    return MOTECH_OK;
}

static int sr_reload(void *self) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    if (!r || r->in_frame) {
        return MOTECH_ERR_INVALID;
    }
    r->have_frame = false; /* the finished frame came from the old content */
    return MOTECH_OK;
}

MoTechSoftRenderer *motech_soft_renderer_create(void) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)calloc(1, sizeof(MoTechSoftRenderer));
    if (!r) {
        return nullptr;
    }
    r->api = (MoTechRendererApi){r,
                                 sr_begin_frame,
                                 sr_clear,
                                 sr_set_viewport,
                                 sr_set_camera,
                                 sr_draw_quad,
                                 sr_draw_9slice,
                                 sr_draw_mesh,
                                 sr_end_frame,
                                 sr_readback,
                                 sr_reload};
    r->camera.zoom = 1.0f;
    return r;
}

void motech_soft_renderer_destroy(MoTechSoftRenderer *r) {
    if (r) {
        free(r->pixels);
        free(r);
    }
}

const MoTechRendererApi *motech_soft_renderer_api(const MoTechSoftRenderer *r) {
    return r ? &r->api : nullptr;
}
