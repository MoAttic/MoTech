/* The one schema of each light file, which writes and reads both forms. */
#include "motech/light_scene.h"

#include <stdlib.h>
#include <string.h>

#include "codec.h"

static const char kSceneFamily[] = "motech.light-scene";
static const char kBakeFamily[] = "motech.light-bake";
static const char kSceneMagic[4] = {'M', 'T', 'L', 'S'};
static const char kBakeMagic[4] = {'M', 'T', 'L', 'B'};
static const char *const kEncodingNames[MOTECH_LIGHT_ENCODING_COUNT] = {"rgbm8", "rgba16f", "bc6h"};

/** The array lengths of the schema and the last place of an array of four. */
enum : uint32_t { VEC = 3, FALLOFF = 4, PAIR = 2, RECT = 4, FOURTH_INDEX = 3 };

/** Tells whether the cursor reads. */
static bool reading(const MoTechLightCodec *c) {
    return c->in != nullptr;
}

/** Passes a vector as three numbers. */
static void vec(MoTechLightCodec *c, const char *key, MoTechVec3 *v) {
    float parts[VEC] = {v->x, v->y, v->z};
    motech_light_codec_floats(c, key, parts, VEC);
    *v = motech_vec3(parts[0], parts[1], parts[2]);
}

/** Passes one vertex. */
static void vertex(MoTechLightCodec *c, MoTechLightVertex *v) {
    motech_light_codec_mark(c, '{');
    vec(c, "position", &v->position);
    vec(c, "normal", &v->normal);
    motech_light_codec_floats(c, "uv1", v->uv1, PAIR);
    motech_light_codec_floats(c, "uv2", v->uv2, PAIR);
    motech_light_codec_mark(c, '}');
}

/** Passes the vertex array of a surface. */
static void vertices(MoTechLightCodec *c, MoTechLightSurface *s) {
    MoTechLightVertex *kept =
        reading(c) ? motech_light_codec_alloc(c, s->vertex_count, sizeof *kept) : nullptr;
    motech_light_codec_key(c, "vertices");
    motech_light_codec_mark(c, '[');
    for (uint32_t i = 0; i < s->vertex_count && c->status == MOTECH_OK; i++) {
        MoTechLightVertex v = reading(c) ? (MoTechLightVertex){0} : s->vertices[i];
        motech_light_codec_item(c, i);
        vertex(c, &v);
        if (kept != nullptr) {
            kept[i] = v;
        }
    }
    motech_light_codec_mark(c, ']');
    if (reading(c)) {
        s->vertices = kept;
    }
}

/** Passes the index array of a surface. */
static void indices(MoTechLightCodec *c, MoTechLightSurface *s) {
    uint32_t *kept =
        reading(c) ? motech_light_codec_alloc(c, s->index_count, sizeof *kept) : nullptr;
    motech_light_codec_key(c, "indices");
    motech_light_codec_mark(c, '[');
    for (uint32_t i = 0; i < s->index_count && c->status == MOTECH_OK; i++) {
        uint32_t index = reading(c) ? 0 : s->indices[i];
        motech_light_codec_item(c, i);
        motech_light_codec_element(c, &index);
        if (kept != nullptr) {
            kept[i] = index;
        }
    }
    motech_light_codec_mark(c, ']');
    if (reading(c)) {
        s->indices = kept;
    }
}

/** Passes one surface with its counts before its arrays. */
static void surface(MoTechLightCodec *c, MoTechLightSurface *s) {
    motech_light_codec_mark(c, '{');
    motech_light_codec_u32(c, "room", &s->room);
    motech_light_codec_u32(c, "surface", &s->surface);
    motech_light_codec_u32(c, "material", &s->material);
    motech_light_codec_u32(c, "flags", &s->flags);
    motech_light_codec_count(c, "vertex_count", &s->vertex_count, MOTECH_LIGHT_SCENE_MAX_VERTICES);
    motech_light_codec_count(c, "index_count", &s->index_count, MOTECH_LIGHT_SCENE_MAX_INDICES);
    vertices(c, s);
    indices(c, s);
    motech_light_codec_mark(c, '}');
}

