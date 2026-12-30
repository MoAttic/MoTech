/* The rules of a light scene and a light bake, their lookup and the choice of lights. */
#include "motech/light_scene.h"

#include <math.h>
#include <string.h>

/* A unit normal may differ this much in its squared length, as a float cross product does. */
static const float kNormalSlack = 1e-3f;
static const uint32_t kKnownSurfaceFlags =
    MOTECH_SURFACE_CAST_SHADOW | MOTECH_SURFACE_RECEIVE_SHADOW | MOTECH_SURFACE_DOUBLE_SIDED |
    MOTECH_SURFACE_RT_REFLECT | MOTECH_SURFACE_RT_REFRACT | MOTECH_SURFACE_RT_EXCLUDE |
    MOTECH_SURFACE_UNLIT | MOTECH_SURFACE_RIM;

/** The sizes of triangles, texel blocks and texels. */
enum : uint32_t {
    TRIANGLE = 3,
    BLOCK_SIDE = 4,
    BLOCK_BYTES = 16,
    RGBM_TEXEL = 4,
    HALF_TEXEL = 8,
    HALF_BYTES = 2,
    BYTE_BITS = 8
};
/** A half float is negative with its top bit and infinite or no number with all exponent bits. */
enum : uint32_t { HALF_SIGN = 0x8000u, HALF_EXPONENT = 0x7c00u };

static const uint64_t kFnvOffset = 0xcbf29ce484222325u;
static const uint64_t kFnvPrime = 0x100000001b3u;

uint32_t motech_light_image_bytes(uint32_t encoding, uint32_t width, uint32_t height) {
    bool sized = width > 0 && height > 0;
    bool bounded = width <= MOTECH_LIGHT_BAKE_MAX_SIDE && height <= MOTECH_LIGHT_BAKE_MAX_SIDE;
    if (!sized || !bounded) {
        return 0;
    }
    if (encoding == MOTECH_LIGHT_ENCODING_RGBM8) {
        return width * height * RGBM_TEXEL;
    }
    if (encoding == MOTECH_LIGHT_ENCODING_RGBA16F) {
        return width * height * HALF_TEXEL;
    }
    bool whole_blocks = width % BLOCK_SIDE == 0 && height % BLOCK_SIDE == 0;
    if (encoding == MOTECH_LIGHT_ENCODING_BC6H && whole_blocks) {
        return width / BLOCK_SIDE * (height / BLOCK_SIDE) * BLOCK_BYTES;
    }
    return 0;
}

/** Orders two keys of room and surface, as a comparison does. */
static int key_order(uint32_t room, uint32_t surface, uint32_t other_room, uint32_t other) {
    if (room != other_room) {
        return room < other_room ? -1 : 1;
    }
    if (surface != other) {
        return surface < other ? -1 : 1;
    }
    return 0;
}

/** Tells whether every component is a finite number. */
static bool vec_finite(MoTechVec3 v) {
    bool xy = isfinite(v.x) && isfinite(v.y);
    return xy && isfinite(v.z);
}

/** Tells whether a value lies from 0 to 1, which no NaN does. */
static bool unit_range(float value) {
    return value >= 0.0f && value <= 1.0f;
}

/** Checks the place, the unit normal, the uv1 and the uv2 of a vertex. */
static bool vertex_valid(const MoTechLightVertex *v) {
    bool placed = vec_finite(v->position) && vec_finite(v->normal);
    bool mapped = unit_range(v->uv2[0]) && unit_range(v->uv2[1]);
    bool textured = isfinite(v->uv1[0]) && isfinite(v->uv1[1]);
    bool unit = fabsf(motech_vec3_dot(v->normal, v->normal) - 1.0f) <= kNormalSlack;
    bool shaped = placed && unit;
    bool charted = textured && mapped;
    return shaped && charted;
}

/** Checks the counts and arrays of a surface before anything indexes them. */
static bool surface_counts_valid(const MoTechLightSurface *s) {
    bool enough = s->vertex_count >= TRIANGLE && s->index_count > 0;
    bool bounded = s->vertex_count <= MOTECH_LIGHT_SCENE_MAX_VERTICES &&
                   s->index_count <= MOTECH_LIGHT_SCENE_MAX_INDICES;
    bool arrays = s->vertices != nullptr && s->indices != nullptr;
    bool whole = s->index_count % TRIANGLE == 0;
    bool counts = enough && bounded;
    return counts && arrays && whole;
}

