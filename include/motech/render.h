#ifndef MOTECH_RENDER_H
#define MOTECH_RENDER_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"
#include "motech/ui.h"

/* RGBA8, straight (not premultiplied) alpha. */
typedef struct MoTechColor {
    uint8_t r, g, b, a;
} MoTechColor;

/* Borrowed RGBA8 pixels, row major, top row first. The caller keeps them alive. */
typedef struct MoTechImage {
    uint32_t width;
    uint32_t height;
    const uint8_t *rgba; /* width * height * 4 bytes */
} MoTechImage;

/* Target pixels. Zero width or height selects the whole target. */
typedef struct MoTechViewport {
    int32_t x, y, width, height;
} MoTechViewport;

/*
 * 2D camera. A world point (wx, wy) lands on the viewport pixel
 * ((wx - x) * zoom, (wy - y) * zoom). The default camera {0, 0, 1} makes world
 * units equal to viewport pixels.
 */
typedef struct MoTechCamera {
    float x, y;
    float zoom; /* greater than 0 */
} MoTechCamera;

/* An axis aligned quad in world units. A nullptr image fills with `color`. */
typedef struct MoTechQuad {
    MoTechRect dst;
    MoTechRect src; /* pixels of the image, zero width or height selects all of it */
    const MoTechImage *image;
    MoTechColor color; /* multiplied with the image, or the fill without an image */
} MoTechQuad;

/*
 * A 9 slice panel. The borders cut the image (src_border, in image pixels) and
 * the destination (dst_border, in world units). Borders that do not fit shrink
 * together, the same rule as motech_ui_nine_slice.
 */
typedef struct MoTech9Slice {
    MoTechRect dst;
    MoTechInsets dst_border;
    const MoTechImage *image; /* required */
    MoTechInsets src_border;
    MoTechColor color; /* multiplied with the image */
} MoTech9Slice;

typedef struct MoTechVertex {
    float x, y; /* world units */
    MoTechColor color;
} MoTechVertex;

/*
 * Flat shaded triangles. Each triangle is filled with the color of its first
 * vertex. Without indices the vertices are taken three at a time. Winding does
 * not matter and triangles draw in order, so later ones cover earlier ones.
 */
typedef struct MoTechMesh {
    const MoTechVertex *vertices;
    uint32_t vertex_count;
    const uint32_t *indices; /* may be nullptr */
    uint32_t index_count;
} MoTechMesh;

/*
 * Renderer plugin contract. Every callback is mandatory. Draw calls and the
 * state setters are valid between begin_frame and end_frame only and return
 * MOTECH_ERR_INVALID outside a frame. begin_frame resets the viewport to the
 * whole target and the camera to {0, 0, 1}.
 */
typedef struct MoTechRendererApi {
    void *self;
    int (*begin_frame)(void *self, uint32_t width, uint32_t height);
    int (*clear)(void *self, MoTechColor color);
    int (*set_viewport)(void *self, MoTechViewport viewport);
    int (*set_camera)(void *self, const MoTechCamera *camera);
    int (*draw_quad)(void *self, const MoTechQuad *quad);
    int (*draw_9slice)(void *self, const MoTech9Slice *slice);
    int (*draw_mesh)(void *self, const MoTechMesh *mesh);
    int (*end_frame)(void *self);
    /*
     * Copies the last finished frame as RGBA8, top row first. Always reports the
     * size. Returns MOTECH_ERR_FULL when `capacity` is too small or `out` is
     * nullptr, so a caller can ask for the size first.
     */
    int (*readback_rgba)(void *self, uint8_t *out, size_t capacity, uint32_t *width,
                         uint32_t *height);
} MoTechRendererApi;

/* True when every callback of the table is set. */
bool motech_renderer_api_complete(const MoTechRendererApi *api);

/*
 * Headless software reference renderer. Pure integer blending and edge
 * functions give the same pixels on every compiler and machine. It needs no
 * window, SDL or OpenGL and is the oracle for the renderer conformance checks.
 *
 * Pixel centers decide coverage. Blending is source over with straight alpha:
 * out = (src * a + dst * (255 - a) + 127) / 255 per color channel.
 */
typedef struct MoTechSoftRenderer MoTechSoftRenderer;

[[nodiscard]] MoTechSoftRenderer *motech_soft_renderer_create(void);
void motech_soft_renderer_destroy(MoTechSoftRenderer *renderer);
/* The table stays valid until the renderer is destroyed. */
const MoTechRendererApi *motech_soft_renderer_api(const MoTechSoftRenderer *renderer);

/* 64 bit FNV-1a over RGBA8 bytes, handy to compare frames. */
uint64_t motech_render_hash(const uint8_t *rgba, size_t size);

#endif
