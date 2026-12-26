#include "motech/render.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

constexpr uint32_t MAX_DIMENSION = MOTECH_RENDER_MAX_DIMENSION;
constexpr size_t BYTES_PER_PIXEL = 4;
static_assert(MOTECH_RENDER_MAX_PIXELS <= UINT32_MAX / BYTES_PER_PIXEL,
              "the largest frame fits a 32 bit size");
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
constexpr int64_t FIX_HALF = FIX_ONE / 2; /* from the corner of a pixel to its center */

/** A renderer that draws into its own RGBA buffer. */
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
    if (!a) {
        return false;
    }
    bool framed = a->begin_frame && a->end_frame && a->readback_rgba;
    bool viewed = a->clear && a->set_viewport && a->set_camera;
    bool drawn = a->draw_quad && a->draw_9slice && a->draw_mesh;
    return framed && viewed && drawn;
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

/** Multiplies two channel levels and divides by 255, rounded. */
static uint32_t mul255(uint32_t a, uint32_t b) {
    return (a * b + CHANNEL_HALF_LEVEL) / CHANNEL_MAX_LEVEL;
}

/** Draws one color over a pixel with a source over blend. */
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

/** The box of target pixels that drawing may change. */
typedef struct Clip {
    int32_t x0, y0, x1, y1; /* half open, inside the target */
} Clip;

/** Cuts the viewport to the target. */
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

/** Maps a world x to the screen. It is not clamped, or a shape far off the target would move
 * onto it. A result beyond the float range is infinite and the callers refuse it. */
static float to_screen_x(const MoTechSoftRenderer *r, float wx) {
    return (float)r->viewport.x + (wx - r->camera.x) * r->camera.zoom;
}

/** Maps a world y to the screen, unclamped like the x mapping. */
static float to_screen_y(const MoTechSoftRenderer *r, float wy) {
    return (float)r->viewport.y + (wy - r->camera.y) * r->camera.zoom;
}

/** Tells whether an image has pixels and an accepted size. */
static bool image_valid(const MoTechImage *img) {
    if (!img || !img->rgba) {
        return false;
    }
    bool filled = img->width > 0 && img->height > 0;
    return filled && img->width <= MAX_DIMENSION && img->height <= MAX_DIMENSION;
}

/** Tells whether every member of a rectangle is finite. */
static bool rect_finite(const MoTechRect *a) {
    bool placed = isfinite(a->x) && isfinite(a->y);
    bool sized = isfinite(a->w) && isfinite(a->h);
    return placed && sized;
}

/** Picks the texel under an image coordinate, held to the image. A lost coordinate gives 0. */
static size_t texel_at(float at, uint32_t size) {
    float held = at > 0.0f ? fminf(at, (float)size - 1.0f) : 0.0f;
    return (size_t)held;
}

/** Refuses a call that is made outside a frame. */
static int need_frame(const MoTechSoftRenderer *r) {
    return r && r->in_frame ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** Tells whether a frame of this size is inside the accepted range. */
static bool frame_size_ok(uint32_t width, uint32_t height) {
    bool filled = width > 0 && height > 0;
    bool sided = width <= MAX_DIMENSION && height <= MAX_DIMENSION;
    return filled && sided && (uint64_t)width * height <= MOTECH_RENDER_MAX_PIXELS;
}

/** Grows the pixel buffer to hold need bytes. A failure keeps the old buffer. */
static int reserve_pixels(MoTechSoftRenderer *r, size_t need) {
    if (need <= r->capacity) {
        return MOTECH_OK;
    }
    uint8_t *p = (uint8_t *)realloc(r->pixels, need);
    if (!p) {
        return MOTECH_ERR_NOMEM;
    }
    r->pixels = p;
    r->capacity = need;
    return MOTECH_OK;
}

/** Opens a frame with a full viewport and default camera. A new size clears the pixels. */
static int sr_begin_frame(void *self, uint32_t width, uint32_t height) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    if (!r || r->in_frame || !frame_size_ok(width, height)) {
        return MOTECH_ERR_INVALID;
    }
    size_t need = (size_t)width * height * BYTES_PER_PIXEL;
    int rc = reserve_pixels(r, need);
    if (rc != MOTECH_OK) {
        return rc;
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

/** Fills the whole target with one color. */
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

/** Sets the viewport. A zero width or height selects the whole target. */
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

/** Sets the camera and refuses one that is not finite or has no positive zoom. */
static int sr_set_camera(void *self, const MoTechCamera *cam) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    int rc = need_frame(r);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!cam) {
        return MOTECH_ERR_INVALID;
    }
    bool lost = !isfinite(cam->x) || !isfinite(cam->y);
    bool unzoomed = !(cam->zoom > 0.0f) || !isfinite(cam->zoom);
    if (lost || unzoomed) {
        return MOTECH_ERR_INVALID;
    }
    r->camera = *cam;
    return MOTECH_OK;
}