/** Checks the flags, the vertices and the indices of one surface. */
static bool surface_valid(const MoTechLightSurface *s) {
    if (!surface_counts_valid(s) || (s->flags & ~kKnownSurfaceFlags) != 0) {
        return false;
    }
    for (uint32_t i = 0; i < s->vertex_count; i++) {
        if (!vertex_valid(&s->vertices[i])) {
            return false;
        }
    }
    for (uint32_t i = 0; i < s->index_count; i++) {
        if (s->indices[i] >= s->vertex_count) {
            return false;
        }
    }
    return true;
}

/** Checks every surface and the rising order of their keys. */
static bool surfaces_valid(const MoTechLightScene *scene) {
    for (uint32_t i = 0; i < scene->surface_count; i++) {
        const MoTechLightSurface *s = &scene->surfaces[i];
        const MoTechLightSurface *last = i > 0 ? &scene->surfaces[i - 1] : nullptr;
        bool rising =
            last == nullptr || key_order(last->room, last->surface, s->room, s->surface) < 0;
        if (!rising || !surface_valid(s)) {
            return false;
        }
    }
    return true;
}

/**
 * Tells whether the shape members are finite. motech_light_valid reads only those of the type, and
 * a file holds them all.
 */
static bool shape_finite(const MoTechLight *l) {
    const MoTechAttenuation *a = &l->attenuation;
    float shape[] = {a->constant,   a->linear,     a->quadratic,   a->range,        l->inner_cone,
                     l->outer_cone, l->half_width, l->half_height, l->source_radius};
    for (size_t i = 0; i < sizeof shape / sizeof shape[0]; i++) {
        if (!isfinite(shape[i])) {
            return false;
        }
    }
    return true;
}

/** Checks the group and the light of every entry. */
static bool lights_valid(const MoTechLightScene *scene) {
    for (uint32_t i = 0; i < scene->light_count; i++) {
        const MoTechLightSceneLight *l = &scene->lights[i];
        bool grouped = l->group <= MOTECH_LIGHT_SCENE_MAX_GROUP;
        if (!grouped || !motech_light_valid(&l->light) || !shape_finite(&l->light)) {
            return false;
        }
    }
    return true;
}

/** Tells whether a count is within its limit and has its array. */
static bool counted(uint32_t count, uint32_t max, const void *array) {
    if (count > max) {
        return false;
    }
    return count == 0 || array != nullptr;
}

bool motech_light_scene_valid(const MoTechLightScene *scene) {
    if (scene == nullptr) {
        return false;
    }
    bool surfaces = counted(scene->surface_count, MOTECH_LIGHT_SCENE_MAX_SURFACES, scene->surfaces);
    bool lights = counted(scene->light_count, MOTECH_LIGHT_SCENE_MAX_LIGHTS, scene->lights);
    bool sized = surfaces && lights;
    return sized && surfaces_valid(scene) && lights_valid(scene);
}

/** Refuses a half float that is negative, infinite or no number. */
static bool halves_valid(const MoTechLightImage *image) {
    for (uint32_t i = 0; i + 1 < image->byte_count; i += HALF_BYTES) {
        uint32_t half = image->bytes[i] | (uint32_t)image->bytes[i + 1] << BYTE_BITS;
        bool negative = (half & HALF_SIGN) != 0;
        if (negative || (half & HALF_EXPONENT) == HALF_EXPONENT) {
            return false;
        }
    }
    return true;
}

/** Checks that only RGBM8 carries a range. */
static bool range_valid(const MoTechLightImage *image) {
    if (image->encoding != MOTECH_LIGHT_ENCODING_RGBM8) {
        return image->range == 0.0f;
    }
    return image->range > 0.0f && image->range <= (float)MOTECH_LIGHT_BAKE_MAX_RANGE;
}

/** Checks the size, the range and the texels of one image. */
static bool image_valid(const MoTechLightImage *image) {
    uint32_t bytes = motech_light_image_bytes(image->encoding, image->width, image->height);
    bool sized = bytes != 0 && image->byte_count == bytes;
    if (!sized || image->bytes == nullptr || !range_valid(image)) {
        return false;
    }
    return image->encoding != MOTECH_LIGHT_ENCODING_RGBA16F || halves_valid(image);
}

