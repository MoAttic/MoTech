/* The reader of the mesh of a character or a prop. */
#include "motech/character_model.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "glb.h"
#include "motech/pack.h"

/** The codes of glTF for triangles and for the wrap of a picture. */
enum : uint32_t {
    TRIANGLES = 4,
    CORNERS = 3,
    WRAP_CLAMP = 33071,
    WRAP_MIRROR = 33648,
    WRAP_REPEAT = 10497
};

static const char kNodes[] = "nodes";
static const char kMeshes[] = "meshes";
static const char kMaterials[] = "materials";
static const char kAccessors[] = "accessors";
static const char kTextures[] = "textures";
static const char kSkins[] = "skins";
static const char kImages[] = "images";
static const char kSampler[] = "sampler";
static const char kBinds[] = "inverseBindMatrices";
static const char kOpaque[] = "OPAQUE";
static constexpr double FAR_MOST = 1.0e6;
static constexpr float CUTOFF_DEFAULT = 0.5f;
static constexpr size_t WORD_CAP = 16;

/** The file and the model that is made from it. */
typedef struct {
    const MoTechGlb *glb;
    const MoTechJson *json;
    MoTechModel *model;
} Reader;

/** Counts the entries of a list at the top of the document. */
static uint32_t listed(const Reader *r, const char *list) {
    return motech_json_count(r->json, motech_json_member(r->json, 0, list));
}

/** Tells whether an object has a member. */
static bool has(const Reader *r, uint32_t object, const char *name) {
    return motech_json_member(r->json, object, name) != MOTECH_JSON_NONE;
}

/** Reads a list of numbers that may be left out. Then the numbers stay as they are. */
static bool read_floats(const Reader *r, uint32_t object, const char *name, float *out,
                        uint32_t count) {
    const uint32_t node = motech_json_member(r->json, object, name);
    return node == MOTECH_JSON_NONE || motech_json_numbers(r->json, node, FAR_MOST, out, count);
}

/** Reads the number of a node out of a list node. */
static bool read_node_index(const Reader *r, uint32_t from, uint32_t *out) {
    const MoTechJsonRange nodes = {0.0, (double)r->model->node_count - 1.0};
    int64_t index = 0;
    if (!motech_json_whole_in(r->json, from, nodes, &index)) {
        return false;
    }
    *out = (uint32_t)index;
    return true;
}

/* ---- the nodes ---- */

