#ifndef MOTECH_RENDER_H
#define MOTECH_RENDER_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"
#include "motech/ui.h"

/**
 * @module The 2D Renderer plugin contract and the headless software reference renderer. Draw calls
 * MUST stay between begin_frame and end_frame.
 */

/** The largest width or height in pixels that the software renderer accepts for a frame or image.
 */
#define MOTECH_RENDER_MAX_DIMENSION 131072u
/** The most pixels of one frame or scene of a software renderer, which bounds its memory. A game
 * scales a larger surface down with motech_viewport_clamp.
 */
#define MOTECH_RENDER_MAX_PIXELS 268435456u

/**
 * RGBA8, straight (not premultiplied) alpha.
 * @behavior Holds four 8 bit channels r, g, b and a.
 * @invariant The alpha is straight, never premultiplied.
 */
typedef struct MoTechColor {
    uint8_t r, g, b, a;
} MoTechColor;

/**
 * Borrowed RGBA8 pixels, row major, top row first. The caller keeps them alive.
 * @behavior Describes an image by size and a pointer to its pixels.
 * @invariant The pixel buffer holds width * height * 4 bytes and outlives its use.
 */
typedef struct MoTechImage {
    uint32_t width;
    uint32_t height;
    const uint8_t *rgba; /* width * height * 4 bytes */
} MoTechImage;

/**
 * The pixels of a target. Zero width or height selects the whole target.
 * @behavior Holds the clip rectangle of the target in pixels.
 * @invariant A zero width or height selects the whole target. A negative one is refused.
 */
typedef struct MoTechViewport {
    int32_t x, y, width, height;
} MoTechViewport;

/**
 * A camera in 2D. A world point (wx, wy) lands on the viewport pixel
 * ((wx - x) * zoom, (wy - y) * zoom). The default camera {0, 0, 1} makes world
 * units equal to viewport pixels.
 * @behavior Maps world units to viewport pixels by an offset and a zoom.
 * @invariant The zoom is greater than 0 and every member is finite.
 */
typedef struct MoTechCamera {
    float x, y;
    float zoom; /* greater than 0 */
} MoTechCamera;

/**
 * An axis aligned quad in world units. A nullptr image fills with `color`.
 * @behavior Describes one rectangle to draw, textured or filled.
 * @invariant A source width or height that is not above 0 selects all of the image.
 */
typedef struct MoTechQuad {
    MoTechRect dst;
    MoTechRect src; /* pixels of the image, an empty size selects all of it */
    MOTECH_NULLABLE(const MoTechImage *) image;
    MoTechColor color; /* multiplied with the image, or the fill without an image */
} MoTechQuad;

/**
 * A 9 slice panel. The borders cut the image (src_border, in image pixels) and
 * the destination (dst_border, in world units). Borders that do not fit shrink
 * together, the same rule as motech_ui_nine_slice. So a border that is not above
 * 0, NaN too, counts as 0 and is not refused.
 * @behavior Describes a panel drawn as nine parts around its borders.
 * @invariant The image is required and borders that do not fit shrink together.
 */
typedef struct MoTech9Slice {
    MoTechRect dst;
    MoTechInsets dst_border;
    const MoTechImage *image; /* required */
    MoTechInsets src_border;
    MoTechColor color; /* multiplied with the image */
} MoTech9Slice;

/**
 * One mesh vertex.
 * @behavior Holds a position in world units and a color.
 * @invariant The position is 2D.
 */
typedef struct MoTechVertex {
    float x, y; /* world units */
    MoTechColor color;
} MoTechVertex;

/**
 * Flat shaded triangles. Each triangle is filled with the color of its first
 * vertex. Without indices the vertices are taken three at a time. Winding does
 * not matter and triangles draw in order, so later ones cover earlier ones.
 * @behavior Describes triangles by vertices and optional indices.
 * @invariant Each triangle takes the color of its first vertex and winding does not matter.
 */
