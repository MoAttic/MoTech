#ifndef MOTECH_GPU_H
#define MOTECH_GPU_H

#include <stddef.h>
#include <stdint.h>

#include "motech/gpu_draw.h"
#include "motech/gpu_overlay.h"
#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/status.h"
#include "motech/workers.h"

/**
 * @module The GPU device contract: recorded lists of textured, blended and depth tested triangles,
 * render targets, static meshes and shows. A show places one target on the output with an overlay.
 * A static mesh is uploaded once and drawn with a matrix in any number of passes. A software and
 * an OpenGL backend implement it. A title that draws its own scene lends the texture of it as a
 * borrowed target and shows that. Every call MUST come from one thread, and the module starts no
 * thread and holds no lock. A title that records on another thread owns the queue between the two.
 * The software device draws on the threads of a MoTechWorkers when its owner lends one.
 */

/* The name no target, no texture and no mesh has. */
#define MOTECH_GPU_NO_NAME 0u

/**
 * What a command does.
 * @behavior Names the member of a MoTechGpuCommand that is set.
 */
typedef enum MoTechGpuCommandKind : uint32_t {
    MOTECH_GPU_CREATE_TARGET = 1,
    MOTECH_GPU_RESIZE_TARGET,
    MOTECH_GPU_DESTROY_TARGET,
    MOTECH_GPU_CREATE_TEXTURE,
    MOTECH_GPU_DESTROY_TEXTURE,
    MOTECH_GPU_UPLOAD_TEXTURE,
    MOTECH_GPU_UPLOAD_TARGET,
    MOTECH_GPU_COPY_TARGET,
    MOTECH_GPU_PASS,
    MOTECH_GPU_READBACK,
    MOTECH_GPU_BORROW_TARGET,
    MOTECH_GPU_CREATE_MESH,
    MOTECH_GPU_COLOR_MESH,
    MOTECH_GPU_DESTROY_MESH,
    MOTECH_GPU_SHOW_DEPTH
} MoTechGpuCommandKind;

/**
 * CREATE_TARGET, RESIZE_TARGET and DESTROY_TARGET.
 * @behavior A new target is all zero in color and depth. A resize keeps the overlap from the top
 * left and zeroes the rest.
 * @invariant The title picks the names. A used name returns MOTECH_ERR_EXISTS, an unknown one
 * MOTECH_ERR_NOT_FOUND and a side past the limit MOTECH_ERR_FULL. A resize reads no with_depth.
 */
typedef struct MoTechGpuTargetCommand {
    uint32_t target;
    int32_t width, height;
    uint32_t with_depth;
} MoTechGpuTargetCommand;

/**
 * BORROW_TARGET: names a target over a texture that the title made and draws into.
 * @behavior A show reads the texture as it is at that time, without a copy. The loan ends with
 * DESTROY_TARGET, which leaves the texture as it is.
 * @invariant The refusals of the name and the sides are those of CREATE_TARGET. A show is the only
 * use of a borrowed target. Any other command that names it returns MOTECH_ERR_INVALID, so the
 * device never writes, resizes or frees it. The texture has one sample for each pixel and exactly
 * these sides, holds straight color from 0 to 1 and outlives the loan. The member of another
 * device is 0 or nullptr, or the command returns MOTECH_ERR_INVALID.
 */
typedef struct MoTechGpuBorrowCommand {
    uint32_t target;
    int32_t width, height;
    uint32_t bottom_up;  /* 1 when row 0 is the lowest row, as OpenGL draws a scene, or 0 */
    uint32_t gl_texture; /* OpenGL: a GL_TEXTURE_2D that is complete with its own filter */
    MOTECH_NULLABLE(void *)
    object; /* the texture of a device outside the engine. Software: the
             * pixels as uint32_t 0xAABBGGRR */
} MoTechGpuBorrowCommand;

/**
 * CREATE_TEXTURE and DESTROY_TEXTURE.
 * @behavior A new texture is all zero. Each level halves the one before, down to 1.
 * @invariant The refusals are those of the target commands. levels is from 1 to the number of
 * sizes from that of level 0 down to 1 by 1.
 */
typedef struct MoTechGpuTextureCommand {
    uint32_t texture;
    int32_t width, height;
    uint32_t levels;
} MoTechGpuTextureCommand;

