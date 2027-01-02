#ifndef MOTECH_GPU_POSE_H
#define MOTECH_GPU_POSE_H

#include "internal.h"

/*
 * The posed and lit vertices that the views of one list share on the software device. No title
 * includes this file.
 */

/** The rows and the columns of a matrix. */
enum { MOTECH_GPU_MATRIX_SIDE = 4 };

/** The posed vertices of one range of a mesh under one skin. */
typedef struct MoTechGpuPosed {
    uint32_t mesh, first, count; /* the range counts in the indices of the mesh */
    size_t start;                /* in the vertices of the poses, one for each of its corners */
    size_t next;                 /* another range under the same skin plus 1, or 0 */
} MoTechGpuPosed;

/** When a draw last reached a vertex of its mesh, and the place it got among the corners. */
typedef struct MoTechGpuSeen {
    uint32_t stamp, slot;
} MoTechGpuSeen;

/** The vertices that one draw reaches, each once, in the order in which its indices name them. */
typedef struct MoTechGpuCorners {
    MoTechGpuSeen *seen; /* of each vertex of a mesh */
    size_t seen_room;
    uint32_t stamp; /* of this draw */
    uint32_t count; /* the vertices so far */
    MoTechGpuVertex *placed;
    size_t placed_room;
} MoTechGpuCorners;

/** What the skins of one list have posed so far. */
typedef struct MoTechGpuPoses {
    size_t *heads; /* the first range of each skin plus 1, or 0 */
    size_t head_count, head_room;
    MoTechGpuPosed *ranges;
    size_t range_count, range_room;
    MoTechGpuVertex *vertices;
    size_t vertex_count, vertex_room;
    MoTechGpuCorners corners; /* of the draw at hand */
} MoTechGpuPoses;

/** Starts a draw that has reached no vertex. False without memory. */
bool motech_gpu_corners_begin(MoTechGpuCorners *corners, const MoTechGpuSurface *mesh,
                              const MoTechGpuDraw *draw);
/** The place of a vertex among the corners of a draw. A new one gets the next place. */
static inline uint32_t motech_gpu_corner_slot(MoTechGpuCorners *corners, uint32_t vertex) {
    MoTechGpuSeen *seen = &corners->seen[vertex];
    if (seen->stamp != corners->stamp) {
        *seen = (MoTechGpuSeen){corners->stamp, corners->count++};
    }
    return seen->slot;
}

/** Starts a list with this many skins and nothing posed. False without memory. */
bool motech_gpu_poses_begin(MoTechGpuPoses *poses, size_t skins);
/** Forgets what is posed, since a mesh changed. */
void motech_gpu_poses_forget(MoTechGpuPoses *poses);
/** Frees the memory. */
void motech_gpu_poses_clear(MoTechGpuPoses *poses);
/** The corners of a draw with a skin in their order, posed and lit. The first view does the work
 * and the others get the same vertices. They stay valid until the next call, and nullptr tells that
 * there is no memory. */
MOTECH_NULLABLE(const MoTechGpuVertex *)
motech_gpu_pose(MoTechGpuPoses *poses, const MoTechGpuShared *shared, const MoTechGpuSurface *mesh,
                const MoTechGpuDraw *draw);

/** Moves the place of a vertex by a matrix, in the order of sums of the shader. */
static inline void motech_gpu_move_vertex(const float *matrix, MoTechGpuVertex *v) {
    constexpr size_t side = MOTECH_GPU_MATRIX_SIDE;
    const float place[MOTECH_GPU_MATRIX_SIDE] = {v->x, v->y, v->z, v->w};
    float moved[MOTECH_GPU_MATRIX_SIDE];
    for (size_t row = 0; row < side; row++) {
        moved[row] = matrix[row] * place[0];
        for (size_t column = 1; column < side; column++) {
            moved[row] += matrix[column * side + row] * place[column];
        }
    }
    v->x = moved[0];
    v->y = moved[1];
    v->z = moved[2];
    v->w = moved[side - 1];
}

#endif