/** A half open box of target pixels. */
typedef struct Span {
    int32_t x0, y0, x1, y1;
} Span;

/** A quad on the screen, before it is cut to the clip rectangle. */
typedef struct ScreenQuad {
    float x0, y0, x1, y1;
} ScreenQuad;

/** Returns the address of a target pixel inside the clip rectangle. */
static uint8_t *pixel_at(const MoTechSoftRenderer *r, int64_t x, int64_t y) {
    return r->pixels + ((size_t)y * r->width + (size_t)x) * BYTES_PER_PIXEL;
}

/** Tells whether a quad is finite and has a finite source when it has an image. */
static bool quad_valid(const MoTechQuad *q) {
    if (!q || !rect_finite(&q->dst)) {
        return false;
    }
    if (!q->image) {
        return true;
    }
    return image_valid(q->image) && rect_finite(&q->src);
}

/** Places a rectangle on the screen. A result beyond the float range is infinite. */
static ScreenQuad screen_quad(const MoTechSoftRenderer *r, const MoTechRect *dst) {
    ScreenQuad s;
    s.x0 = to_screen_x(r, dst->x);
    s.y0 = to_screen_y(r, dst->y);
    s.x1 = s.x0 + dst->w * r->camera.zoom;
    s.y1 = s.y0 + dst->h * r->camera.zoom;
    return s;
}

/** Cuts a screen quad to the pixels whose centers it covers. False when it covers none. */
static bool covered_span(const MoTechSoftRenderer *r, ScreenQuad s, Span *out) {
    Clip c = clip_of(r);
    float x0 = fmaxf(ceilf(s.x0 - 0.5f), (float)c.x0);
    float y0 = fmaxf(ceilf(s.y0 - 0.5f), (float)c.y0);
    float x1 = fminf(ceilf(s.x1 - 0.5f), (float)c.x1);
    float y1 = fminf(ceilf(s.y1 - 0.5f), (float)c.y1);
    if (!(x0 < x1) || !(y0 < y1)) {
        return false;
    }
    *out = (Span){(int32_t)x0, (int32_t)y0, (int32_t)x1, (int32_t)y1};
    return true;
}

/** Blends one color over every pixel of a span. */
static void fill_span(MoTechSoftRenderer *r, Span span, MoTechColor col) {
    for (int32_t y = span.y0; y < span.y1; y++) {
        for (int32_t x = span.x0; x < span.x1; x++) {
            blend(pixel_at(r, x, y), col.r, col.g, col.b, col.a);
        }
    }
}

/** The part of the image a quad samples. An empty source selects all of the image. */
static MoTechRect source_rect(const MoTechQuad *q, const MoTechImage *img) {
    if (q->src.w > 0.0f && q->src.h > 0.0f) {
        return q->src;
    }
    return (MoTechRect){0.0f, 0.0f, (float)img->width, (float)img->height};
}

/** Blends one texel, tinted by a color, over a target pixel. */
static void blend_texel(uint8_t *dst, const uint8_t *t, MoTechColor tint) {
    blend(dst, (uint8_t)mul255(t[0], tint.r), (uint8_t)mul255(t[1], tint.g),
          (uint8_t)mul255(t[2], tint.b), mul255(t[ALPHA_OFFSET_BYTES], tint.a));
}

/** Samples the image of a quad at every pixel center of a span. */
static void texture_span(MoTechSoftRenderer *r, const MoTechQuad *q, const MoTechImage *img,
                         ScreenQuad s, Span span) {
    MoTechRect src = source_rect(q, img);
    float inv_w = src.w / (s.x1 - s.x0);
    float inv_h = src.h / (s.y1 - s.y0);
    for (int32_t y = span.y0; y < span.y1; y++) {
        float v = src.y + ((float)y + 0.5f - s.y0) * inv_h;
        size_t ty = texel_at(v, img->height);
        for (int32_t x = span.x0; x < span.x1; x++) {
            float u = src.x + ((float)x + 0.5f - s.x0) * inv_w;
            size_t at = (ty * img->width + texel_at(u, img->width)) * BYTES_PER_PIXEL;
            blend_texel(pixel_at(r, x, y), img->rgba + at, q->color);
        }
    }
}

