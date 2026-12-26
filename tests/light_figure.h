#ifndef MOTECH_TEST_LIGHT_FIGURE_H
#define MOTECH_TEST_LIGHT_FIGURE_H

#include <math.h>
#include <string.h>

#include "motech/scene.h"

/* Meshes for the light tests, built in memory: boxes and round shapes with true normals. */

enum { FIGURE_VERTICES_MAX = 6000 };

/* True for two values with the same bits: a repeated call gives them and a refused one keeps them.
 */
static inline bool figure_same_bits(const void *a, const void *b, size_t bytes) {
    return memcmp(a, b, bytes) == 0;
}

/* A growing triangle list without indices. */
typedef struct FigureMesh {
    MoTechSceneVertex vertex[FIGURE_VERTICES_MAX];
    uint32_t count;
    bool full; /* a triangle did not fit */
} FigureMesh;

static inline void figure_triangle(FigureMesh *m, const MoTechVec3 p[3], const MoTechVec3 n[3]) {
    if (m->count + 3u > FIGURE_VERTICES_MAX) {
        m->full = true;
        return;
    }
    for (uint32_t i = 0; i < 3; i++) {
        m->vertex[m->count++] = (MoTechSceneVertex){p[i], n[i], 0, 0, {1, 1, 1, 1}};
    }
}

/* A box around `center`, wound to face outward. */
static inline void figure_box(FigureMesh *m, MoTechVec3 center, MoTechVec3 half) {
    for (uint32_t axis = 0; axis < 3; axis++) {
        for (uint32_t back = 0; back < 2; back++) {
            float sign = back != 0 ? -1.0f : 1.0f;
            float n[3] = {0, 0, 0};
            float u[3] = {0, 0, 0};
            float v[3] = {0, 0, 0};
            n[axis] = sign;
            u[(axis + 1u) % 3u] = 1.0f;
            v[(axis + 2u) % 3u] = sign;
            const MoTechVec3 normal = {n[0], n[1], n[2]};
            MoTechVec3 p[4];
            for (uint32_t k = 0; k < 4; k++) {
                float a = k == 1 || k == 2 ? 1.0f : -1.0f;
                float b = k >= 2 ? 1.0f : -1.0f;
                p[k] = (MoTechVec3){center.x + half.x * (n[0] + u[0] * a + v[0] * b),
                                    center.y + half.y * (n[1] + u[1] * a + v[1] * b),
                                    center.z + half.z * (n[2] + u[2] * a + v[2] * b)};
            }
            const MoTechVec3 normals[3] = {normal, normal, normal};
            const MoTechVec3 first[3] = {p[0], p[1], p[2]};
            const MoTechVec3 second[3] = {p[0], p[2], p[3]};
            figure_triangle(m, first, normals);
            figure_triangle(m, second, normals);
        }
    }
}

/* A round shape around `center` with a half size for each axis, wound to face outward. */
static inline void figure_ball(FigureMesh *m, MoTechVec3 center, MoTechVec3 half, uint32_t around) {
    uint32_t rows = around / 2u;
    for (uint32_t row = 0; row < rows; row++) {
        for (uint32_t col = 0; col < around; col++) {
            MoTechVec3 p[4];
            MoTechVec3 n[4];
            for (uint32_t k = 0; k < 4; k++) {
                float down =
                    3.14159265f * (float)(row + (k == 1 || k == 2 ? 1u : 0u)) / (float)rows;
                float turn = 6.28318531f * (float)(col + (k >= 2 ? 1u : 0u)) / (float)around;
                MoTechVec3 d = {sinf(down) * sinf(turn), cosf(down), sinf(down) * cosf(turn)};
                p[k] = (MoTechVec3){center.x + d.x * half.x, center.y + d.y * half.y,
                                    center.z + d.z * half.z};
                n[k] =
                    motech_vec3_normalize((MoTechVec3){d.x / half.x, d.y / half.y, d.z / half.z});
            }
            const MoTechVec3 p0[3] = {p[0], p[1], p[2]};
            const MoTechVec3 n0[3] = {n[0], n[1], n[2]};
            const MoTechVec3 p1[3] = {p[0], p[2], p[3]};
            const MoTechVec3 n1[3] = {n[0], n[2], n[3]};
            if (row + 1u < rows) {
                figure_triangle(m, p0, n0);
            }
            if (row > 0) {
                figure_triangle(m, p1, n1);
            }
        }
    }
}

/* A palette for each style. It is test data and no level of a game has it. */
static inline MoTechLevelLight figure_level(MoTechLightStyleId id) {
    static const MoTechLevelLight looks[MOTECH_LIGHT_STYLE_COUNT] = {
        [MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL] = {.sky = {0.08f, 0.1f, 0.14f},
                                                  .ground = {0.05f, 0.045f, 0.035f},
                                                  .shadow_tint = {0.01f, 0.02f, 0.05f},
                                                  .rim = {0.35f, 0.4f, 0.5f},
                                                  .rim_direction = {-0.4f, -0.3f, 1.0f},
                                                  .exposure = 0.88f,
                                                  .ceiling = 1.0f},
        [MOTECH_LIGHT_STYLE_AUTHENTIC_DARK] = {.sky = {0.05f, 0.07f, 0.06f},
                                               .ground = {0.03f, 0.04f, 0.03f},
                                               .shadow_tint = {0.0f, 0.02f, 0.01f},
                                               .rim = {0.24f, 0.36f, 0.5f},
                                               .rim_direction = {-0.4f, -0.3f, 1.0f},
                                               .exposure = 0.5f,
                                               .ceiling = 0.75f},
        [MOTECH_LIGHT_STYLE_HIGH_CONTRAST] = {.sky = {0.05f, 0.06f, 0.14f},
                                              .ground = {0.05f, 0.02f, 0.07f},
                                              .shadow_tint = {0.03f, 0.01f, 0.1f},
                                              .rim = {0.45f, 0.35f, 1.0f},
                                              .rim_direction = {-0.4f, -0.3f, 1.0f},
                                              .exposure = 0.56f,
                                              .ceiling = 0.95f},
        [MOTECH_LIGHT_STYLE_WARM_TORCHLIGHT] = {.sky = {0.03f, 0.05f, 0.1f},
                                                .ground = {0.09f, 0.05f, 0.04f},
                                                .shadow_tint = {0.0f, 0.03f, 0.1f},
                                                .rim = {0.9f, 0.45f, 0.15f},
                                                .rim_direction = {-0.4f, -0.3f, 1.0f},
                                                .exposure = 0.7f,
                                                .ceiling = 0.9f},
    };
    MoTechLevelLight level = looks[id];
    if (!motech_light_style_get(id, &level.style)) {
        level.exposure = 0.0f; /* no valid level */
    }
    return level;
}

static inline MoTechSceneMesh figure_mesh(const FigureMesh *m, MoTechMaterial material) {
    return (MoTechSceneMesh){.vertices = m->vertex, .vertex_count = m->count, .material = material};
}

#endif
