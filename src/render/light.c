#include "motech/scene.h"

#include <math.h>

#include "scene_const.h"
#include "scene_math.h"

/* Lights and the physically based shading of one point. */

MoTechAttenuation motech_attenuation_inverse_square(float range) {
    return (MoTechAttenuation){0.0f, 0.0f, 1.0f, range};
}

/** True when the falloff is finite, not negative and not zero in every term. */
static bool attenuation_valid(const MoTechAttenuation *a) {
    bool finite = isfinite(a->constant) && isfinite(a->linear) && isfinite(a->quadratic);
    bool signs = a->constant >= 0.0f && a->linear >= 0.0f && a->quadratic >= 0.0f;
    bool ranged = isfinite(a->range) && a->range >= 0.0f;
    bool usable = finite && signs && ranged;
    return usable && (a->constant + a->linear + a->quadratic) > 0.0f;
}

/** The up axis of a rectangle light, perpendicular to both the normal and its right axis. */
static MoTechVec3 area_up(const MoTechLight *l, MoTechVec3 normal, MoTechVec3 *right) {
    MoTechVec3 r =
        motech_vec3_sub(l->right, motech_vec3_scale(normal, motech_vec3_dot(l->right, normal)));
    *right = motech_vec3_normalize(r);
    return motech_vec3_cross(normal, *right);
}

/** True when the type is known and the values that every light reads are in range. */
static bool light_values_valid(const MoTechLight *l) {
    if (!l || (int)l->type < MOTECH_LIGHT_DIRECTIONAL || (int)l->type > MOTECH_LIGHT_AREA) {
        return false;
    }
    bool colored = nonneg3(l->color) && isfinite(l->intensity) && l->intensity >= 0.0f;
    bool placed = finite3(l->position) && finite3(l->direction) && finite3(l->right);
    bool sized = isfinite(l->source_radius) && l->source_radius >= 0.0f;
    bool scaled = colored && placed && finite3(motech_vec3_scale(l->color, l->intensity));
    return scaled && sized;
}

/** True when the cone or the rectangle around a unit axis has a usable shape. */
static bool light_shape_valid(const MoTechLight *l, MoTechVec3 axis) {
    if (l->type == MOTECH_LIGHT_SPOT) {
        bool finite = isfinite(l->inner_cone) && isfinite(l->outer_cone);
        bool nested = l->inner_cone >= 0.0f && l->inner_cone <= l->outer_cone;
        return finite && nested && l->outer_cone <= PI_F * 0.5f;
    }
    MoTechVec3 r;
    (void)area_up(l, axis, &r);
    /* along the normal, what is left of `right` is rounding noise that still normalizes */
    MoTechVec3 across = motech_vec3_cross(axis, motech_vec3_normalize(l->right));
    bool finite = isfinite(l->half_width) && isfinite(l->half_height);
    bool signs = l->half_width >= 0.0f && l->half_height >= 0.0f;
    bool flat = !(l->source_radius > 0.0f) && finite && signs;
    return flat && motech_vec3_length(across) > MIN_AXIS_SINE && motech_vec3_length(r) > 0.5f;
}

bool motech_light_valid(const MoTechLight *l) {
    if (!light_values_valid(l)) {
        return false;
    }
    if (l->type == MOTECH_LIGHT_DIRECTIONAL) {
        /* a direction too long to normalize would be valid but never light anything */
        return motech_vec3_length(l->direction) > MIN_DIRECTION_LENGTH_UNITS &&
               motech_vec3_length(motech_vec3_normalize(l->direction)) > 0.5f;
    }
    if (!attenuation_valid(&l->attenuation)) {
        return false;
    }
    if (l->type == MOTECH_LIGHT_POINT) {
        return true;
    }
    MoTechVec3 n = motech_vec3_normalize(l->direction);
    return motech_vec3_length(n) > 0.5f && light_shape_valid(l, n);
}

/** The share of the light of a source of this radius that is left at the distance d. */
static float attenuate(const MoTechAttenuation *a, float d, float radius) {
    float squares = d * d + radius * radius;
    float denom = maxf(a->constant + a->linear * d + a->quadratic * squares, MIN_ATTENUATION_DENOM);
    float att = 1.0f / denom;
    if (a->range > 0.0f) {
        if (d >= a->range) {
            return 0.0f;
        }
        float x = d / a->range;
        float x2 = x * x;
        float window = 1.0f - x2 * x2;
        att *= window * window;
    }
    return att;
}

/** Samples a light without a place, which reaches every point from one direction. */
static bool sample_directional(const MoTechLight *l, MoTechVec3 base, MoTechLightSample *out) {
    MoTechVec3 to = motech_vec3_scale(motech_vec3_normalize(l->direction), -1.0f);
    if (!(motech_vec3_length(to) > 0.5f)) {
        return false;
    }
    *out = (MoTechLightSample){to, FAR_DISTANCE, base};
    return true;
}