/** Draws one quad, filled with its color or textured and tinted. */
static int sr_draw_quad(void *self, const MoTechQuad *q) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    int rc = need_frame(r);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!quad_valid(q)) {
        return MOTECH_ERR_INVALID;
    }
    if (!(q->dst.w > 0.0f) || !(q->dst.h > 0.0f)) {
        return MOTECH_OK;
    }
    ScreenQuad s = screen_quad(r, &q->dst);
    if (!isfinite(s.x0) || !isfinite(s.y0)) {
        return MOTECH_ERR_INVALID; /* the camera moves the quad out of the float range */
    }
    Span span;
    if (!covered_span(r, s, &span)) {
        return MOTECH_OK;
    }
    const MoTechImage *img = q->image;
    if (img) {
        texture_span(r, q, img, s, span);
    } else {
        fill_span(r, span, q->color);
    }
    return MOTECH_OK;
}

/** Tells whether a part of a panel has pixels both in the image and on the target. */
static bool part_shows(const MoTechRect *dst, const MoTechRect *src) {
    bool read = src->w > 0.0f && src->h > 0.0f;
    bool written = dst->w > 0.0f && dst->h > 0.0f;
    return read && written;
}

/** Tells whether a part of a panel can be drawn: finite, and on the screen in the float range. */
static bool part_placeable(const MoTechSoftRenderer *r, const MoTechRect *dst) {
    return rect_finite(dst) && isfinite(to_screen_x(r, dst->x)) && isfinite(to_screen_y(r, dst->y));
}

/** Tells whether every part that shows can be drawn, so that a panel is refused whole. */
static bool parts_placeable(const MoTechSoftRenderer *r, const MoTechRect *dst,
                            const MoTechRect *src) {
    for (int i = 0; i < NINE_SLICE_PARTS; i++) {
        if (part_shows(&dst[i], &src[i]) && !part_placeable(r, &dst[i])) {
            return false;
        }
    }
    return true;
}

/** Draws a panel in nine parts, or none of it when a part cannot be placed. */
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
    if (!parts_placeable(r, dst, src)) {
        return MOTECH_ERR_INVALID;
    }
    for (int i = 0; i < NINE_SLICE_PARTS && rc == MOTECH_OK; i++) {
        if (part_shows(&dst[i], &src[i])) {
            MoTechQuad q = {dst[i], src[i], s->image, s->color};
            rc = sr_draw_quad(self, &q);
        }
    }
    return rc;
}

/** A screen point in fixed point with FIX_SHIFT fraction bits. */
typedef struct FixPoint {
    int64_t x, y;
} FixPoint;

/** Places a vertex on the screen in fixed point. */
static FixPoint to_fix(const MoTechSoftRenderer *r, const MoTechVertex *v) {
    FixPoint p;
    p.x = (int64_t)lroundf(to_screen_x(r, v->x) * (float)FIX_ONE);
    p.y = (int64_t)lroundf(to_screen_y(r, v->y) * (float)FIX_ONE);
    return p;
}

/** Rounds toward negative infinity, like an arithmetic shift right by FIX_SHIFT. */
static int64_t fix_floor(int64_t v) {
    int64_t q = v / FIX_ONE;
    return v % FIX_ONE < 0 ? q - 1 : q;
}