/** Passes the shape members of a light: falloff, cones and area. */
static void light_shape(MoTechLightCodec *c, MoTechLight *k) {
    MoTechAttenuation *a = &k->attenuation;
    float falloff[FALLOFF] = {a->constant, a->linear, a->quadratic, a->range};
    motech_light_codec_floats(c, "attenuation", falloff, FALLOFF);
    *a = (MoTechAttenuation){falloff[0], falloff[1], falloff[2], falloff[FOURTH_INDEX]};
    float cones[PAIR] = {k->inner_cone, k->outer_cone};
    motech_light_codec_floats(c, "cones", cones, PAIR);
    k->inner_cone = cones[0];
    k->outer_cone = cones[1];
    vec(c, "right", &k->right);
    float half[PAIR] = {k->half_width, k->half_height};
    motech_light_codec_floats(c, "half_size", half, PAIR);
    k->half_width = half[0];
    k->half_height = half[1];
    motech_light_codec_floats(c, "source_radius", &k->source_radius, 1);
}

/** Passes one light and its group. */
static void light(MoTechLightCodec *c, MoTechLightSceneLight *l) {
    MoTechLight *k = &l->light;
    uint32_t type = k->type;
    motech_light_codec_mark(c, '{');
    motech_light_codec_u32(c, "group", &l->group);
    motech_light_codec_u32(c, "type", &type);
    k->type = (MoTechLightType)type;
    motech_light_codec_u32(c, "flags", &k->flags);
    vec(c, "position", &k->position);
    vec(c, "direction", &k->direction);
    vec(c, "color", &k->color);
    motech_light_codec_floats(c, "intensity", &k->intensity, 1);
    light_shape(c, k);
    motech_light_codec_mark(c, '}');
}

/** Passes the count and the surfaces of a scene. */
static void surfaces(MoTechLightCodec *c, MoTechLightScene *scene) {
    motech_light_codec_count(c, "surface_count", &scene->surface_count,
                             MOTECH_LIGHT_SCENE_MAX_SURFACES);
    MoTechLightSurface *kept =
        reading(c) ? motech_light_codec_alloc(c, scene->surface_count, sizeof *kept) : nullptr;
    motech_light_codec_key(c, "surfaces");
    motech_light_codec_mark(c, '[');
    for (uint32_t i = 0; i < scene->surface_count && c->status == MOTECH_OK; i++) {
        MoTechLightSurface s = reading(c) ? (MoTechLightSurface){0} : scene->surfaces[i];
        motech_light_codec_item(c, i);
        surface(c, &s);
        if (kept != nullptr) {
            kept[i] = s;
        }
    }
    motech_light_codec_mark(c, ']');
    if (reading(c)) {
        scene->surfaces = kept;
    }
}

/** Passes the count and the lights of a scene. */
static void lights(MoTechLightCodec *c, MoTechLightScene *scene) {
    motech_light_codec_count(c, "light_count", &scene->light_count, MOTECH_LIGHT_SCENE_MAX_LIGHTS);
    MoTechLightSceneLight *kept =
        reading(c) ? motech_light_codec_alloc(c, scene->light_count, sizeof *kept) : nullptr;
    motech_light_codec_key(c, "lights");
    motech_light_codec_mark(c, '[');
    for (uint32_t i = 0; i < scene->light_count && c->status == MOTECH_OK; i++) {
        MoTechLightSceneLight l = reading(c) ? (MoTechLightSceneLight){0} : scene->lights[i];
        motech_light_codec_item(c, i);
        light(c, &l);
        if (kept != nullptr) {
            kept[i] = l;
        }
    }
    motech_light_codec_mark(c, ']');
    if (reading(c)) {
        scene->lights = kept;
    }
}

/** Passes one image. A read bounds the bytes by the sides before any memory is asked for. */
static void image(MoTechLightCodec *c, MoTechLightImage *i) {
    motech_light_codec_mark(c, '{');
    motech_light_codec_named(c, "encoding", &i->encoding, kEncodingNames,
                             MOTECH_LIGHT_ENCODING_COUNT);
    motech_light_codec_u32(c, "width", &i->width);
    motech_light_codec_u32(c, "height", &i->height);
    motech_light_codec_floats(c, "range", &i->range, 1);
    uint32_t wanted = motech_light_image_bytes(i->encoding, i->width, i->height);
    motech_light_codec_count(c, "byte_count", &i->byte_count, wanted);
    uint8_t *kept = reading(c) ? motech_light_codec_alloc(c, i->byte_count, 1) : nullptr;
    motech_light_codec_bytes(c, "bytes", i->bytes, kept, i->byte_count);
    if (reading(c)) {
        i->bytes = kept;
    }
    motech_light_codec_mark(c, '}');
}