typedef struct MoTechMesh {
    const MoTechVertex *vertices MOTECH_COUNTED_BY(vertex_count);
    uint32_t vertex_count;
    const uint32_t *indices MOTECH_COUNTED_BY_OR_NULL(index_count); /* may be nullptr */
    uint32_t index_count;
} MoTechMesh;

/**
 * Renderer plugin contract. Every callback but reload is mandatory. Draw calls and the
 * state setters are valid between begin_frame and end_frame only and return
 * MOTECH_ERR_INVALID outside a frame. begin_frame resets the viewport to the
 * whole target and the camera to {0, 0, 1}.
 * @behavior Draws one frame of quads, 9 slices and meshes and reads the pixels back.
 * @invariant Draw calls and state setters outside a frame return MOTECH_ERR_INVALID.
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
     * Copies the last finished frame as RGBA8, top row first. Returns
     * MOTECH_ERR_INVALID without a finished frame or inside a frame. Otherwise it
     * reports the size, and returns MOTECH_ERR_FULL when `capacity` is too small
     * or `out` is nullptr, so a caller can ask for the size first.
     */
    int (*readback_rgba)(void *self, uint8_t *out, size_t capacity, uint32_t *width,
                         uint32_t *height);
    /*
     * Optional live hook, may stay nullptr. Runs after the content packs were swapped, so the
     * renderer drops what it cached from the old content. Returns MOTECH_ERR_INVALID inside a
     * frame.
     */
    int (*reload)(void *self);
} MoTechRendererApi;

/**
 * Checks a table.
 * @behavior Returns true when every mandatory callback of the table is set, false for a null
 * table.
 * @invariant The table is not changed.
 */
bool motech_renderer_api_complete(const MoTechRendererApi *api);
/**
 * Reloads a renderer live.
 * @behavior Runs the optional reload hook so the renderer drops content derived state without
 * a restart. The soft renderer drops its last finished frame.
 * @invariant Returns MOTECH_ERR_CONTRACT for an incomplete table and MOTECH_ERR_UNSUPPORTED
 * when the table has no reload hook.
 */
int motech_renderer_reload(const MoTechRendererApi *api);

/**
 * Headless software reference renderer. Pure integer blending and edge
 * functions give the same pixels on every compiler and machine. It needs no
 * window, SDL or OpenGL and is the oracle for the renderer conformance checks.
 *
 * Pixel centers decide coverage. Blending is source over with straight alpha:
 * out = (src * a + dst * (255 - a) + 127) / 255 per color channel.
 * @behavior Renders frames on the CPU with integer math. A quad of empty size draws nothing.
 * @invariant Every compiler and machine gives the same pixels. A frame side of 0 or above
 * MOTECH_RENDER_MAX_DIMENSION and a frame of more than MOTECH_RENDER_MAX_PIXELS are refused. A draw
 * with a bad image, a value that is not finite or a position beyond the float range returns
 * MOTECH_ERR_INVALID and draws nothing. So does a mesh whose index count is not a multiple of 3,
 * has an index out of range or puts a vertex more than 2097152 pixels from the origin.
 */
typedef struct MoTechSoftRenderer MoTechSoftRenderer;

/**
 * Creates a renderer.
 * @behavior Returns a software renderer, or nullptr on failure.
 * @invariant The caller destroys the renderer exactly once.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechSoftRenderer *) motech_soft_renderer_create(void);
/**
 * Destroys a renderer.
 * @behavior Frees the renderer.
 * @invariant The table of the renderer is invalid afterwards.
 */
void motech_soft_renderer_destroy(MoTechSoftRenderer *renderer);
/**
 * The plugin table of a renderer.
 * @behavior Returns the table that drives the renderer.
 * @invariant The table stays valid until the renderer is destroyed.
 */
const MoTechRendererApi *
motech_soft_renderer_api(const MoTechSoftRenderer *renderer MOTECH_BORROWED);

/**
 * 64 bit FNV-1a over RGBA8 bytes, handy to compare frames.
 * @behavior Returns the FNV-1a hash of the bytes.
 * @invariant The same bytes always give the same hash.
 */
uint64_t motech_render_hash(const uint8_t *rgba, size_t size);

#endif
