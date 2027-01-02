#include "gpu_pose.h"

#include <math.h>
#include <stdlib.h>

/**
 * @module The posed vertices of the software device. A vertex under a skin MUST be posed and lit
 * once for a list, in floats as the shader does, and each view then only places it.
 */

constexpr size_t FIRST_ROOM = 64;

/** The room that holds `wanted` rows after doublings, or 0 when their bytes pass half of memory. */
static size_t room_for(size_t room, size_t wanted, size_t row_bytes) {
    constexpr size_t most = SIZE_MAX / 2;
    size_t grown = room > 0 ? room : FIRST_ROOM;
    while (grown < wanted && grown <= most / row_bytes / 2) {
        grown *= 2;
    }
    return grown >= wanted ? grown : 0;
}

bool motech_gpu_poses_begin(MoTechGpuPoses *poses, size_t skins) {
    poses->head_count = 0;
    if (skins > poses->head_room) {
        const size_t room = room_for(poses->head_room, skins, sizeof *poses->heads);
        size_t *heads = room > 0 ? (size_t *)realloc(poses->heads, room * sizeof *heads) : nullptr;
        if (!heads) {
            return false;
        }
        poses->heads = heads;
        poses->head_room = room;
    }
    poses->head_count = skins;
    motech_gpu_poses_forget(poses);
    return true;
}

void motech_gpu_poses_forget(MoTechGpuPoses *poses) {
    for (size_t i = 0; i < poses->head_count; i++) {
        poses->heads[i] = 0;
    }
    poses->range_count = 0;
    poses->vertex_count = 0;
}

void motech_gpu_poses_clear(MoTechGpuPoses *poses) {
    free(poses->heads);
    free(poses->ranges);
    free(poses->vertices);
    free(poses->corners.seen);
    free(poses->corners.placed);
    *poses = (MoTechGpuPoses){.heads = nullptr};
}

bool motech_gpu_corners_begin(MoTechGpuCorners *corners, const MoTechGpuSurface *mesh,
                              const MoTechGpuDraw *draw) {
    corners->stamp++;
    corners->count = 0;
    if (mesh->vertex_count > corners->seen_room || corners->stamp == 0) {
        const size_t room = room_for(corners->seen_room, mesh->vertex_count, sizeof *corners->seen);
        MoTechGpuSeen *seen = room > 0 ? (MoTechGpuSeen *)calloc(room, sizeof *seen) : nullptr;
        if (!seen) {
            corners->stamp--;
            return false;
        }
        free(corners->seen);
        corners->seen = seen;
        corners->seen_room = room;
        corners->stamp = 1;
    }
    if (draw->vertex_count > corners->placed_room) {
        const size_t room =
            room_for(corners->placed_room, draw->vertex_count, sizeof *corners->placed);
        MoTechGpuVertex *placed =
            room > 0 ? (MoTechGpuVertex *)realloc(corners->placed, room * sizeof *placed) : nullptr;
        if (!placed) {
            return false;
        }
        corners->placed = placed;
        corners->placed_room = room;
    }
    return true;
}

/** Makes room for one more range and its vertices. */
static bool reserve(MoTechGpuPoses *poses, size_t vertices) {
    if (poses->range_count == poses->range_room) {
        const size_t room =
            room_for(poses->range_room, poses->range_count + 1, sizeof *poses->ranges);
        MoTechGpuPosed *ranges =
            room > 0 ? (MoTechGpuPosed *)realloc(poses->ranges, room * sizeof *ranges) : nullptr;
        if (!ranges) {
            return false;
        }
        poses->ranges = ranges;
        poses->range_room = room;
    }
    const size_t wanted = poses->vertex_count + vertices;
    if (wanted > poses->vertex_room) {
        const size_t room = room_for(poses->vertex_room, wanted, sizeof *poses->vertices);
        MoTechGpuVertex *grown =
            room > 0 ? (MoTechGpuVertex *)realloc(poses->vertices, room * sizeof *grown) : nullptr;
        if (!grown) {
            return false;
        }
        poses->vertices = grown;
        poses->vertex_room = room;
    }
    return true;
}

/** Poses a vertex by its bone and lights it. */
static void skin_vertex(const MoTechGpuSkin *skin, const MoTechGpuSkinVertex *bound,
                        MoTechGpuVertex *v) {
    const MoTechGpuBone *bone = &skin->bones[bound->bone];
    const float *normal = bound->normal;
    float light[MOTECH_GPU_SKIN_AXES] = {0.0f};
    for (size_t i = 0; i < MOTECH_GPU_SKIN_LIGHTS; i++) {
        const float *to = bone->directions[i];
        float faced = fmaxf(0.0f, to[0] * normal[0] + to[1] * normal[1] + to[2] * normal[2]);
        for (size_t k = 0; k < MOTECH_GPU_SKIN_AXES; k++) {
            light[k] += faced * skin->light_colors[i][k];
        }
    }
    motech_gpu_move_vertex(bone->to_model, v);
    v->r = fminf(v->r * (light[0] + skin->ambient[0]), skin->most);
    v->g = fminf(v->g * (light[1] + skin->ambient[1]), skin->most);
    v->b = fminf(v->b * (light[2] + skin->ambient[2]), skin->most);
    v->a = fminf(v->a, skin->most);
}

/** The range that an earlier draw posed under a skin, or nullptr. */
static const MoTechGpuPosed *find_range(const MoTechGpuPoses *poses, size_t skin,
                                        const MoTechGpuDraw *draw) {
    const uint32_t mesh = draw->pipeline.placement->mesh;
    for (size_t at = poses->heads[skin]; at != 0; at = poses->ranges[at - 1].next) {
        const MoTechGpuPosed *range = &poses->ranges[at - 1];
        bool placed = range->mesh == mesh && range->first == draw->first_vertex;
        if (placed && range->count == draw->vertex_count) {
            return range;
        }
    }
    return nullptr;
}

const MoTechGpuVertex *motech_gpu_pose(MoTechGpuPoses *poses, const MoTechGpuShared *shared,
                                       const MoTechGpuSurface *mesh, const MoTechGpuDraw *draw) {
    const MoTechGpuSkin *skin = draw->pipeline.placement->skin;
    const size_t row = motech_gpu_skin_row(shared, skin);
    const MoTechGpuPosed *found = find_range(poses, row, draw);
    if (found) {
        return poses->vertices + found->start;
    }
    MoTechGpuCorners *corners = &poses->corners;
    if (!reserve(poses, draw->vertex_count) || !motech_gpu_corners_begin(corners, mesh, draw)) {
        return nullptr;
    }
    MoTechGpuVertex *out = poses->vertices + poses->vertex_count;
    uint32_t posed = 0;
    for (size_t i = 0; i < draw->vertex_count; i++) {
        const uint32_t index = mesh->indices[draw->first_vertex + i];
        if (motech_gpu_corner_slot(corners, index) == posed) {
            out[posed] = mesh->vertices[index];
            skin_vertex(skin, &mesh->skin[index], &out[posed++]);
        }
    }
    poses->ranges[poses->range_count++] = (MoTechGpuPosed){.mesh = draw->pipeline.placement->mesh,
                                                           .first = draw->first_vertex,
                                                           .count = draw->vertex_count,
                                                           .start = poses->vertex_count,
                                                           .next = poses->heads[row]};
    poses->heads[row] = poses->range_count;
    poses->vertex_count += posed;
    return out;
}
