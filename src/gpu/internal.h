#ifndef MOTECH_GPU_INTERNAL_H
#define MOTECH_GPU_INTERNAL_H

#include "motech/gpu.h"

/*
 * Private seams of the GPU module. No title includes this file.
 *
 * The core owns the names, checks every command and show, and calls each readback back. A backend
 * only does the work, so both backends refuse the same input with the same status.
 */

/** Sizes of the texts a device keeps. */
enum { MOTECH_GPU_REASON_BYTES = 160, MOTECH_GPU_ERROR_BYTES = 224 };

/** The rows that a table remembers from its last lookups. */
enum { MOTECH_GPU_RECENT_ROWS = 256 };

/** The share of a texel that rounds a nearest sample of a show up, so both backends agree on a
 *  sample that falls between two texels. */
constexpr float MOTECH_GPU_TIE = 1.0f / 256.0f;

/** The distance that lies on the edge of a glyph in a distance field. */
constexpr float MOTECH_GPU_FIELD_EDGE = 128.0f / 255.0f;

/** One target, texture or overlay texture. A backend reads its own members of the storage. */
typedef struct MoTechGpuSurface {
    uint64_t name;
    int32_t width, height;
    uint32_t levels;
    bool with_depth;
    uint32_t *color;   /* software: the pixels of every level, one after the other */
    float *depth;      /* software: the depth plane, or nullptr */
    uint32_t gl_color; /* OpenGL: the color texture */
    uint32_t gl_depth; /* OpenGL: the depth texture, or 0 */
    uint32_t gl_frame; /* OpenGL: the framebuffer over both, or 0 for a texture */
} MoTechGpuSurface;

/** Surfaces sorted by name. */
typedef struct MoTechGpuSurfaces {
    MoTechGpuSurface *rows;
    size_t count;
    size_t capacity;
    /* The row where a name was last found, by the low bits of the name. A row that moved since
     * holds another name, so a lookup compares it and needs no reset. */
    uint32_t recent[MOTECH_GPU_RECENT_ROWS];
} MoTechGpuSurfaces;

/** A checked pass with its surfaces looked up. */
typedef struct MoTechGpuPass {
    const MoTechGpuPassCommand *command;
    const MoTechGpuList *list;
    const MoTechGpuSurface *color;
    const MoTechGpuSurface *depth; /* nullptr for none */
} MoTechGpuPass;

/** A checked show with its surfaces looked up. */
typedef struct MoTechGpuFrame {
    const MoTechGpuShow *show;
    const MoTechGpuSurface *shown; /* nullptr shows black */
    const MoTechGpuSurface *other; /* the target of the other rows, or `shown` */
    int32_t width, height;         /* of the output */
    MoTechGpuRect clip;            /* dest inside the output, zero sides for none */
} MoTechGpuFrame;

/**
 * What a backend does for the core. Every call returns a status and gives its reason through
 * motech_gpu_fail. Arguments are checked before the call.
 */
typedef struct MoTechGpuBackend {
    /* Uploads the vertices of a list before its first command. */
    int (*begin)(void *device, const MoTechGpuList *list);
    /* Gives a surface zeroed storage, or leaves it without any. */
    int (*make)(void *device, MoTechGpuSurface *surface, bool is_target);
    void (*drop)(void *device, MoTechGpuSurface *surface);
    /* Copies the top left overlap of a target into a fresh one. */
    int (*keep)(void *device, const MoTechGpuSurface *old, const MoTechGpuSurface *fresh);
    int (*upload)(void *device, const MoTechGpuSurface *surface, const MoTechGpuUploadCommand *up,
                  bool is_target);
    int (*copy)(void *device, const MoTechGpuSurface *target, const MoTechGpuSurface *texture,
                MoTechGpuRect rect);
    int (*pass)(void *device, const MoTechGpuPass *pass);
    int (*read)(void *device, const MoTechGpuSurface *target, const MoTechGpuReadback *readback);
    void (*output_size)(void *device, int32_t *width, int32_t *height);
    int (*show)(void *device, const MoTechGpuFrame *frame);
    int (*gpu_time)(void *device, uint64_t *ns);
    /* The context is gone. Later calls of drop make no GPU call. */
    void (*forget)(void *device);
} MoTechGpuBackend;

