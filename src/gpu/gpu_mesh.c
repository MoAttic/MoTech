#include <math.h>
#include <stdlib.h>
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

/** True when every number is finite. */
static bool all_finite(const float *numbers, size_t count) {
    float sum = 0.0f;
    for (size_t i = 0; i < count; i++) {
        sum += numbers[i] * 0.0f;
    }
    return sum == 0.0f;
}

/** True when a matrix is finite and a color is finite and 0 or more. */
static bool placement_valid(const MoTechGpuPlacement *at) {
    bool colored = true;
    for (size_t i = 0; i < MOTECH_GPU_COLOR_CHANNELS; i++) {
        colored = colored && at->color[i] >= 0.0f && isfinite(at->color[i]);
    }
    return colored && all_finite(at->to_clip, MOTECH_GPU_MATRIX_FLOATS);
}

/** True for a skin with a number of bones in range whose every value that a draw reads is finite.
 */
static bool skin_valid(const MoTechGpuSkin *skin) {
    if (skin->bone_count < 1 || skin->bone_count > MOTECH_GPU_BONES) {
        return false;
    }
    bool finite = all_finite(skin->ambient, MOTECH_GPU_SKIN_AXES) && isfinite(skin->most);
    for (size_t i = 0; i < MOTECH_GPU_SKIN_LIGHTS; i++) {
        finite = finite && all_finite(skin->light_colors[i], MOTECH_GPU_SKIN_AXES);
    }
    for (size_t i = 0; i < skin->bone_count; i++) {
        const MoTechGpuBone *bone = &skin->bones[i];
        finite = finite && all_finite(bone->to_model, MOTECH_GPU_MATRIX_FLOATS);
        for (size_t k = 0; k < MOTECH_GPU_SKIN_LIGHTS; k++) {
            finite = finite && all_finite(bone->directions[k], MOTECH_GPU_SKIN_AXES);
        }
    }
    return finite;
}

/** True when each index of a draw names a vertex whose bone is below `bones`. Only a mesh with more
 * bones than that is read. */
static bool draw_within_bones(const MoTechGpuSurface *mesh, const MoTechGpuDraw *draw,
                              uint32_t bones) {
    if (mesh->bones <= bones) {
        return true;
    }
    uint32_t highest = 0;
    for (size_t i = 0; i < draw->vertex_count; i++) {
        uint32_t bone = mesh->index_bones[draw->first_vertex + i];
        highest = bone > highest ? bone : highest;
    }
    return highest < bones;
}

/** Checks the skin of a draw whose mesh and range are checked. */
static int check_skin(MoTechGpuCore *core, const MoTechGpuSurface *mesh,
                      const MoTechGpuDraw *draw) {
    const MoTechGpuSkin *skin = draw->pipeline.placement->skin;
    if (mesh->bones == 0) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "a skin needs a mesh with skin vertices");
    }
    if (!skin_valid(skin)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "a skin needs 1 to 3 bones and finite values");
    }
    if (!draw_within_bones(mesh, draw, skin->bone_count)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "a vertex follows a bone that the skin does not have");
    }
    return MOTECH_OK;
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
    return at->skin ? check_skin(core, mesh, draw) : MOTECH_OK;
}

/** Checks the skin vertices of a new mesh, which may have none. */
static int check_skin_vertices(MoTechGpuCore *core, const MoTechGpuMeshCommand *c) {
    for (size_t i = 0; c->skin && i < c->vertex_count; i++) {
        const MoTechGpuSkinVertex *v = &c->skin[i];
        if (v->bone >= MOTECH_GPU_BONES || !all_finite(v->normal, MOTECH_GPU_SKIN_AXES)) {
            return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                                   "a skin vertex has a normal that is not finite or a bone past "
                                   "the last one");
        }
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
    int rc = motech_gpu_check_vertices(core, c->vertices, c->vertex_count);
    return rc == MOTECH_OK ? check_skin_vertices(core, c) : rc;
}

/** Counts the bones of a new mesh and keeps the bone of each index when there are two or more.
 * False without memory. */
static bool keep_bones(MoTechGpuSurface *mesh, const MoTechGpuMeshCommand *c) {
    for (size_t i = 0; c->skin && i < c->vertex_count; i++) {
        uint32_t needed = c->skin[i].bone + 1;
        mesh->bones = needed > mesh->bones ? needed : mesh->bones;
    }
    if (mesh->bones <= 1) {
        return true;
    }
    mesh->index_bones = (uint8_t *)calloc(c->index_count, sizeof(uint8_t));
    for (size_t i = 0; mesh->index_bones && i < c->index_count; i++) {
        mesh->index_bones[i] = (uint8_t)c->skin[c->indices[i]].bone;
    }
    return mesh->index_bones != nullptr;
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
    if (!keep_bones(&fresh, c)) {
        return motech_gpu_fail(core, MOTECH_ERR_NOMEM, "no memory for the bones of the mesh");
    }
    rc = core->backend->make_mesh(core->device, &fresh, c);
    if (rc == MOTECH_OK) {
        motech_gpu_file_surface(&core->meshes, fresh);
    } else {
        free(fresh.index_bones);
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