/** Passes one binding. */
static void binding(MoTechLightCodec *c, MoTechLightBinding *b) {
    motech_light_codec_mark(c, '{');
    motech_light_codec_u32(c, "room", &b->room);
    motech_light_codec_u32(c, "surface", &b->surface);
    motech_light_codec_u32(c, "image", &b->image);
    uint32_t rect[RECT] = {b->x, b->y, b->width, b->height};
    motech_light_codec_u32s(c, "rect", rect, RECT);
    b->x = rect[0];
    b->y = rect[1];
    b->width = rect[2];
    b->height = rect[FOURTH_INDEX];
    motech_light_codec_u64(c, "layout", &b->layout);
    motech_light_codec_mark(c, '}');
}

/** Passes the count and the images of a bake. */
static void images(MoTechLightCodec *c, MoTechLightBake *bake) {
    motech_light_codec_count(c, "image_count", &bake->image_count, MOTECH_LIGHT_BAKE_MAX_IMAGES);
    MoTechLightImage *kept =
        reading(c) ? motech_light_codec_alloc(c, bake->image_count, sizeof *kept) : nullptr;
    motech_light_codec_key(c, "images");
    motech_light_codec_mark(c, '[');
    for (uint32_t i = 0; i < bake->image_count && c->status == MOTECH_OK; i++) {
        MoTechLightImage one = reading(c) ? (MoTechLightImage){0} : bake->images[i];
        motech_light_codec_item(c, i);
        image(c, &one);
        if (kept != nullptr) {
            kept[i] = one;
        }
    }
    motech_light_codec_mark(c, ']');
    if (reading(c)) {
        bake->images = kept;
    }
}

/** Passes the count and the bindings of a bake. */
static void bindings(MoTechLightCodec *c, MoTechLightBake *bake) {
    motech_light_codec_count(c, "binding_count", &bake->binding_count,
                             MOTECH_LIGHT_SCENE_MAX_SURFACES);
    MoTechLightBinding *kept =
        reading(c) ? motech_light_codec_alloc(c, bake->binding_count, sizeof *kept) : nullptr;
    motech_light_codec_key(c, "bindings");
    motech_light_codec_mark(c, '[');
    for (uint32_t i = 0; i < bake->binding_count && c->status == MOTECH_OK; i++) {
        MoTechLightBinding b = reading(c) ? (MoTechLightBinding){0} : bake->bindings[i];
        motech_light_codec_item(c, i);
        binding(c, &b);
        if (kept != nullptr) {
            kept[i] = b;
        }
    }
    motech_light_codec_mark(c, ']');
    if (reading(c)) {
        bake->bindings = kept;
    }
}

/** Passes a whole light scene file. */
static void scene_file(MoTechLightCodec *c, void *value) {
    motech_light_codec_begin(c, kSceneMagic, kSceneFamily, MOTECH_LIGHT_SCENE_VERSION);
    surfaces(c, value);
    lights(c, value);
    motech_light_codec_finish(c);
}

/** Passes a whole light bake file. */
static void bake_file(MoTechLightCodec *c, void *value) {
    motech_light_codec_begin(c, kBakeMagic, kBakeFamily, MOTECH_LIGHT_BAKE_VERSION);
    MoTechLightBake *bake = value;
    motech_light_codec_u64(c, "light_signature", &bake->light_signature);
    images(c, value);
    bindings(c, value);
    motech_light_codec_finish(c);
}

typedef void (*SchemaFn)(MoTechLightCodec *c, void *value);

/** A schema, the top struct it passes and the form. A write gets a copy of the caller's. */
typedef struct Document {
    SchemaFn schema;
    void *value;
    bool json;
} Document;

/** Tells whether the form is one of the two. */
static bool format_known(MoTechLightFileFormat format) {
    return format == MOTECH_LIGHT_FILE_BINARY || format == MOTECH_LIGHT_FILE_JSON;
}

/** Measures the file first, so a refused call writes no byte. */
static int write_document(const Document *doc, uint8_t *out, size_t capacity, size_t *size) {
    MoTechLightCodec measure = {.json = doc->json};
    doc->schema(&measure, doc->value);
    if (measure.status != MOTECH_OK) {
        return measure.status;
    }
    if (measure.pos > MOTECH_LIGHT_FILE_MAX_BYTES) {
        return MOTECH_ERR_FULL;
    }
    if (out == nullptr && capacity == 0) {
        *size = measure.pos;
        return MOTECH_OK;
    }
    if (out == nullptr || capacity < measure.pos) {
        return MOTECH_ERR_FULL;
    }
    MoTechLightCodec write = {.out = out, .size = capacity, .json = doc->json};
    doc->schema(&write, doc->value);
    *size = measure.pos;
    return write.status;
}

