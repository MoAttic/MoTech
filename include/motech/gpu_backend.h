#ifndef MOTECH_GPU_BACKEND_H
#define MOTECH_GPU_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#include "motech/gpu.h"
#include "motech/safety.h"

/**
 * @module The seam under a GPU device, for the code that writes one. The core owns the names,
 * checks every command and show, and calls each readback back. A backend only does the work, so
 * every device refuses the same input with the same status. A title never includes this header. Its
 * records have no table prefix, so a backend MUST be built from the engine source it is linked to.
 */

/** Sizes of the texts a device keeps. */
enum { MOTECH_GPU_REASON_BYTES = 160, MOTECH_GPU_ERROR_BYTES = 224 };

/** The rows that a table remembers from its last lookups. */
enum { MOTECH_GPU_RECENT_ROWS = 256 };

/**
 * One target, texture, overlay texture or static mesh.
 * @behavior Holds what the core knows of it and the storage that the backend gave it.
 * @invariant A backend writes only its own members of the storage. The core drops no storage of a
 * borrowed target.
 */
typedef struct MoTechGpuSurface {
    uint64_t name;
    int32_t width, height;
    uint32_t levels;
    bool with_depth;
    bool borrowed;     /* the storage belongs to the title */
    bool bottom_up;    /* row 0 of the storage is the lowest row of the picture */
    uint32_t *color;   /* software: the pixels of every level, one after the other */
    float *depth;      /* software: the depth plane, or nullptr */
    uint32_t gl_color; /* OpenGL: the color texture */
    uint32_t gl_depth; /* OpenGL: the depth texture, or 0 */
    uint32_t gl_frame; /* OpenGL: the framebuffer over both, or 0 for a texture */
    void *object;      /* a backend outside the engine: its texture */
    /* A static mesh has these and no sides. */
    uint32_t vertex_count;
    uint32_t index_count;
    MoTechGpuVertex *vertices; /* software: the copy of the vertices */
    uint32_t *indices;         /* software: the copy of the indices */
    uint32_t bones;            /* the highest bone of a skin vertex plus 1, or 0 without any */
    uint8_t *index_bones;      /* core: the bone of each index, or nullptr below two bones */
    MoTechGpuSkinVertex *skin; /* software: the copy of the skin vertices, or nullptr */
    uint32_t gl_array;         /* OpenGL: the vertex array over the buffers */
    uint32_t gl_vertices;      /* OpenGL: the vertex buffer */
    uint32_t gl_colors;        /* OpenGL: the color buffer */
    uint32_t gl_indices;       /* OpenGL: the index buffer */
    uint32_t gl_skin;          /* OpenGL: the buffer of the skin vertices, or 0 */
} MoTechGpuSurface;

/**
 * Surfaces sorted by name.
 * @behavior Remembers in `recent` the row where a name was last found, by the low bits of the name.
 * A row that moved since holds another name, so a lookup compares it and needs no reset.
 */
typedef struct MoTechGpuSurfaces {
    MoTechGpuSurface *rows;
    size_t count;
    size_t capacity;
    uint32_t recent[MOTECH_GPU_RECENT_ROWS];
} MoTechGpuSurfaces;

/**
 * A checked pass.
 * @behavior Holds the command, its list and the surfaces that it names.
 */
typedef struct MoTechGpuPass {
    const MoTechGpuPassCommand *command;
    const MoTechGpuList *list;
    const MoTechGpuSurface *color;
    MOTECH_NULLABLE(const MoTechGpuSurface *) depth; /* nullptr for none */
} MoTechGpuPass;

/**
 * A checked show.
 * @behavior Holds the show, the surfaces that it names, the size of the upright output that the
 * picture is laid out on and the size of the output itself. With turns in the show the two differ,
 * and a backend draws the upright picture aside and then motech_gpu_turn_corners over the output.
 */
typedef struct MoTechGpuFrame {
    const MoTechGpuShow *show;
    const MoTechGpuSurface *shown;     /* nullptr shows black */
    const MoTechGpuSurface *other;     /* the target of the other rows, or `shown` */
    int32_t width, height;             /* of the upright output */
    int32_t glass_width, glass_height; /* of the output */
    MoTechGpuRect clip;                /* dest inside the upright output, zero sides for none */
} MoTechGpuFrame;

/**
 * A skin that one or more draws of a list name.
 * @behavior Holds the skin and whether every value that a draw reads of it is in range.
 * @invariant A pass with a skin that is not valid is refused before it draws.
 */
typedef struct MoTechGpuSharedSkin {
    const MoTechGpuSkin *skin;
    bool valid;
} MoTechGpuSharedSkin;

/**
 * What the draws of one list share, so a further view of a thing costs its draw alone.
 * @behavior `skins` holds each skin of the list once, by its address. `places` holds the placement
 * of each placed draw in the order of the list, once for neighbors that share it.
 * @invariant Gathered before begin and valid until the list ends.
 */
typedef struct MoTechGpuShared {
    MoTechGpuSharedSkin *skins;
    size_t skin_count, skin_room;
    uint32_t *slots; /* open addressing over the skins, row plus 1 */
    size_t slot_count;
    const MoTechGpuPlacement **places;
    size_t place_count, place_room;
} MoTechGpuShared;

/**
 * What a backend does for the core.
 * @behavior begin takes the vertices of a list and what its draws share before its first command.
 * end runs once after the last command of a list that began, also after a refused one. make gives a
 * surface zeroed storage, or leaves it without any. borrow takes the texture of the title that a
 * command names. make_mesh gives a static mesh its storage from a command and color_mesh replaces
 * colors of it. drop frees what make and make_mesh gave. keep copies the top left overlap of a
 * target into a fresh one. show_depth fills a color target with the depth of another one, as
 * SHOW_DEPTH says. output_size writes the size of the output in pixels. forget runs when the
 * context is gone, and later calls of drop make no GPU call.
 * @invariant Arguments are checked before the call. Every call that returns a status gives its
 * reason through motech_gpu_fail. With shows_only the core refuses every command but BORROW_TARGET
 * and DESTROY_TARGET with MOTECH_ERR_UNSUPPORTED, and make_mesh, color_mesh, keep, copy,
 * show_depth, pass and read may be nullptr. end may always be nullptr.
 */
