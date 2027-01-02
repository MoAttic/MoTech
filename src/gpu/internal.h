#ifndef MOTECH_GPU_INTERNAL_H
#define MOTECH_GPU_INTERNAL_H

#include "motech/gpu.h"
#include "motech/gpu_backend.h"

/*
 * What the core and the two devices of the engine share beside motech/gpu_backend.h. No title and
 * no plugin includes this file.
 */

/** The share of a texel that rounds a nearest sample of a show up, so both backends agree on a
 *  sample that falls between two texels. */
constexpr float MOTECH_GPU_TIE = 1.0f / 256.0f;

/** The distance that lies on the edge of a glyph in a distance field. */
constexpr float MOTECH_GPU_FIELD_EDGE = 128.0f / 255.0f;

/** Finds a name that thousands of draws repeat. It remembers the row, so only the thread of the
 * device may call it. */
MoTechGpuSurface *motech_gpu_find_drawn(MoTechGpuSurfaces *surfaces, uint64_t name);
/** Makes room for one more row. False without memory. */
bool motech_gpu_reserve_row(MoTechGpuSurfaces *surfaces);
/** Files a surface with storage under its name. The room for its row is there. */
void motech_gpu_file_surface(MoTechGpuSurfaces *surfaces, MoTechGpuSurface fresh);
/** Drops the storage of a filed surface and forgets its name. */
void motech_gpu_remove_surface(MoTechGpuCore *core, MoTechGpuSurfaces *surfaces,
                               MoTechGpuSurface *row);
/** Checks a name that a command creates. */
int motech_gpu_check_name(MoTechGpuCore *core, const MoTechGpuSurfaces *surfaces, uint64_t name);
/** Checks that every field of some vertices is finite and every w above 0. A picture of many views
 * brings some 100000. */
int motech_gpu_check_vertices(MoTechGpuCore *core, const MoTechGpuVertex *vertices, size_t count);
/** Checks the mesh, the range and the matrix of a draw with a placement. */
int motech_gpu_check_placed(MoTechGpuCore *core, const MoTechGpuDraw *draw);
/** True for a skin with a number of bones in range whose every value that a draw reads is finite.
 */
bool motech_gpu_skin_valid(const MoTechGpuSkin *skin);
/** Gathers the skins and the placements that the draws of a list name. False without memory. */
bool motech_gpu_share(MoTechGpuShared *shared, const MoTechGpuList *list);
/** Frees the tables. */
void motech_gpu_share_clear(MoTechGpuShared *shared);
/** The row of a skin that a draw of the list names. */
size_t motech_gpu_skin_row(const MoTechGpuShared *shared, const MoTechGpuSkin *skin);
/** Runs a command of a static mesh and refuses every other kind as unknown. */
int motech_gpu_run_mesh(MoTechGpuCore *core, const MoTechGpuCommand *command);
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
