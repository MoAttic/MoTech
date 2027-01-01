#include <math.h>
#include <string.h>

#include "internal.h"

/*
 * The checks and the commands of static meshes, and the check of vertices that lists share.
 */

constexpr size_t CHECKED_AT_ONCE = 32; /* vertices */

/** The reason that the calls over a name share. */
static const char *const UNKNOWN_MESH = "no mesh has this name";

/**
 * True when every field of some vertices is finite and every w is above 0. This reads the bits of
 * the floats in one flat row without a branch, which a compiler turns into vector code. One step of
 * the exponent carries the bits of an infinity or a NaN into the sign bit and those of no other
 * number.
 */
static bool block_valid(const MoTechGpuVertex *vertices, size_t count) {
    constexpr uint32_t SIGN = 0x80000000u;
    constexpr uint32_t EXPONENT_STEP = 0x00800000u;
    constexpr size_t W = offsetof(MoTechGpuVertex, w) / sizeof(float);
    constexpr size_t WORDS = CHECKED_AT_ONCE * MOTECH_GPU_VERTEX_FLOATS;
    uint32_t bits[WORDS];
    memcpy(bits, vertices, count * sizeof *vertices);
    /* The loops below always read the whole block, since a limit that varies costs a bounds check
     * for each number. So the first vertex fills what the last block of a list leaves free. */
    for (size_t i = count; i < CHECKED_AT_ONCE; i++) {
        memcpy(&bits[i * MOTECH_GPU_VERTEX_FLOATS], vertices, sizeof *vertices);
    }
    uint32_t bad = 0;
    for (size_t i = 0; i < WORDS; i++) {
        bad |= (bits[i] & ~SIGN) + EXPONENT_STEP;
    }
    for (size_t i = W; i < WORDS; i += MOTECH_GPU_VERTEX_FLOATS) {
        bad |= bits[i] | (bits[i] - 1u); /* the sign bit of a w below 0, of -0 or of 0 */
    }
    return (bad & SIGN) == 0;
}

int motech_gpu_check_vertices(MoTechGpuCore *core, const MoTechGpuVertex *vertices, size_t count) {
    for (size_t i = 0; i < count; i += CHECKED_AT_ONCE) {
        size_t left = count - i;
        if (!block_valid(vertices + i, left < CHECKED_AT_ONCE ? left : CHECKED_AT_ONCE)) {
            return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                                   "a vertex is not finite or its w is not above 0");
        }
    }
    return MOTECH_OK;
}

/** True when a matrix is finite and a color is finite and 0 or more. */
static bool placement_valid(const MoTechGpuPlacement *at) {
    float sum = 0.0f;
    for (size_t i = 0; i < MOTECH_GPU_MATRIX_FLOATS; i++) {
        sum += at->to_clip[i] * 0.0f;
    }
    bool colored = true;
    for (size_t i = 0; i < MOTECH_GPU_COLOR_CHANNELS; i++) {
        colored = colored && at->color[i] >= 0.0f && isfinite(at->color[i]);
    }
    return sum == 0.0f && colored;
}

int motech_gpu_check_placed(MoTechGpuCore *core, const MoTechGpuDraw *draw) {
    const MoTechGpuPlacement *at = draw->pipeline.placement;
    bool whole = draw->vertex_count % MOTECH_GPU_TRIANGLE_VERTICES == 0;
    const MoTechGpuSurface *mesh = motech_gpu_find_drawn(&core->meshes, at->mesh);
    if (!mesh) {
        return motech_gpu_fail(core, MOTECH_ERR_NOT_FOUND, UNKNOWN_MESH);
    }
    if (!whole || (uint64_t)draw->first_vertex + draw->vertex_count > mesh->index_count) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "a draw leaves the indices of its mesh or cuts a triangle");
    }
    if (draw->pipeline.space != MOTECH_GPU_SPACE_CLIP || !placement_valid(at)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "a placed draw needs the clip space, a finite matrix and a color "
                               "of 0 or more");
    }
    return MOTECH_OK;
}