/** Gives the signed side of a point against the edge from a to b. */
static int64_t edge(FixPoint a, FixPoint b, int64_t px, int64_t py) {
    return (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
}

/** Tells whether an edge of a wound triangle is a top or a left edge. */
static bool top_left(FixPoint a, FixPoint b) {
    int64_t dx = b.x - a.x, dy = b.y - a.y;
    bool top = dy == 0 && dx > 0;
    return dy < 0 || top;
}

/** Applies the top left rule, so a point on a shared edge is drawn once. */
static bool inside(int64_t e, bool tl) {
    bool on_edge = e == 0 && tl;
    return e > 0 || on_edge;
}

/** The smallest of three fixed point coordinates. */
static int64_t min3(int64_t a, int64_t b, int64_t c) {
    int64_t ab = a < b ? a : b;
    return ab < c ? ab : c;
}

/** The largest of three fixed point coordinates. */
static int64_t max3(int64_t a, int64_t b, int64_t c) {
    int64_t ab = a > b ? a : b;
    return ab > c ? ab : c;
}

/** The pixels a triangle can touch inside the clip rectangle. It may be empty. */
static Span triangle_span(const MoTechSoftRenderer *r, FixPoint a, FixPoint b, FixPoint c) {
    Clip cl = clip_of(r);
    int64_t x0 = fix_floor(min3(a.x, b.x, c.x)) - 1;
    int64_t y0 = fix_floor(min3(a.y, b.y, c.y)) - 1;
    int64_t x1 = fix_floor(max3(a.x, b.x, c.x)) + 2; /* half open */
    int64_t y1 = fix_floor(max3(a.y, b.y, c.y)) + 2;
    Span s;
    s.x0 = (int32_t)(x0 < cl.x0 ? cl.x0 : x0);
    s.y0 = (int32_t)(y0 < cl.y0 ? cl.y0 : y0);
    s.x1 = (int32_t)(x1 > cl.x1 ? cl.x1 : x1);
    s.y1 = (int32_t)(y1 > cl.y1 ? cl.y1 : y1);
    return s;
}

/** A triangle wound so that its inside has positive edge values, with its top left edges. */
typedef struct Triangle {
    FixPoint a, b, c;
    bool tl_ab, tl_bc, tl_ca;
} Triangle;

/** Tells whether a pixel center belongs to a triangle. */
static bool covers(const Triangle *t, int64_t px, int64_t py) {
    return inside(edge(t->a, t->b, px, py), t->tl_ab) &&
           inside(edge(t->b, t->c, px, py), t->tl_bc) && inside(edge(t->c, t->a, px, py), t->tl_ca);
}

/** Blends one color over a triangle of either winding. A flat one draws nothing. */
static void fill_triangle(MoTechSoftRenderer *r, FixPoint a, FixPoint b, FixPoint c,
                          MoTechColor col) {
    int64_t area = edge(a, b, c.x, c.y);
    if (area == 0) {
        return;
    }
    if (area < 0) {
        FixPoint swap = b;
        b = c;
        c = swap;
    }
    const Triangle t = {a, b, c, top_left(a, b), top_left(b, c), top_left(c, a)};
    Span s = triangle_span(r, a, b, c);
    for (int32_t y = s.y0; y < s.y1; y++) {
        int64_t py = y * FIX_ONE + FIX_HALF;
        for (int32_t x = s.x0; x < s.x1; x++) {
            if (covers(&t, x * FIX_ONE + FIX_HALF, py)) {
                blend(pixel_at(r, x, y), col.r, col.g, col.b, col.a);
            }
        }
    }
}

/** The vertex that the i-th place of the triangle list names. */
static uint32_t vertex_of(const MoTechMesh *m, uint32_t i) {
    return m->indices ? m->indices[i] : i;
}

/** Tells whether a vertex lands within SCREEN_LIMIT pixels of the origin. */
static bool vertex_near(const MoTechSoftRenderer *r, const MoTechVertex *v) {
    return fabsf(to_screen_x(r, v->x)) <= SCREEN_LIMIT &&
           fabsf(to_screen_y(r, v->y)) <= SCREEN_LIMIT;
}

/**
 * Tells whether every index is in range and every vertex lands within SCREEN_LIMIT pixels.
 * @param r The renderer whose camera and viewport place the vertices.
 * @param m The mesh to check.
 * @param count The number of indices, or of vertices when the mesh has no indices.
 */
static bool mesh_drawable(const MoTechSoftRenderer *r, const MoTechMesh *m, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        uint32_t at = vertex_of(m, i);
        if (at >= m->vertex_count || !vertex_near(r, &m->vertices[at])) {
            return false;
        }
    }
    return true;
}

/** Draws the triangle that starts at the i-th place of the list. */
static void draw_triangle(MoTechSoftRenderer *r, const MoTechMesh *m, uint32_t i) {
    const MoTechVertex *v0 = &m->vertices[vertex_of(m, i)];
    const MoTechVertex *v1 = &m->vertices[vertex_of(m, i + 1)];
    const MoTechVertex *v2 = &m->vertices[vertex_of(m, i + 2)];
    fill_triangle(r, to_fix(r, v0), to_fix(r, v1), to_fix(r, v2), v0->color);
}

/** Draws the triangles of a mesh, or none of them when the mesh is refused. */
static int sr_draw_mesh(void *self, const MoTechMesh *m) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    int rc = need_frame(r);
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool lost = m && m->vertex_count > 0 && !m->vertices;
    if (!m || lost) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t count = m->indices ? m->index_count : m->vertex_count;
    if (count % INDICES_PER_TRIANGLE != 0 || !mesh_drawable(r, m, count)) {
        return MOTECH_ERR_INVALID; /* refused whole: nothing is drawn */
    }
    for (uint32_t i = 0; i < count; i += INDICES_PER_TRIANGLE) {
        draw_triangle(r, m, i);
    }
    return MOTECH_OK;
}

/** Closes the frame so that it can be read back. */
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

/** Copies out the finished frame and reports its size, even when the buffer is too small. */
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

/** Drops the finished frame on a content reload, and refuses one inside a frame. */
static int sr_reload(void *self) {
    MoTechSoftRenderer *r = (MoTechSoftRenderer *)self;
    if (!r || r->in_frame) {
        return MOTECH_ERR_INVALID;
    }
    r->have_frame = false; /* the finished frame came from the old content */
    r->width = 0;          /* so the next frame starts clear at any size */
    r->height = 0;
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