/** Reads one node without its parent. A name that does not fit is left out. */
static int read_node(const Reader *r, uint32_t entry, MoTechModelNode *out) {
    enum { X, Y, Z, W };
    float at[MOTECH_VEC3_FLOATS] = {0};
    float size[MOTECH_VEC3_FLOATS] = {1.0f, 1.0f, 1.0f};
    float turn[MOTECH_VEC4_FLOATS] = {0.0f, 0.0f, 0.0f, 1.0f};
    if (has(r, entry, "matrix")) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    const bool placed = read_floats(r, entry, "translation", at, MOTECH_VEC3_FLOATS) &&
                        read_floats(r, entry, "scale", size, MOTECH_VEC3_FLOATS);
    if (!placed || !read_floats(r, entry, "rotation", turn, MOTECH_VEC4_FLOATS)) {
        return MOTECH_ERR_FORMAT;
    }
    if (!motech_json_text(r->json, motech_json_member(r->json, entry, "name"), out->name,
                          sizeof out->name)) {
        out->name[0] = 0;
    }
    out->parent = -1;
    out->position = motech_vec3(at[X], at[Y], at[Z]);
    out->scale = motech_vec3(size[X], size[Y], size[Z]);
    out->rotation = (MoTechQuat){turn[X], turn[Y], turn[Z], turn[W]};
    return motech_json_unit(out->rotation) ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Makes a node the parent of its children, none of which has another one. */
static bool read_children(const Reader *r, uint32_t entry, uint32_t parent) {
    const uint32_t list = motech_json_member(r->json, entry, "children");
    for (uint32_t i = 0; i < motech_json_count(r->json, list); i++) {
        uint32_t child = 0;
        if (!read_node_index(r, motech_json_item(r->json, list, i), &child) ||
            r->model->nodes[child].parent >= 0) {
            return false;
        }
        r->model->nodes[child].parent = (int32_t)parent;
    }
    return true;
}

/** Tells whether the way up from every node ends at the scene. */
static bool nodes_end(const MoTechModel *model) {
    for (size_t i = 0; i < model->node_count; i++) {
        size_t steps = 0;
        for (int32_t up = model->nodes[i].parent; up >= 0; up = model->nodes[up].parent) {
            if (++steps > model->node_count) {
                return false;
            }
        }
    }
    return true;
}

/** Reads every node and then who hangs on whom. */
static int read_nodes(const Reader *r) {
    const uint32_t count = listed(r, kNodes);
    r->model->nodes = calloc((size_t)count + 1, sizeof *r->model->nodes);
    if (r->model->nodes == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    r->model->node_count = count;
    for (uint32_t i = 0; i < count; i++) {
        const int status = read_node(r, motech_glb_entry(r->glb, kNodes, i), &r->model->nodes[i]);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    for (uint32_t i = 0; i < count; i++) {
        if (!read_children(r, motech_glb_entry(r->glb, kNodes, i), i)) {
            return MOTECH_ERR_FORMAT;
        }
    }
    return nodes_end(r->model) ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/* ---- the bones ---- */

/** Gives every bone the matrix of no change, which a skin without matrices means. */
static void reset_binds(MoTechModel *model) {
    for (size_t b = 0; b < model->bone_count; b++) {
        for (size_t i = 0; i < MOTECH_VEC4_FLOATS; i++) {
            model->bones[b].inverse_bind[i * (MOTECH_VEC4_FLOATS + 1)] = 1.0f;
        }
    }
}

/** Reads the matrices of the skin. */
static int read_binds(const Reader *r, uint32_t skin) {
    MoTechModel *model = r->model;
    MoTechGlbNumbers numbers = {0};
    int64_t accessor = 0;
    if (!has(r, skin, kBinds)) {
        reset_binds(model);
        return MOTECH_OK;
    }
    if (!motech_glb_index(r->glb, skin, kBinds, kAccessors, &accessor)) {
        return MOTECH_ERR_FORMAT;
    }
    const int status = motech_glb_numbers(r->glb, accessor, &numbers);
    if (status != MOTECH_OK) {
        return status;
    }
    if (numbers.width != MOTECH_MODEL_MATRIX_FLOATS || numbers.count < model->bone_count) {
        return MOTECH_ERR_FORMAT;
    }
    for (size_t b = 0; b < model->bone_count; b++) {
        for (uint32_t i = 0; i < MOTECH_MODEL_MATRIX_FLOATS; i++) {
            model->bones[b].inverse_bind[i] = motech_glb_float(&numbers, b, i);
        }
    }
    return MOTECH_OK;
}

/** Reads the one skin that a file may have. */
static int read_bones(const Reader *r) {
    if (listed(r, kSkins) > 1) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    const uint32_t skin = motech_glb_entry(r->glb, kSkins, 0);
    if (skin == MOTECH_JSON_NONE) {
        return MOTECH_OK;
    }
    const uint32_t list = motech_json_member(r->json, skin, "joints");
    const uint32_t count = motech_json_count(r->json, list);
    r->model->bones = calloc((size_t)count + 1, sizeof *r->model->bones);
    if (r->model->bones == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    r->model->bone_count = count;
    for (uint32_t i = 0; i < count; i++) {
        if (!read_node_index(r, motech_json_item(r->json, list, i), &r->model->bones[i].node)) {
            return MOTECH_ERR_FORMAT;
        }
    }
    return count > 0 ? read_binds(r, skin) : MOTECH_ERR_FORMAT;
}

/* ---- the materials ---- */

/** Turns a wrap code of glTF into the wrap of the model. */
static bool read_wrap(const Reader *r, uint32_t sampler, const char *name, MoTechModelWrap *out) {
    const uint32_t node = motech_json_member(r->json, sampler, name);
    int64_t code = WRAP_REPEAT;
    if (node != MOTECH_JSON_NONE &&
        !motech_json_whole_in(r->json, node, (MoTechJsonRange){0.0, INT32_MAX}, &code)) {
        return false;
    }
    switch (code) {
    case WRAP_REPEAT:
        *out = MOTECH_WRAP_REPEAT;
        return true;
    case WRAP_CLAMP:
        *out = MOTECH_WRAP_CLAMP;
        return true;
    case WRAP_MIRROR:
        *out = MOTECH_WRAP_MIRROR;
        return true;
    default:
        return false;
    }
}

/** Reads both wraps of a texture, which may name no sampler. */
static bool read_sampler(const Reader *r, uint32_t texture, MoTechModelMaterial *out) {
    int64_t sampler = 0;
    if (!has(r, texture, kSampler)) {
        return true;
    }
    if (!motech_glb_index(r->glb, texture, kSampler, "samplers", &sampler)) {
        return false;
    }
    const uint32_t wraps = motech_glb_entry(r->glb, "samplers", sampler);
    return read_wrap(r, wraps, "wrapS", &out->wrap_u) && read_wrap(r, wraps, "wrapT", &out->wrap_v);
}

/** Reads the picture of a material, which may have none. */
static bool read_picture(const Reader *r, uint32_t shade, MoTechModelMaterial *out) {
    const uint32_t link = motech_json_member(r->json, shade, "baseColorTexture");
    int64_t texture = 0;
    int64_t image = 0;
    if (link == MOTECH_JSON_NONE) {
        return true;
    }
    if (!motech_glb_index(r->glb, link, "index", kTextures, &texture)) {
        return false;
    }
    const uint32_t entry = motech_glb_entry(r->glb, kTextures, texture);
    if (!motech_glb_index(r->glb, entry, "source", kImages, &image) ||
        !read_sampler(r, entry, out)) {
        return false;
    }
    const uint32_t file = motech_glb_entry(r->glb, kImages, image);
    return motech_json_text(r->json, motech_json_member(r->json, file, "uri"), out->picture,
                            sizeof out->picture) &&
           motech_pack_classify(out->picture) == MOTECH_ASSET_IMAGE;
}

/** Reads how the alpha of a material counts. */
static bool read_alpha(const Reader *r, uint32_t entry, MoTechModelMaterial *out) {
    const uint32_t mode = motech_json_member(r->json, entry, "alphaMode");
    const uint32_t cutoff = motech_json_member(r->json, entry, "alphaCutoff");
    char word[WORD_CAP];
    if (mode == MOTECH_JSON_NONE) {
        return true;
    }
    if (!motech_json_text(r->json, mode, word, sizeof word)) {
        return false;
    }
    if (strcmp(word, "MASK") == 0) {
        out->cutoff = CUTOFF_DEFAULT;
        return cutoff == MOTECH_JSON_NONE ||
               motech_json_number_in(r->json, cutoff, (MoTechJsonRange){0.0, 1.0}, &out->cutoff);
    }
    out->blend = strcmp(word, "BLEND") == 0;
    return out->blend || strcmp(word, kOpaque) == 0;
}

/** Reads one material. */
static bool read_material(const Reader *r, uint32_t entry, MoTechModelMaterial *out) {
    const uint32_t shade = motech_json_member(r->json, entry, "pbrMetallicRoughness");
    const uint32_t sides = motech_json_member(r->json, entry, "doubleSided");
    const bool sided =
        sides == MOTECH_JSON_NONE || motech_json_bool(r->json, sides, &out->two_sided);
    if (!sided || !read_alpha(r, entry, out)) {
        return false;
    }
    return read_floats(r, shade, "baseColorFactor", out->color, MOTECH_VEC4_FLOATS) &&
           read_picture(r, shade, out);
}

/** Reads every material. One more stands at the end for a part that names none. */
static int read_materials(const Reader *r) {
    const uint32_t count = listed(r, kMaterials);
    r->model->materials = calloc((size_t)count + 1, sizeof *r->model->materials);
    if (r->model->materials == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    r->model->material_count = (size_t)count + 1;
    for (uint32_t i = 0; i <= count; i++) {
        MoTechModelMaterial *out = &r->model->materials[i];
        *out = (MoTechModelMaterial){.color = {1.0f, 1.0f, 1.0f, 1.0f}};
        if (i < count && !read_material(r, motech_glb_entry(r->glb, kMaterials, i), out)) {
            return MOTECH_ERR_FORMAT;
        }
    }
    return MOTECH_OK;
}

/* ---- the triangles ---- */

/** The numbers of one primitive. A missing one has a count of 0. */
typedef struct {
    MoTechGlbNumbers place, normal, coord, joints, weights, indices;
} Streams;

/** Opens the numbers that a member names, which may be left out. */
static int open_stream(const Reader *r, uint32_t object, const char *name, uint32_t width,
                       MoTechGlbNumbers *out) {
    int64_t accessor = 0;
    if (!has(r, object, name)) {
        return MOTECH_OK;
    }
    if (!motech_glb_index(r->glb, object, name, kAccessors, &accessor)) {
        return MOTECH_ERR_FORMAT;
    }
    const int status = motech_glb_numbers(r->glb, accessor, out);
    if (status != MOTECH_OK) {
        return status;
    }
    return out->width == width ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Tells whether a stream is left out or as long as the places. */
static bool matches(const Streams *streams, const MoTechGlbNumbers *stream) {
    return stream->count == 0 || stream->count == streams->place.count;
}

/** Counts the corners that the triangles of a primitive have. */
static size_t corners_of(const Streams *streams) {
    return streams->indices.count > 0 ? streams->indices.count : streams->place.count;
}

/** Tells whether the streams of a primitive belong together. */
static bool streams_agree(const Streams *s) {
    const bool looks = matches(s, &s->normal) && matches(s, &s->coord);
    const bool moves = matches(s, &s->joints) && s->joints.count == s->weights.count;
    const bool drawn = s->place.count > 0 && corners_of(s) % CORNERS == 0;
    return looks && moves && drawn;
}

/** Opens every stream of a primitive. */
static int open_streams(const Reader *r, uint32_t primitive, Streams *out) {
    const uint32_t attributes = motech_json_member(r->json, primitive, "attributes");
    const struct {
        const char *name;
        MoTechGlbNumbers *to;
        uint32_t object, width;
    } wanted[] = {
        {"POSITION", &out->place, attributes, MOTECH_VEC3_FLOATS},
        {"NORMAL", &out->normal, attributes, MOTECH_VEC3_FLOATS},
        {"TEXCOORD_0", &out->coord, attributes, 2},
        {"JOINTS_0", &out->joints, attributes, MOTECH_VEC4_FLOATS},
        {"WEIGHTS_0", &out->weights, attributes, MOTECH_VEC4_FLOATS},
        {"indices", &out->indices, primitive, 1},
    };
    for (size_t i = 0; i < sizeof wanted / sizeof wanted[0]; i++) {
        const int status =
            open_stream(r, wanted[i].object, wanted[i].name, wanted[i].width, wanted[i].to);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    return streams_agree(out) ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Reads three numbers of a stream, zeros for one that is left out. */
static MoTechVec3 vector_of(const MoTechGlbNumbers *stream, size_t element) {
    if (stream->count == 0) {
        return motech_vec3(0.0f, 0.0f, 0.0f);
    }
    return motech_vec3(motech_glb_float(stream, element, 0), motech_glb_float(stream, element, 1),
                       motech_glb_float(stream, element, 2));
}

/** Finds the bone with the most weight on a corner of a primitive that has bones. */
static uint32_t heaviest(const Streams *streams, size_t element) {
    uint32_t best = 0;
    for (uint32_t k = 1; k < MOTECH_VEC4_FLOATS; k++) {
        const float weight = motech_glb_float(&streams->weights, element, k);
        best = weight > motech_glb_float(&streams->weights, element, best) ? k : best;
    }
    return motech_glb_whole(&streams->joints, element, best);
}

/** Tells whether a corner holds usable numbers and, in a model with bones, a bone that is there.
 * A sum is no number as soon as one of its parts is none. */
static bool vertex_usable(const MoTechModelVertex *vertex, bool bound, size_t bones) {
    const float place = vertex->position.x + vertex->position.y + vertex->position.z;
    const float normal = vertex->normal.x + vertex->normal.y + vertex->normal.z;
    const bool carried = !bound || vertex->joint < bones;
    return carried && isfinite(place + normal + vertex->u + vertex->v);
}

/** Fills the corners of a primitive from the first one of its own on. */
static bool copy_vertices(const Reader *r, const Streams *streams, size_t first) {
    MoTechModel *model = r->model;
    const bool bound = streams->joints.count > 0;
    for (size_t i = 0; i < streams->place.count; i++) {
        MoTechModelVertex vertex = {.position = vector_of(&streams->place, i),
                                    .normal = vector_of(&streams->normal, i),
                                    .joint = bound ? heaviest(streams, i) : 0};
        if (streams->coord.count > 0) {
            vertex.u = motech_glb_float(&streams->coord, i, 0);
            vertex.v = motech_glb_float(&streams->coord, i, 1);
        }
        if (!vertex_usable(&vertex, bound, model->bone_count)) {
            return false;
        }
        model->vertices[first + i] = vertex;
    }
    return true;
}

/** Fills the triangles of a part, whose corners count from the first vertex of the primitive. */
static bool copy_indices(const Reader *r, const Streams *streams, const MoTechModelPart *part,
                         size_t first_vertex) {
    MoTechModel *model = r->model;
    const bool ordered = streams->indices.count > 0;
    for (size_t i = 0; i < part->index_count; i++) {
        const size_t index = ordered ? motech_glb_whole(&streams->indices, i, 0) : i;
        if (index >= streams->place.count) {
            return false;
        }
        model->indices[part->first_index + i] = (uint32_t)(first_vertex + index);
    }
    return true;
}

/** Adds room for a primitive to each of the three lists, which count it from then on. */
static bool make_room(MoTechModel *model, const Streams *streams) {
    const size_t vertices = model->vertex_count + streams->place.count;
    const size_t indices = model->index_count + corners_of(streams);
    MoTechModelVertex *corners = realloc(model->vertices, vertices * sizeof *corners);
    if (corners == nullptr) {
        return false;
    }
    model->vertices = corners;
    model->vertex_count = vertices;
    uint32_t *order = realloc(model->indices, indices * sizeof *order);
    if (order == nullptr) {
        return false;
    }
    model->indices = order;
    model->index_count = indices;
    MoTechModelPart *parts = realloc(model->parts, (model->part_count + 1) * sizeof *parts);
    if (parts == nullptr) {
        return false;
    }
    model->parts = parts;
    model->part_count++;
    return true;
}

/** Reads the material of a primitive. One that names none takes the last. */
static bool read_look(const Reader *r, uint32_t primitive, uint32_t *out) {
    int64_t material = (int64_t)r->model->material_count - 1;
    if (has(r, primitive, "material") &&
        !motech_glb_index(r->glb, primitive, "material", kMaterials, &material)) {
        return false;
    }
    *out = (uint32_t)material;
    return true;
}

/** Tells whether a primitive draws triangles. */
static bool draws_triangles(const Reader *r, uint32_t primitive) {
    const uint32_t mode = motech_json_member(r->json, primitive, "mode");
    const MoTechJsonRange triangles = {TRIANGLES, TRIANGLES};
    int64_t code = 0;
    return mode == MOTECH_JSON_NONE || motech_json_whole_in(r->json, mode, triangles, &code);
}

/** Adds an open primitive as the last part. */
static int append(const Reader *r, const Streams *streams, MoTechModelPart part) {
    MoTechModel *model = r->model;
    const size_t first_vertex = model->vertex_count;
    const size_t count = corners_of(streams);
    const bool fits =
        first_vertex + streams->place.count <= INT32_MAX && model->index_count + count <= INT32_MAX;
    if (!fits) {
        return MOTECH_ERR_FORMAT;
    }
    part.first_index = (uint32_t)model->index_count;
    part.index_count = (uint32_t)count;
    if (!make_room(model, streams)) {
        return MOTECH_ERR_NOMEM;
    }
    model->parts[model->part_count - 1] = part;
    const bool filled =
        copy_vertices(r, streams, first_vertex) && copy_indices(r, streams, &part, first_vertex);
    return filled ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Adds one primitive of a node. */
static int add_primitive(const Reader *r, uint32_t primitive, uint32_t node) {
    Streams streams = {0};
    MoTechModelPart part = {.node = node};
    if (!draws_triangles(r, primitive)) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    const int status = open_streams(r, primitive, &streams);
    if (status != MOTECH_OK) {
        return status;
    }
    return read_look(r, primitive, &part.material) ? append(r, &streams, part) : MOTECH_ERR_FORMAT;
}

/** Adds the mesh of a node, which may have none. */
static int add_mesh(const Reader *r, uint32_t node) {
    const uint32_t entry = motech_glb_entry(r->glb, kNodes, node);
    int64_t mesh = 0;
    if (!has(r, entry, "mesh")) {
        return MOTECH_OK;
    }
    if (!motech_glb_index(r->glb, entry, "mesh", kMeshes, &mesh)) {
        return MOTECH_ERR_FORMAT;
    }
    const uint32_t list =
        motech_json_member(r->json, motech_glb_entry(r->glb, kMeshes, mesh), "primitives");
    int status = MOTECH_OK;
    for (uint32_t i = 0; status == MOTECH_OK && i < motech_json_count(r->json, list); i++) {
        status = add_primitive(r, motech_json_item(r->json, list, i), node);
    }
    return status;
}

/** Reads the whole model. */
static int read_model(const Reader *r) {
    int (*const steps[])(const Reader *) = {read_nodes, read_bones, read_materials};
    for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        const int status = steps[i](r);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    for (uint32_t i = 0; i < r->model->node_count; i++) {
        const int status = add_mesh(r, i);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    return r->model->part_count > 0 ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

int motech_model_read(const void *bytes, size_t size, MoTechModel *out) {
    if (bytes == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGlb glb;
    int status = motech_glb_open(bytes, size, &glb);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechModel model = {0};
    status = read_model(&(Reader){.glb = &glb, .json = &glb.file.json, .model = &model});
    motech_glb_close(&glb);
    if (status == MOTECH_OK) {
        *out = model;
    } else {
        motech_model_free(&model);
    }
    return status;
}

void motech_model_free(MoTechModel *model) {
    free(model->vertices);
    free(model->indices);
    free(model->parts);
    free(model->materials);
    free(model->nodes);
    free(model->bones);
    *model = (MoTechModel){0};
}

int32_t motech_model_node(const MoTechModel *model, const char *name) {
    for (size_t i = 0; i < model->node_count; i++) {
        if (strcmp(model->nodes[i].name, name) == 0) {
            return (int32_t)i;
        }
    }
    return -1;
}