/** Tells whether the rectangle has a texel and stays inside the image. */
static bool rect_fits(const MoTechLightBinding *b, const MoTechLightImage *image) {
    bool sized = b->width > 0 && b->height > 0;
    bool wide = b->x < image->width && b->width <= image->width - b->x;
    bool tall = b->y < image->height && b->height <= image->height - b->y;
    return sized && wide && tall;
}

/** Checks the rising order of the bindings and where each one lies. */
static bool bindings_valid(const MoTechLightBake *bake) {
    for (uint32_t i = 0; i < bake->binding_count; i++) {
        const MoTechLightBinding *b = &bake->bindings[i];
        const MoTechLightBinding *last = i > 0 ? &bake->bindings[i - 1] : nullptr;
        bool rising =
            last == nullptr || key_order(last->room, last->surface, b->room, b->surface) < 0;
        bool placed = b->image < bake->image_count && rect_fits(b, &bake->images[b->image]);
        if (!rising || !placed) {
            return false;
        }
    }
    return true;
}

bool motech_light_bake_valid(const MoTechLightBake *bake) {
    if (bake == nullptr) {
        return false;
    }
    bool images = counted(bake->image_count, MOTECH_LIGHT_BAKE_MAX_IMAGES, bake->images);
    bool bindings = counted(bake->binding_count, MOTECH_LIGHT_SCENE_MAX_SURFACES, bake->bindings);
    if (!images || !bindings) {
        return false;
    }
    for (uint32_t i = 0; i < bake->image_count; i++) {
        if (!image_valid(&bake->images[i])) {
            return false;
        }
    }
    return bindings_valid(bake);
}

/** Adds the four bytes of a word to an FNV-1a digest, low byte first. */
static uint64_t fnv_word(uint64_t digest, uint32_t word) {
    for (uint32_t i = 0; i < sizeof word; i++) {
        digest = (digest ^ (uint8_t)(word >> (i * BYTE_BITS))) * kFnvPrime;
    }
    return digest;
}

/** Returns the bit pattern of a float for the digest. */
static uint32_t float_bits(float value) {
    uint32_t bits;
    static_assert(sizeof bits == sizeof value);
    memcpy(&bits, &value, sizeof bits);
    return bits;
}

uint64_t motech_light_surface_layout(const MoTechLightSurface *surface) {
    uint64_t digest = fnv_word(fnv_word(kFnvOffset, surface->vertex_count), surface->index_count);
    for (uint32_t i = 0; i < surface->index_count; i++) {
        digest = fnv_word(digest, surface->indices[i]);
    }
    for (uint32_t i = 0; i < surface->vertex_count; i++) {
        digest = fnv_word(digest, float_bits(surface->vertices[i].uv2[0]));
        digest = fnv_word(digest, float_bits(surface->vertices[i].uv2[1]));
    }
    return digest;
}

const MoTechLightBinding *motech_light_bake_find(const MoTechLightBake *bake, uint32_t room,
                                                 uint32_t surface) {
    uint32_t low = 0;
    uint32_t high = bake->binding_count;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        const MoTechLightBinding *b = &bake->bindings[middle];
        int order = key_order(b->room, b->surface, room, surface);
        if (order == 0) {
            return b;
        }
        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return nullptr;
}

int motech_light_bake_binds(const MoTechLightBake *bake, const MoTechLightScene *scene) {
    if (!motech_light_bake_valid(bake) || !motech_light_scene_valid(scene)) {
        return MOTECH_ERR_INVALID;
    }
    if (bake->light_signature != motech_light_scene_light_signature(scene)) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t found = 0;
    for (uint32_t i = 0; i < scene->surface_count; i++) {
        const MoTechLightSurface *s = &scene->surfaces[i];
        const MoTechLightBinding *b = motech_light_bake_find(bake, s->room, s->surface);
        if (b == nullptr) {
            if ((s->flags & MOTECH_SURFACE_UNLIT) == 0) {
                return MOTECH_ERR_NOT_FOUND;
            }
            continue;
        }
        if (b->layout != motech_light_surface_layout(s)) {
            return MOTECH_ERR_FORMAT;
        }
        found++;
    }
    /* Each surface has its own key, so a binding left over names no surface. */
    return found == bake->binding_count ? MOTECH_OK : MOTECH_ERR_NOT_FOUND;
}

