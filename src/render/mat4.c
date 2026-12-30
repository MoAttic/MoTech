#include "motech/mat4.h"

#include <math.h>
#include <stddef.h>

#include "scene_const.h"

MoTechMat4 motech_mat4_identity(void) {
    return (MoTechMat4){{[CELL_XX] = 1.0f, [CELL_YY] = 1.0f, [CELL_ZZ] = 1.0f, [CELL_WT] = 1.0f}};
}

MoTechMat4 motech_mat4_translation(MoTechVec3 offset) {
    MoTechMat4 r = motech_mat4_identity();
    r.m[CELL_XT] = offset.x;
    r.m[CELL_YT] = offset.y;
    r.m[CELL_ZT] = offset.z;
    return r;
}

MoTechMat4 motech_mat4_scaling(MoTechVec3 factors) {
    return (MoTechMat4){
        {[CELL_XX] = factors.x, [CELL_YY] = factors.y, [CELL_ZZ] = factors.z, [CELL_WT] = 1.0f}};
}

MoTechMat4 motech_mat4_rotation_y(float radians) {
    float c = cosf(radians);
    float s = sinf(radians);
    MoTechMat4 r = motech_mat4_scaling((MoTechVec3){c, 1.0f, c});
    r.m[CELL_ZX] = -s;
    r.m[CELL_XZ] = s;
    return r;
}

MoTechMat4 motech_mat4_mul(const MoTechMat4 *a, const MoTechMat4 *b) {
    MoTechMat4 r = {{0}};
    for (size_t col = 0; col < MAT4_SIDE_CELLS; col++) {
        for (size_t row = 0; row < MAT4_SIDE_CELLS; row++) {
            float sum = 0.0f;
            for (size_t k = 0; k < MAT4_SIDE_CELLS; k++) {
                sum += a->m[k * MAT4_SIDE_CELLS + row] * b->m[col * MAT4_SIDE_CELLS + k];
            }
            r.m[col * MAT4_SIDE_CELLS + row] = sum;
        }
    }
    return r;
}

MoTechVec3 motech_mat4_point(const MoTechMat4 *m, MoTechVec3 p) {
    const float *c = m->m;
    return (MoTechVec3){c[CELL_XX] * p.x + c[CELL_XY] * p.y + c[CELL_XZ] * p.z + c[CELL_XT],
                        c[CELL_YX] * p.x + c[CELL_YY] * p.y + c[CELL_YZ] * p.z + c[CELL_YT],
                        c[CELL_ZX] * p.x + c[CELL_ZY] * p.y + c[CELL_ZZ] * p.z + c[CELL_ZT]};
}

MoTechVec3 motech_mat4_direction(const MoTechMat4 *m, MoTechVec3 d) {
    const float *c = m->m;
    return (MoTechVec3){c[CELL_XX] * d.x + c[CELL_XY] * d.y + c[CELL_XZ] * d.z,
                        c[CELL_YX] * d.x + c[CELL_YY] * d.y + c[CELL_YZ] * d.z,
                        c[CELL_ZX] * d.x + c[CELL_ZY] * d.y + c[CELL_ZZ] * d.z};
}