/**
 * CREATE_MESH, COLOR_MESH and DESTROY_MESH: a triangle list that stays on the device.
 * @behavior CREATE_MESH copies the vertices and the indices. A draw reaches them by a
 * MoTechGpuPlacement in its pipeline and uploads none of them. COLOR_MESH replaces the colors of
 * `vertex_count` vertices from `first_vertex` with four floats a vertex, such as for the light of a
 * room. DESTROY_MESH frees the mesh. A draw may pose and light a mesh that has skin vertices.
 * @invariant The title picks the names, which meshes do not share with targets or textures. The
 * refusals of the name are those of the target commands. CREATE_MESH takes vertex_count of 1 or
 * more and index_count of 3 or more, a multiple of 3, with every index below vertex_count and every
 * vertex as a list takes it. A count past INT32_MAX returns MOTECH_ERR_FULL. COLOR_MESH takes a
 * range of 1 or more vertices inside the mesh and finite colors. CREATE_MESH reads no first_vertex
 * and no colors, COLOR_MESH reads its range and colors and DESTROY_MESH reads the name alone.
 */
typedef struct MoTechGpuMeshCommand {
    uint32_t mesh;
    uint32_t first_vertex;
    const MoTechGpuVertex *vertices; /* vertex_count of them */
    const uint32_t *indices MOTECH_COUNTED_BY_OR_NULL(index_count);
    const float *colors; /* 4 * vertex_count of them */
    uint32_t vertex_count;
    uint32_t index_count;
    MOTECH_NULLABLE(const MoTechGpuSkinVertex *) skin; /* vertex_count of them */
} MoTechGpuMeshCommand;

/**
 * UPLOAD_TEXTURE and UPLOAD_TARGET. Pixels are 0xAABBGGRR, top row first.
 * @behavior A texture takes rect texels of one level. A target takes a grid that is stretched over
 * rect: the pixel at x reads grid column x * grid_width / rect.width in integer math.
 * @invariant pixel_count is exactly the size of the grid, which for a texture is that of rect. A
 * texture reads no grid sides and a target reads no level.
 */
typedef struct MoTechGpuUploadCommand {
    uint32_t name; /* a texture or a target */
    uint32_t level;
    MoTechGpuRect rect;
    int32_t grid_width, grid_height;
    const uint32_t *pixels MOTECH_COUNTED_BY(pixel_count);
    size_t pixel_count;
} MoTechGpuUploadCommand;

/**
 * COPY_TARGET: copies pixels of a target into a texture, on the GPU.
 * @behavior Writes rect of the target to the top left of level 0 of the texture.
 * @invariant rect fits into both.
 */
typedef struct MoTechGpuCopyCommand {
    uint32_t target;
    uint32_t texture;
    MoTechGpuRect rect;
} MoTechGpuCopyCommand;

/**
 * SHOW_DEPTH: fills a color target with the depth plane of another one, without drawing it again.
 * @behavior Each pixel takes motech_gpu_depth_color of the depth under its center, with rect of the
 * depth stretched over the whole color target.
 * @invariant depth is not color, has a depth plane and holds rect. No depth changes.
 */
typedef struct MoTechGpuDepthCommand {
    uint32_t color, depth;
    MoTechGpuRect rect;
} MoTechGpuDepthCommand;

/**
 * PASS: clears, then draws in order.
 * @behavior Draws into the color of one target, with the depth of the same or of another target.
 * @invariant The depth target has a depth plane of the same size as the color target. A clear or a
 * draw that needs depth without one returns MOTECH_ERR_INVALID. Every draw is checked before the
 * first clear, so a refused pass changes no pixel. A draw never samples a texture that is its own
 * target, since a target reaches a texture by COPY_TARGET only.
 */
typedef struct MoTechGpuPassCommand {
    uint32_t color;
    uint32_t depth; /* MOTECH_GPU_NO_NAME for none */
    uint32_t clears_color;
    uint32_t clear_color; /* 0xAABBGGRR */
    uint32_t clears_depth;
    float clear_depth; /* 0 to 1 */
    const MoTechGpuDraw *draws MOTECH_COUNTED_BY(draw_count);
    size_t draw_count;
} MoTechGpuPassCommand;

/**
 * READBACK: copies pixels out, 0xAABBGGRR, top row first.
 * @behavior Fills `pixels`, then calls `done` with the status on the device thread.
 * @invariant `done` runs exactly once for every readback of a replayed list, with the failure when
 * this or an earlier command failed, so a waiting thread always wakes. pixel_count is the size of
 * rect. A list whose prefix is refused is not read, so its `done` calls do not run.
 */
typedef struct MoTechGpuReadback {
    uint32_t target;
    MoTechGpuRect rect;
    uint32_t *pixels MOTECH_COUNTED_BY(pixel_count);
    size_t pixel_count;
    void (*done)(void *user, int status);
    void *user;
} MoTechGpuReadback;

/**
 * One command of a list.
 * @behavior `kind` names the member of `as` that is set.
 * @invariant An unknown kind returns MOTECH_ERR_INVALID.
 */