bool motech_light_binding_uv(const MoTechLightBinding *binding, const MoTechLightImage *image,
                             const float uv2[2], float out[2]) {
    if (!rect_fits(binding, image)) {
        return false;
    }
    float u = ((float)binding->x + uv2[0] * (float)binding->width) / (float)image->width;
    float v = ((float)binding->y + uv2[1] * (float)binding->height) / (float)image->height;
    out[0] = u;
    out[1] = v;
    return true;
}

/** Which lights of a scene a call lists. */
typedef enum LightPick : uint32_t {
    PICK_NONE = 0,
    PICK_BAKED,
    PICK_LIVE,
    PICK_ALL,
    PICK_GROUP
} LightPick;

/** Tells whether a list of this kind takes the light. */
static bool picks(LightPick pick, uint32_t group, const MoTechLightSceneLight *l) {
    bool effect = (l->light.flags & MOTECH_LIGHT_EFFECT) != 0;
    bool off = (l->light.flags & MOTECH_LIGHT_DISABLED) != 0;
    switch (pick) {
    case PICK_BAKED: {
        bool fixed = l->group == 0;
        return fixed && !effect && !off;
    }
    case PICK_LIVE:
        return l->group != 0 || effect;
    case PICK_ALL:
        return true;
    case PICK_GROUP:
        return l->group == group;
    case PICK_NONE:
        break;
    }
    return false;
}

/** Adds every member of a light to the digest, the floats by their bits. */
static uint64_t fnv_light(uint64_t digest, const MoTechLight *l) {
    const MoTechAttenuation *a = &l->attenuation;
    const float members[] = {l->position.x,  l->position.y,   l->position.z, l->direction.x,
                             l->direction.y, l->direction.z,  l->color.x,    l->color.y,
                             l->color.z,     l->intensity,    a->constant,   a->linear,
                             a->quadratic,   a->range,        l->inner_cone, l->outer_cone,
                             l->right.x,     l->right.y,      l->right.z,    l->half_width,
                             l->half_height, l->source_radius};
    digest = fnv_word(fnv_word(digest, (uint32_t)l->type), l->flags);
    for (size_t i = 0; i < sizeof members / sizeof members[0]; i++) {
        digest = fnv_word(digest, float_bits(members[i]));
    }
    return digest;
}

uint64_t motech_light_scene_light_signature(const MoTechLightScene *scene) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < scene->light_count; i++) {
        count += picks(PICK_BAKED, 0, &scene->lights[i]) ? 1u : 0u;
    }
    uint64_t digest = fnv_word(kFnvOffset, count);
    for (uint32_t i = 0; i < scene->light_count; i++) {
        if (picks(PICK_BAKED, 0, &scene->lights[i])) {
            digest = fnv_light(digest, &scene->lights[i].light);
        }
    }
    return digest;
}

/** Counts first, so a list that is too small is not touched. */
static int list_lights(const MoTechLightScene *scene, LightPick pick, uint32_t group,
                       MoTechLightList *out) {
    if (out == nullptr || !motech_light_scene_valid(scene)) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t count = 0;
    for (uint32_t i = 0; i < scene->light_count; i++) {
        count += picks(pick, group, &scene->lights[i]) ? 1u : 0u;
    }
    if (count > out->capacity) {
        return MOTECH_ERR_FULL;
    }
    if (count > 0 && out->lights == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t next = 0;
    for (uint32_t i = 0; i < scene->light_count; i++) {
        if (picks(pick, group, &scene->lights[i])) {
            out->lights[next++] = scene->lights[i].light;
        }
    }
    out->count = count;
    return MOTECH_OK;
}

int motech_light_scene_baked_lights(const MoTechLightScene *scene, MoTechLightList *out) {
    return list_lights(scene, PICK_BAKED, 0, out);
}

int motech_light_scene_live_lights(const MoTechLightScene *scene, MoTechLightBackend backend,
                                   MoTechLightList *out) {
    switch (backend) {
    case MOTECH_LIGHT_BACKEND_AUTHENTIC:
        return list_lights(scene, PICK_NONE, 0, out);
    case MOTECH_LIGHT_BACKEND_BAKED:
        return list_lights(scene, PICK_LIVE, 0, out);
    case MOTECH_LIGHT_BACKEND_TRACED:
        return list_lights(scene, PICK_ALL, 0, out);
    }
    return MOTECH_ERR_INVALID;
}

int motech_light_scene_group_lights(const MoTechLightScene *scene, uint32_t group,
                                    MoTechLightList *out) {
    return list_lights(scene, PICK_GROUP, group, out);
}