typedef struct MoTechGpuBackend {
    bool shows_only;
    int (*begin)(void *device, const MoTechGpuList *list);
    int (*end)(void *device);
    int (*make)(void *device, MoTechGpuSurface *surface, bool is_target);
    int (*borrow)(void *device, MoTechGpuSurface *surface, const MoTechGpuBorrowCommand *command);
    int (*make_mesh)(void *device, MoTechGpuSurface *mesh, const MoTechGpuMeshCommand *command);
    int (*color_mesh)(void *device, const MoTechGpuSurface *mesh,
                      const MoTechGpuMeshCommand *command);
    void (*drop)(void *device, MoTechGpuSurface *surface);
    int (*keep)(void *device, const MoTechGpuSurface *old, const MoTechGpuSurface *fresh);
    int (*upload)(void *device, const MoTechGpuSurface *surface, const MoTechGpuUploadCommand *up,
                  bool is_target);
    int (*copy)(void *device, const MoTechGpuSurface *target, const MoTechGpuSurface *texture,
                MoTechGpuRect rect);
    int (*show_depth)(void *device, const MoTechGpuSurface *color, const MoTechGpuSurface *depth,
                      MoTechGpuRect rect);
    int (*pass)(void *device, const MoTechGpuPass *pass);
    int (*read)(void *device, const MoTechGpuSurface *target, const MoTechGpuReadback *readback);
    void (*output_size)(void *device, int32_t *width, int32_t *height);
    int (*show)(void *device, const MoTechGpuFrame *frame);
    int (*gpu_time)(void *device, uint64_t *ns);
    void (*forget)(void *device);
} MoTechGpuBackend;

/**
 * The part that every device shares.
 * @behavior Holds the table of the device, its backend, the surfaces and meshes by name and the
 * last failure. Overlay textures are named by their key.
 */
typedef struct MoTechGpuCore {
    MoTechGpuApi api;
    const MoTechGpuBackend *backend;
    void *device;
    MoTechGpuSurfaces targets;
    MoTechGpuSurfaces textures;
    MoTechGpuSurfaces overlays;
    MoTechGpuSurfaces meshes;
    MoTechGpuShared shared; /* of the list that runs */
    int32_t surface_side;
    int32_t output_side;
    char reason[MOTECH_GPU_REASON_BYTES];
    char error[MOTECH_GPU_ERROR_BYTES];
} MoTechGpuCore;

/**
 * Fills a core and its table for a device.
 * @behavior Leaves both limits at 0.
 * @invariant The caller sets the limits. The backend and the device outlive the core.
 */
void motech_gpu_core_init(MoTechGpuCore *core, const MoTechGpuBackend *backend, void *device);
/**
 * Drops every surface of a core.
 * @behavior Drops the storage that the device made and frees the name tables.
 */
void motech_gpu_core_clear(MoTechGpuCore *core);
/**
 * Keeps the reason of a refusal.
 * @behavior Copies the text, cut to its room, and returns the given status.
 */
int motech_gpu_fail(MoTechGpuCore *core, int status, const char *reason);
/**
 * Finds a surface by name.
 * @behavior Returns its row, valid until the next command, or nullptr.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechGpuSurface *)
    motech_gpu_find(const MoTechGpuSurfaces *surfaces, uint64_t name);

/**
 * One corner of an overlay triangle in output pixels.
 * @behavior Holds the place from the top left, the texture place, the color and the range. A range
 * above 0 turns the alpha of a texel, which is then a distance, into the cover of a pixel.
 */
typedef struct MoTechGpuCorner {
    float x, y, u, v;
    float color[MOTECH_GPU_COLOR_CHANNELS];
    float range;
} MoTechGpuCorner;

/** The corners of the two triangles that turn an upright picture onto the output. */
#define MOTECH_GPU_TURN_CORNERS 6

/**
 * Places an upright picture over the whole output, turned by the turns of the show.
 * @behavior Writes two triangles in output pixels from the top left whose texture places run from 0
 * to 1 over the upright picture, white and without a range. With bottom_up the first row of the
 * texture is the lowest of the picture, as in an OpenGL framebuffer.
 * @invariant A nearest sample at the center of each output pixel takes exactly one upright pixel.
 */
void motech_gpu_turn_corners(const MoTechGpuFrame *frame, bool bottom_up,
                             MoTechGpuCorner out[MOTECH_GPU_TURN_CORNERS]);

/**
 * Counts the corners that draw a run.
 * @behavior Counts six for each quad and one for each index. Returns SIZE_MAX for more than
 * INT32_MAX, which no driver draws in one call.
 */
[[nodiscard]] size_t motech_gpu_corner_count(const MoTechGpuOverlayRun *run);
/**
 * Places a run over dest.
 * @behavior Writes the two triangles of every quad and then those of the indices. A quad gets the
 * whole pixels whose centers it covers, so every device covers the same ones.
 * @invariant `out` has room for motech_gpu_corner_count corners. It is only written, so it may be
 * mapped memory. `texture` is that of the key, or nullptr for key 0.
 */
void motech_gpu_place_run(const MoTechGpuFrame *frame, const MoTechGpuOverlayRun *run,
                          MOTECH_NULLABLE(const MoTechGpuSurface *) texture, MoTechGpuCorner *out);

#endif