/** Checks the vertices and the indices of a new mesh. */
static int check_mesh_data(MoTechGpuCore *core, const MoTechGpuMeshCommand *c) {
    if (c->vertex_count > INT32_MAX || c->index_count > INT32_MAX) {
        return motech_gpu_fail(core, MOTECH_ERR_FULL, "a mesh holds too many vertices or indices");
    }
    bool shaped = c->vertex_count >= 1 && c->index_count >= MOTECH_GPU_TRIANGLE_VERTICES &&
                  c->index_count % MOTECH_GPU_TRIANGLE_VERTICES == 0;
    if (!shaped || !c->vertices || !c->indices) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "a mesh needs vertices and three indices for each triangle");
    }
    for (size_t i = 0; i < c->index_count; i++) {
        if (c->indices[i] >= c->vertex_count) {
            return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                                   "an index of a mesh is past its vertices");
        }
    }
    return motech_gpu_check_vertices(core, c->vertices, c->vertex_count);
}

/** Creates a static mesh. */
static int create_mesh(MoTechGpuCore *core, const MoTechGpuMeshCommand *c) {
    int rc = motech_gpu_check_name(core, &core->meshes, c->mesh);
    if (rc == MOTECH_OK) {
        rc = check_mesh_data(core, c);
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!motech_gpu_reserve_row(&core->meshes)) {
        return motech_gpu_fail(core, MOTECH_ERR_NOMEM, "no memory for another name");
    }
    MoTechGpuSurface fresh = {
        .name = c->mesh, .vertex_count = c->vertex_count, .index_count = c->index_count};
    rc = core->backend->make_mesh(core->device, &fresh, c);
    if (rc == MOTECH_OK) {
        motech_gpu_file_surface(&core->meshes, fresh);
    }
    return rc;
}

/** Replaces colors of a static mesh. */
static int color_mesh(MoTechGpuCore *core, const MoTechGpuMeshCommand *c) {
    const MoTechGpuSurface *mesh = motech_gpu_find(&core->meshes, c->mesh);
    if (!mesh) {
        return motech_gpu_fail(core, MOTECH_ERR_NOT_FOUND, UNKNOWN_MESH);
    }
    if (!c->colors || c->vertex_count < 1 ||
        (uint64_t)c->first_vertex + c->vertex_count > mesh->vertex_count) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "the colors are missing or leave the vertices of the mesh");
    }
    size_t count = (size_t)c->vertex_count * MOTECH_GPU_COLOR_CHANNELS;
    for (size_t i = 0; i < count; i++) {
        if (!isfinite(c->colors[i])) {
            return motech_gpu_fail(core, MOTECH_ERR_INVALID, "a color is not finite");
        }
    }
    return core->backend->color_mesh(core->device, mesh, c);
}

/** Destroys a static mesh. */
static int destroy_mesh(MoTechGpuCore *core, uint32_t name) {
    MoTechGpuSurface *mesh = motech_gpu_find(&core->meshes, name);
    if (!mesh) {
        return motech_gpu_fail(core, MOTECH_ERR_NOT_FOUND, UNKNOWN_MESH);
    }
    motech_gpu_remove_surface(core, &core->meshes, mesh);
    return MOTECH_OK;
}

int motech_gpu_run_mesh(MoTechGpuCore *core, const MoTechGpuCommand *c) {
    switch (c->kind) {
    case MOTECH_GPU_CREATE_MESH:
        return create_mesh(core, &c->as.mesh);
    case MOTECH_GPU_COLOR_MESH:
        return color_mesh(core, &c->as.mesh);
    case MOTECH_GPU_DESTROY_MESH:
        return destroy_mesh(core, c->as.mesh.mesh);
    default:
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the kind is unknown");
    }
}