/** Finds the point of a rectangle light nearest to the point, false behind the emitting side. */
static bool area_source(const MoTechLight *l, MoTechVec3 point, MoTechVec3 axis,
                        MoTechVec3 *source) {
    MoTechVec3 right;
    MoTechVec3 up = area_up(l, axis, &right);
    MoTechVec3 rel = motech_vec3_sub(point, l->position);
    if (!(motech_vec3_dot(rel, axis) > 0.0f)) {
        return false;
    }
    float a = clampf(motech_vec3_dot(rel, right), -l->half_width, l->half_width);
    float b = clampf(motech_vec3_dot(rel, up), -l->half_height, l->half_height);
    *source = motech_vec3_add(
        l->position, motech_vec3_add(motech_vec3_scale(right, a), motech_vec3_scale(up, b)));
    return true;
}

/** The share a light sends at an angle whose cosine from its axis is emitted, 0 outside. */
static float emitted_share(const MoTechLight *l, float emitted) {
    if (l->type == MOTECH_LIGHT_AREA) {
        return clampf(emitted, 0.0f, 1.0f);
    }
    if (l->type != MOTECH_LIGHT_SPOT) {
        return 1.0f;
    }
    float outer = cosf(l->outer_cone);
    float inner = cosf(l->inner_cone);
    if (!(emitted > outer)) {
        return 0.0f;
    }
    float t = inner - outer > MIN_CONE_SPAN_COSINE
                  ? clampf((emitted - outer) / (inner - outer), 0.0f, 1.0f)
                  : 1.0f;
    return t * t * (SMOOTHSTEP_SLOPE_RATIO - 2.0f * t);
}

bool motech_light_sample(const MoTechLight *l, MoTechVec3 point, MoTechLightSample *out) {
    if (!l || !out || (l->flags & MOTECH_LIGHT_DISABLED) != 0) {
        return false;
    }
    MoTechVec3 base = motech_vec3_scale(l->color, l->intensity);
    if (l->type == MOTECH_LIGHT_DIRECTIONAL) {
        return sample_directional(l, base, out);
    }
    MoTechVec3 source = l->position;
    MoTechVec3 axis = motech_vec3_normalize(l->direction);
    if (l->type == MOTECH_LIGHT_AREA && !area_source(l, point, axis, &source)) {
        return false;
    }
    MoTechVec3 delta = motech_vec3_sub(source, point);
    float dist = motech_vec3_length(delta);
    if (!isfinite(dist) || !(dist > MIN_LIGHT_DISTANCE_UNITS)) {
        return false;
    }
    MoTechVec3 to = motech_vec3_scale(delta, 1.0f / dist);
    float share = emitted_share(l, -motech_vec3_dot(axis, to));
    float att = attenuate(&l->attenuation, dist, l->source_radius) * share;
    if (!(att > 0.0f)) {
        return false;
    }
    *out = (MoTechLightSample){to, dist, motech_vec3_scale(base, att)};
    return true;
}

/** One side of the Schlick geometry term. */
static float geometry_schlick(float x, float k) {
    return x / (x * (1.0f - k) + k);
}

MoTechVec3 motech_pbr_shade(const MoTechMaterial *m, MoTechVec3 n, MoTechVec3 v,
                            const MoTechLightSample *s) {
    MoTechVec3 zero = {0.0f, 0.0f, 0.0f};
    if (!m || !s) {
        return zero;
    }
    float ndl = motech_vec3_dot(n, s->to_light);
    if (!(ndl > 0.0f)) {
        return zero;
    }
    MoTechVec3 h = motech_vec3_normalize(motech_vec3_add(v, s->to_light));
    if (!(motech_vec3_length(h) > 0.5f)) {
        h = n;
    }
    float ndv = maxf(motech_vec3_dot(n, v), MIN_VIEW_COSINE);
    float ndh = maxf(motech_vec3_dot(n, h), 0.0f);
    float vdh = maxf(motech_vec3_dot(v, h), 0.0f);
    float rough = maxf(m->roughness, MIN_ROUGHNESS);
    float a = rough * rough;
    float a2 = a * a;
    float denom = ndh * ndh * (a2 - 1.0f) + 1.0f;
    float dist = a2 / (PI_F * denom * denom);
    float k = (rough + 1.0f) * (rough + 1.0f) * SCHLICK_K_RATIO;
    float geo = geometry_schlick(ndl, k) * geometry_schlick(ndv, k);
    float fw = 1.0f - vdh;
    float fw2 = fw * fw;
    float fresnel_weight = fw2 * fw2 * fw;
    float lin[RGB_CHANNELS];
    const float base[RGB_CHANNELS] = {m->base_color.x, m->base_color.y, m->base_color.z};
    const float rad[RGB_CHANNELS] = {s->radiance.x, s->radiance.y, s->radiance.z};
    for (size_t i = 0; i < RGB_CHANNELS; i++) {
        float f0 = DIELECTRIC_REFLECTANCE_RATIO * (1.0f - m->metallic) + base[i] * m->metallic;
        float f = f0 + (1.0f - f0) * fresnel_weight;
        float spec = dist * geo * f / (SPECULAR_DENOM_RATIO * ndv * ndl);
        float diffuse = (1.0f - f) * (1.0f - m->metallic) * base[i] / PI_F;
        lin[i] = maxf((diffuse + spec) * rad[i] * ndl, 0.0f);
    }
    return (MoTechVec3){lin[0], lin[1], lin[2]};
}
