#include "lighting.h"

#include <math.h>

/** A direction shorter than this carries no usable axis. A unit one is well above it. */
constexpr float USABLE_LENGTH = 0.5f;

/** What is left of a unit direction along the axis is shorter than this: it is only rounding. */
constexpr float PARALLEL_LENGTH = 1.0e-4f;

/** True when the vector is long enough to stand for a direction. */
static bool usable(MoTechVec3 v) {
    return motech_vec3_length(v) > USABLE_LENGTH;
}

/** Removes from the unit v what points along the unit axis and normalizes the rest, zero when
 * the two are parallel. */
static MoTechVec3 square_to(MoTechVec3 v, MoTechVec3 axis) {
    MoTechVec3 rest = motech_vec3_sub(v, motech_vec3_scale(axis, motech_vec3_dot(axis, v)));
    if (!(motech_vec3_length(rest) > PARALLEL_LENGTH)) {
        return motech_vec3(0.0f, 0.0f, 0.0f);
    }
    return motech_vec3_normalize(rest);
}

/** True when every baked value of one mesh is finite and not negative. */
static bool mesh_light_valid(const MoTechVec3 *light, uint32_t vertex_count) {
    for (uint32_t i = 0; light && i < vertex_count; i++) {
        MoTechVec3 v = light[i];
        if (!isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z)) {
            return false;
        }
        if (v.x < 0.0f || v.y < 0.0f || v.z < 0.0f) {
            return false;
        }
    }
    return true;
}

/** The power of two of the largest texture step, 0 when no step is a finite number above 0. */
static int step_exponent(float du1, float dv1, float du2, float dv2) {
    float largest = fmaxf(fmaxf(fabsf(du1), fabsf(dv1)), fmaxf(fabsf(du2), fabsf(dv2)));
    int exponent = 0;
    if (isfinite(largest) && largest > 0.0f) {
        (void)frexpf(largest, &exponent);
    }
    return exponent;
}

bool motech_lighting_reaches(uint32_t toggles, const MoTechLight *light) {
    uint32_t toggle = (light->flags & MOTECH_LIGHT_EFFECT) != 0 ? MOTECH_LIGHTING_EFFECT
                                                                : MOTECH_LIGHTING_DYNAMIC;
    return (toggles & toggle) != 0;
}

bool motech_lighting_bake_valid(const MoTechSceneBake *bake, const MoTechSceneGeometry *geometry) {
    bool lost = bake->mesh_count > 0 && !bake->mesh_light;
    if (bake->mesh_count != geometry->mesh_count || lost) {
        return false;
    }
    for (uint32_t i = 0; i < bake->mesh_count; i++) {
        if (!mesh_light_valid(bake->mesh_light[i], geometry->meshes[i].vertex_count)) {
            return false;
        }
    }
    return true;
}

MoTechTangentFrame motech_lighting_frame(const MoTechVec3 position[3],
                                         const MoTechSceneVertex *const vertex[3]) {
    MoTechVec3 e1 = motech_vec3_sub(position[1], position[0]);
    MoTechVec3 e2 = motech_vec3_sub(position[2], position[0]);
    float du1 = vertex[1]->u - vertex[0]->u, dv1 = vertex[1]->v - vertex[0]->v;
    float du2 = vertex[2]->u - vertex[0]->u, dv2 = vertex[2]->v - vertex[0]->v;
    /* only directions come out, so an exact rescale keeps tiny or huge steps in the float range */
    int exponent = step_exponent(du1, dv1, du2, dv2);
    du1 = ldexpf(du1, -exponent);
    dv1 = ldexpf(dv1, -exponent);
    du2 = ldexpf(du2, -exponent);
    dv2 = ldexpf(dv2, -exponent);
    float det = du1 * dv2 - du2 * dv1;
    if (!(det > 0.0f) && !(det < 0.0f)) {
        return (MoTechTangentFrame){{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
    }
    float sign = det > 0.0f ? 1.0f : -1.0f;
    MoTechVec3 along = motech_vec3_sub(motech_vec3_scale(e1, dv2), motech_vec3_scale(e2, dv1));
    MoTechVec3 top = motech_vec3_sub(motech_vec3_scale(e1, du2), motech_vec3_scale(e2, du1));
    return (MoTechTangentFrame){motech_vec3_normalize(motech_vec3_scale(along, sign)),
                                motech_vec3_normalize(motech_vec3_scale(top, sign))};
}

MoTechVec3 motech_lighting_bump(const MoTechTangentFrame *frame, MoTechVec3 normal,
                                MoTechVec3 map) {
    MoTechVec3 t = square_to(frame->tangent, normal);
    MoTechVec3 b = square_to(square_to(frame->bitangent, normal), t);
    if (!usable(t) || !usable(b)) {
        return normal;
    }
    MoTechVec3 across = motech_vec3_add(motech_vec3_scale(t, map.x), motech_vec3_scale(b, map.y));
    MoTechVec3 bumped =
        motech_vec3_normalize(motech_vec3_add(motech_vec3_scale(normal, map.z), across));
    return usable(bumped) ? bumped : normal;
}
