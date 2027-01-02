#include "gl_skin.h"

#include <string.h>

#include "motech/profiler.h"

/**
 * @module The skins of the GL device: the block that poses and lights a draw, and the vertices that
 * a mesh binds to its bones. A draw without a skin MUST make no call here.
 */

/** The slots of the skin vertices, after those of the vertices. */
constexpr uint32_t SLOT_NORMAL = 5;
constexpr uint32_t SLOT_BONE = 6;

void motech_gl_skin_block(const MoTechGpuSkin *skin, MoTechGlSkinBlock *out) {
    constexpr size_t rgb = sizeof skin->ambient;
    *out = (MoTechGlSkinBlock){.ambient = {0.0f, 0.0f, 0.0f, skin->most}};
    memcpy(out->ambient, skin->ambient, rgb);
    for (size_t i = 0; i < MOTECH_GPU_SKIN_LIGHTS; i++) {
        memcpy(out->light_colors[i], skin->light_colors[i], rgb);
    }
    for (size_t i = 0; i < skin->bone_count; i++) {
        const MoTechGpuBone *bone = &skin->bones[i];
        memcpy(out->to_model[i], bone->to_model, sizeof bone->to_model);
        for (size_t k = 0; k < MOTECH_GPU_SKIN_LIGHTS; k++) {
            memcpy(out->directions[i][k], bone->directions[k], rgb);
        }
    }
}

void motech_gl_skin_vertices(const MoTechGlFns *fns, MoTechGpuSurface *mesh,
                             const MoTechGpuMeshCommand *c) {
    constexpr size_t vertex = sizeof(MoTechGpuSkinVertex);
    fns->gen_buffers(1, &mesh->gl_skin);
    fns->bind_buffer(GLV_ARRAY_BUFFER, mesh->gl_skin);
    fns->buffer_data(GLV_ARRAY_BUFFER, (ptrdiff_t)(c->vertex_count * vertex), c->skin,
                     GLV_STATIC_DRAW);
    fns->enable_vertex_attrib_array(SLOT_NORMAL);
    fns->vertex_attrib_pointer(SLOT_NORMAL, MOTECH_GPU_SKIN_AXES, GLV_FLOAT, 0, (int32_t)vertex,
                               (const void *)(uintptr_t)offsetof(MoTechGpuSkinVertex, normal));
    /* the driver turns the whole number into the same float, which is exact for so small a one */
    fns->enable_vertex_attrib_array(SLOT_BONE);
    fns->vertex_attrib_pointer(SLOT_BONE, 1, GLV_UNSIGNED_INT, 0, (int32_t)vertex,
                               (const void *)(uintptr_t)offsetof(MoTechGpuSkinVertex, bone));
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTEX_BYTES, c->vertex_count * vertex);
}