/** The part both devices share. */
typedef struct MoTechGpuCore {
    MoTechGpuApi api;
    const MoTechGpuBackend *backend;
    void *device;
    MoTechGpuSurfaces targets;
    MoTechGpuSurfaces textures;
    MoTechGpuSurfaces overlays; /* by key */
    int32_t surface_side;
    int32_t output_side;
    char reason[MOTECH_GPU_REASON_BYTES];
    char error[MOTECH_GPU_ERROR_BYTES];
} MoTechGpuCore;

/** Fills a core and its table for a device. The limits are set by the caller. */
void motech_gpu_core_init(MoTechGpuCore *core, const MoTechGpuBackend *backend, void *device);
/** Drops every surface and frees the name tables. */
void motech_gpu_core_clear(MoTechGpuCore *core);
/** Keeps the reason of a refusal and returns its status. */
int motech_gpu_fail(MoTechGpuCore *core, int status, const char *reason);
/** Finds a surface by name, or returns nullptr. */
MoTechGpuSurface *motech_gpu_find(const MoTechGpuSurfaces *surfaces, uint64_t name);
/** The same for the names that thousands of draws repeat. It remembers the row, so only the thread
 * of the device may call it. */
MoTechGpuSurface *motech_gpu_find_drawn(MoTechGpuSurfaces *surfaces, uint64_t name);
/** What turns the distance of a field into the cover of an output pixel for one quad of a run. It
 * is finite and at least 1, or 0 for a run without a field. */
float motech_gpu_field_range(const MoTechGpuShow *show, const MoTechGpuOverlayRun *run,
                             const MoTechGpuSurface *texture, const MoTechGpuOverlayQuad *quad);
/** A place on the output in pixels from the origin of a block. */
typedef struct MoTechGpuPlace {
    float x, y;
} MoTechGpuPlace;
/** Places a corner of a mesh over dest, from a pixel of the output on. The result is finite and on
 * the 1/256 pixel grid of the drivers, so every device covers the same pixels. */
MoTechGpuPlace motech_gpu_place(const MoTechGpuShow *show, const MoTechGpuOverlayVertex *vertex,
                                int32_t left, int32_t top);
/** The side of a level: the side of level 0 halved `level` times, down to 1. */
int32_t motech_gpu_level_side(int32_t side, uint32_t level);
/** Writes the pixels of an upload to rows that are `stride` pixels apart, stretched over rect. */
void motech_gpu_stretch(const MoTechGpuUploadCommand *up, uint32_t *to, size_t stride);

/** One draw for the software rasterizer. */
typedef struct MoTechGpuRaster {
    const MoTechGpuSurface *color;
    const MoTechGpuSurface *depth;    /* nullptr for none */
    const MoTechGpuSurface *texture;  /* nullptr for none */
    const MoTechGpuSurface *lightmap; /* nullptr for none */
    const MoTechGpuPipeline *pipeline;
    const MoTechGpuVertex *vertices;
    uint32_t vertex_count;
    int32_t first_row, last_row; /* draws from first_row to one before last_row */
} MoTechGpuRaster;

/** Draws the triangles of one draw into the rows of its surfaces. */
void motech_gpu_raster(const MoTechGpuRaster *job);

/** Stretches the shown target over a part of the captured pixels, which lies inside dest and the
 *  capture and may be empty. */
void motech_gpu_scale(const MoTechGpuFrame *frame, MoTechGpuRect part);

/** A color of four channels, 0 to 1 when stored. */
typedef struct MoTechGpuColor {
    float r, g, b, a;
} MoTechGpuColor;

/** Unpacks 0xAABBGGRR. */
MoTechGpuColor motech_gpu_unpack(uint32_t pixel);
/** Limits each channel to 0 to 1 and packs 0xAABBGGRR. */
uint32_t motech_gpu_pack(MoTechGpuColor color);
/** Mixes from a at 0 to b at 1. */
MoTechGpuColor motech_gpu_mix(MoTechGpuColor a, MoTechGpuColor b, float amount);

#endif