/** Reads into one block: the top struct of head bytes at its start, the arrays after it. */
static int read_document(const Document *doc, const uint8_t *data, size_t size, size_t head,
                         void **out) {
    constexpr size_t align = alignof(max_align_t);
    size_t room = (head + align - 1) / align * align;
    MoTechLightCodec measure = {.in = data, .size = size, .json = doc->json};
    doc->schema(&measure, doc->value);
    if (measure.status != MOTECH_OK) {
        return measure.status;
    }
    uint8_t *block = calloc(1, room + measure.used);
    if (block == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    MoTechLightCodec fill = {.in = data, .size = size, .arena = block + room, .json = doc->json};
    doc->schema(&fill, block);
    if (fill.status != MOTECH_OK) {
        free(block);
        return fill.status;
    }
    *out = block;
    return MOTECH_OK;
}

/** True when a block that was read holds a valid light scene. */
static bool scene_block_valid(const void *block) {
    return motech_light_scene_valid(block);
}

/** True when a block that was read holds a valid light bake. */
static bool bake_block_valid(const void *block) {
    return motech_light_bake_valid(block);
}

/** One kind of file: its schema, the bytes of its top struct and the check of what was read. */
typedef struct FileKind {
    SchemaFn schema;
    size_t head;
    bool (*valid)(const void *block);
} FileKind;

static const FileKind SCENE_KIND = {scene_file, sizeof(MoTechLightScene), scene_block_valid};
static const FileKind BAKE_KIND = {bake_file, sizeof(MoTechLightBake), bake_block_valid};

/** Reads a file of a kind into a valid block that the caller frees. */
static int read_kind(const FileKind *kind, const uint8_t *data, size_t size,
                     MoTechLightFileFormat format, void **out) {
    if (data == nullptr || size > MOTECH_LIGHT_FILE_MAX_BYTES || !format_known(format)) {
        return MOTECH_ERR_INVALID;
    }
    union {
        MoTechLightScene scene;
        MoTechLightBake bake;
    } probe;
    memset(&probe, 0, sizeof probe);
    Document doc = {kind->schema, &probe, format == MOTECH_LIGHT_FILE_JSON};
    void *block = nullptr;
    int status = read_document(&doc, data, size, kind->head, &block);
    if (status != MOTECH_OK) {
        return status;
    }
    if (!kind->valid(block)) {
        free(block);
        return MOTECH_ERR_FORMAT;
    }
    *out = block;
    return MOTECH_OK;
}

int motech_light_scene_write(const MoTechLightScene *scene, MoTechLightFileFormat format,
                             uint8_t *out, size_t capacity, size_t *size) {
    if (size == nullptr || !format_known(format) || !motech_light_scene_valid(scene)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechLightScene copy = *scene;
    Document doc = {scene_file, &copy, format == MOTECH_LIGHT_FILE_JSON};
    return write_document(&doc, out, capacity, size);
}

int motech_light_scene_read(const uint8_t *data, size_t size, MoTechLightFileFormat format,
                            MoTechLightScene **out) {
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    void *block = nullptr;
    int status = read_kind(&SCENE_KIND, data, size, format, &block);
    if (status == MOTECH_OK) {
        *out = block;
    }
    return status;
}

void motech_light_scene_free(MoTechLightScene *scene) {
    free(scene);
}

int motech_light_bake_write(const MoTechLightBake *bake, MoTechLightFileFormat format, uint8_t *out,
                            size_t capacity, size_t *size) {
    if (size == nullptr || !format_known(format) || !motech_light_bake_valid(bake)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechLightBake copy = *bake;
    Document doc = {bake_file, &copy, format == MOTECH_LIGHT_FILE_JSON};
    return write_document(&doc, out, capacity, size);
}

int motech_light_bake_read(const uint8_t *data, size_t size, MoTechLightFileFormat format,
                           MoTechLightBake **out) {
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    void *block = nullptr;
    int status = read_kind(&BAKE_KIND, data, size, format, &block);
    if (status == MOTECH_OK) {
        *out = block;
    }
    return status;
}

void motech_light_bake_free(MoTechLightBake *bake) {
    free(bake);
}