typedef struct MoTechGpuCommand {
    uint32_t kind; /* MoTechGpuCommandKind */
    uint32_t reserved;
    union {
        MoTechGpuTargetCommand target;
        MoTechGpuTextureCommand texture;
        MoTechGpuUploadCommand upload;
        MoTechGpuCopyCommand copy;
        MoTechGpuDepthCommand depth;
        MoTechGpuPassCommand pass;
        MoTechGpuReadback readback;
        MoTechGpuBorrowCommand borrow;
        MoTechGpuMeshCommand mesh;
    } as;
} MoTechGpuCommand;

/**
 * Commands in order and the vertices of their draws.
 * @behavior Holds one unit of work of a device.
 * @invariant Everything in it is borrowed for the call only.
 */
typedef struct MoTechGpuList {
    MoTechTableHeader table;
    const MoTechGpuCommand *commands MOTECH_COUNTED_BY(command_count);
    size_t command_count;
    const MoTechGpuVertex *vertices MOTECH_COUNTED_BY(vertex_count);
    size_t vertex_count;
} MoTechGpuList;

/**
 * What the output shows.
 * @behavior Clears the output to black, stretches `source` of the target over `dest`, multiplies
 * rgb by brightness, draws the overlay over dest and swaps. With other_field, a source row whose
 * parity differs from `parity` comes from the other target. With `capture`, the finished output
 * pixels are read before the swap and `done` runs as for a list. The target of a capture is unused.
 * With turns, the picture is laid out upright and drawn turned by that many quarter turns
 * clockwise: dest and the overlay are then in the upright output, whose sides are those of the
 * output swapped for an odd turn, while a capture reads the turned output itself.
 * @invariant turns is 0 to 3. dest may reach past the output and is clipped, never moved or scaled.
 * The overlay is clipped to dest. The other target has the size and the row order of the first. The
 * same show twice gives the same pixels, also with a list in between that leaves its targets.
 * The parity counts rows from the top of the picture, also for a target that is bottom_up.
 */
typedef struct MoTechGpuShow {
    MoTechTableHeader table;
    uint32_t target; /* MOTECH_GPU_NO_NAME shows black and the overlay */
    uint32_t other_field;
    MoTechGpuRect source;
    uint32_t parity; /* 0 or 1 */
    MoTechGpuRect dest;
    uint32_t linear;
    float brightness; /* 0 to 1 */
    uint32_t turns;   /* quarter turns clockwise, 0 to 3 */
    int32_t design_width, design_height;
    const MoTechGpuOverlayRun *overlay MOTECH_COUNTED_BY(overlay_count);
    size_t overlay_count;
    MOTECH_NULLABLE(const MoTechGpuReadback *) capture; /* may be nullptr */
} MoTechGpuShow;

/**
 * The largest sides a device takes.
 * @behavior Holds the limit of targets and textures and the limit of the output.
 * @invariant Output sides are the limit of the viewport.
 */
typedef struct MoTechGpuLimits {
    MoTechTableHeader table;
    int32_t surface_side;
    int32_t output_side;
} MoTechGpuLimits;

/**
 * The GPU plugin contract. Every callback is mandatory.
 * @behavior replay runs a list. show puts a target on the output. limits gives the largest sides.
 * gpu_time gives the GPU time of the last finished show with the lists before it. It returns
 * MOTECH_ERR_NOT_FOUND while none has finished and MOTECH_ERR_UNSUPPORTED without a timer. forget
 * drops every object without a GPU call, because the context is gone. error describes the last
 * failure and names the command.
 * @invariant replay stops at the first failure and returns its status. The commands before it stay
 * done. A failure of the driver returns MOTECH_ERR_IO. An output past output_side returns
 * MOTECH_ERR_FULL and draws nothing. gpu_time never waits. No failure selects another backend. The
 * caller fills the prefix of the limits.
 */
typedef struct MoTechGpuApi {
    MoTechTableHeader table;
    void *self;
    int (*replay)(void *self, const MoTechGpuList *list);
    int (*show)(void *self, const MoTechGpuShow *show);
    int (*limits)(void *self, MoTechGpuLimits *out);
    int (*gpu_time)(void *self, uint64_t *ns);
    void (*forget)(void *self);
    const char *(*error)(void *self);
} MoTechGpuApi;

/**
 * Checks a device table.
 * @behavior Returns MOTECH_OK when the prefix and every callback are right.
 * @invariant Returns the refusals of motech_table_check, or MOTECH_ERR_CONTRACT. No callback runs.
 */
[[nodiscard]] int motech_gpu_api_check(const MoTechGpuApi *api);

/**
 * The color that stands for a depth, which a draw with depth_color writes.
 * @behavior Takes depth * 65535 as a whole number of 16 bits, with the low byte in red and the high
 * byte in green. Blue is 0 and alpha is 1. A depth of n / 65535 gives exactly n, which the 1 / 16
 * that is added before the rest is cut off keeps safe from the rounding of a driver.
 * @invariant A depth below 0 or NaN counts as 0 and one above 1 as 1. A clear of a view of the
 * depth takes this color for the cleared depth. Two devices differ by at most 1 for other depths.
 */
[[nodiscard]] uint32_t motech_gpu_depth_color(float depth);

/**
 * The software backend.
 * @behavior Replays lists on the CPU and is the reference of the conformance checks. A show
 * computes only the pixels of its capture, so an output of any size costs no memory for itself.
 * @invariant Pixel centers and the top left rule decide coverage. One machine gives the same pixels
 * every run. Its limits are INT32_MAX and a surface that does not fit returns MOTECH_ERR_NOMEM.
 */
typedef struct MoTechGpuSoft MoTechGpuSoft;

/**
 * Creates a software device.
 * @behavior Returns a device without targets and without an output, or nullptr when memory is out.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechGpuSoft *) motech_gpu_soft_create(void);
/**
 * Destroys a software device.
 * @behavior Frees the device, its surfaces and its table. A null device is ignored.
 */
void motech_gpu_soft_destroy(MoTechGpuSoft *soft);
/**
 * The table of a software device.
 * @behavior Returns the table that drives the device, valid until the device is destroyed.
 */
[[nodiscard]] const MoTechGpuApi *motech_gpu_soft_api(const MoTechGpuSoft *soft MOTECH_BORROWED);
/**
 * Sets the output size of the next shows.
 * @behavior Stores the size, or returns MOTECH_ERR_INVALID for a side below 1.
 * @invariant A show before the first size returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_gpu_soft_set_output(MoTechGpuSoft *soft, int32_t width, int32_t height);
/**
 * Lends threads to the next replays and shows.
 * @behavior Copies the table, or takes the threads back for nullptr. A new device has none.
 * @invariant The pixels are the same bits with any threads and with none. Returns the refusals of
 * motech_table_check, or MOTECH_ERR_INVALID without a run or for a number of threads out of range.
 */
[[nodiscard]] int motech_gpu_soft_set_workers(MoTechGpuSoft *soft,
                                              MOTECH_NULLABLE(const MoTechWorkers *) workers);

/**
 * The OpenGL profile of the context.
 * @behavior Picks the version line of the shaders.
 */
typedef enum MoTechGlProfile : uint32_t { MOTECH_GL_ES_30 = 1, MOTECH_GL_CORE_33 } MoTechGlProfile;

/* Any GL entry point. The backend casts it to the exact type with the driver calling convention. */
typedef void (*MoTechGlFn)(void);

/**
 * What the GL backend needs from the owner of the window.
 * @behavior load finds a GL function by its full name or returns nullptr. output_size writes the
 * drawable size in pixels. swap shows the back buffer.
 * @invariant The context is current on the calling thread for every call of the device, from
 * creation to destruction. The table is copied and `self` outlives the device. The backend includes
 * no system GL header and links no GL library. A title that also draws in this context calls the
 * device with culling, the stencil test and sRGB writes off and without sampler objects on texture
 * units 0 and 1. It sets all of its own state again after each call of the device.
 */
typedef struct MoTechGlHost {
    MoTechTableHeader table;
    void *self;
    uint32_t profile; /* MoTechGlProfile */
    uint32_t reserved;
    MoTechGlFn (*load)(void *self, const char *name);
    void (*output_size)(void *self, int32_t *width, int32_t *height);
    void (*swap)(void *self);
} MoTechGlHost;

/**
 * The OpenGL ES 3.0 and OpenGL 3.3 core backend.
 * @behavior Replays lists and shows targets through the functions of its host.
 * @invariant After forget every replay and show returns MOTECH_ERR_IO.
 */
typedef struct MoTechGpuGl MoTechGpuGl;

/**
 * Creates a GL device in the current context.
 * @behavior Loads the functions, builds the shaders and writes the device.
 * @invariant A refusal writes no device, deletes what it made and writes the reason with the name
 * of the missing function or the shader log. The timer functions are the only optional ones.
 */
[[nodiscard]] int motech_gpu_gl_create(const MoTechGlHost *host, MoTechGpuGl **out, char *error,
                                       size_t error_bytes);
/**
 * Destroys a GL device.
 * @behavior Deletes every GL object, unless forget ran, and frees the device.
 */
void motech_gpu_gl_destroy(MoTechGpuGl *gl);
/**
 * The table of a GL device.
 * @behavior Returns the table that drives the device, valid until the device is destroyed.
 */
[[nodiscard]] const MoTechGpuApi *motech_gpu_gl_api(const MoTechGpuGl *gl MOTECH_BORROWED);

#endif
