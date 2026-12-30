#include "motech/character_model.h"

#include "check.h"

/* A glb file that the test builds in memory. Its binary part holds, in this order: three places,
 * three pairs of picture places, three rows of four joints, three rows of four weights, three
 * indices and two matrices. */
enum {
    ROOM = 4096,
    PLACES = 0,
    COORDS = 36,
    JOINTS = 60,
    WEIGHTS = 72,
    INDICES = 120,
    BINDS = 128
};
enum { BINARY = 256 };

typedef struct {
    uint8_t bytes[ROOM];
    size_t size;
} Image;

#define VIEW(at, size) "{\"buffer\":0,\"byteOffset\":" at ",\"byteLength\":" size "}"
#define NUMBERS(view, form, count, type)                                                           \
    "{\"bufferView\":" view ",\"componentType\":" form ",\"count\":" count ",\"type\":\"" type "\"}"
#define VIEWS                                                                                      \
    "\"bufferViews\":[" VIEW("0", "36") "," VIEW("36", "24") "," VIEW("60", "12") "," VIEW(        \
        "72", "48") "," VIEW("120", "6") "," VIEW("128", "128") "]"
#define ACCESSORS                                                                                  \
    "\"accessors\":[" NUMBERS("0", "5126", "3", "VEC3") "," NUMBERS(                               \
        "1", "5126", "3",                                                                          \
        "VEC2") "," NUMBERS("2", "5121", "3",                                                      \
                            "VEC4") "," NUMBERS("3", "5126", "3",                                  \
                                                "VEC4") "," NUMBERS("4", "5123", "3",              \
                                                                    "SCALAR") "," NUMBERS("5",     \
                                                                                          "5126",  \
                                                                                          "2",     \
                                                                                          "MAT4") "]"
#define LOOK                                                                                       \
    "\"images\":[{\"uri\":\"textures/fixture/a.png\"}],"                                           \
    "\"samplers\":[{\"wrapS\":33648,\"wrapT\":10497}],"                                            \
    "\"textures\":[{\"source\":0,\"sampler\":0}],"                                                 \
    "\"materials\":[{\"doubleSided\":true,\"alphaMode\":\"MASK\",\"extras\":{\"prim\":[1]},"       \
    "\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}}}]"
#define SKINNED                                                                                    \
    "{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1,\"JOINTS_0\":2,\"WEIGHTS_0\":3},"            \
    "\"indices\":4,\"material\":0}"
#define MESH(primitives) "\"meshes\":[{\"primitives\":[" primitives "]}]"
#define NODES                                                                                      \
    "\"nodes\":[{\"name\":\"body\",\"mesh\":0},{\"name\":\"hips\",\"children\":[2]},"              \
    "{\"name\":\"top\",\"translation\":[0,1,0]}]"
#define SKIN "\"skins\":[{\"joints\":[1,2],\"inverseBindMatrices\":5}]"
#define DOC(nodes, skin, look, mesh)                                                               \
    "{\"asset\":{\"version\":\"2.0\"}," nodes "," skin "," look "," mesh "," ACCESSORS "," VIEWS "}"
#define WHOLE DOC(NODES, SKIN, LOOK, MESH(SKINNED))

static void put_word(Image *image, uint32_t value) {
    for (uint32_t i = 0; i < 4; i++) {
        image->bytes[image->size++] = (uint8_t)(value >> (8 * i));
    }
}

/* Fills the binary part. The second corner follows bone 1, which stands third in its row. */
static void put_numbers(uint8_t *out) {
    static const float places[] = {0, 0, 0, 1, 0, 0, 0, 2, 0};
    static const float coords[] = {0, 0, 0.5f, 0, 0, 1};
    static const uint8_t joints[] = {0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0};
    static const float weights[] = {1, 0, 0, 0, 0.2f, 0, 0.8f, 0, 0.6f, 0.4f, 0, 0};
    static const uint16_t indices[] = {2, 1, 0};
    memset(out, 0, BINARY);
    memcpy(out + PLACES, places, sizeof places);
    memcpy(out + COORDS, coords, sizeof coords);
    memcpy(out + JOINTS, joints, sizeof joints);
    memcpy(out + WEIGHTS, weights, sizeof weights);
    memcpy(out + INDICES, indices, sizeof indices);
    for (size_t i = 0; i < 32; i++) {
        const float one = i % 16 % 5 == 0 ? 1.0f : 0.0f;
        memcpy(out + BINDS + 4 * i, &one, sizeof one);
    }
}

static void build(Image *image, const char *document) {
    const size_t text = strlen(document);
    const size_t padded = (text + 3) / 4 * 4;
    CHECK(28 + padded + BINARY <= ROOM);
    *image = (Image){0};
    put_word(image, 0x46546c67u);
    put_word(image, 2);
    put_word(image, (uint32_t)(28 + padded + BINARY));
    put_word(image, (uint32_t)padded);
    put_word(image, 0x4e4f534au);
    memset(image->bytes + image->size, ' ', padded);
    memcpy(image->bytes + image->size, document, text);
    image->size += padded;
    put_word(image, BINARY);
    put_word(image, 0x004e4942u);
    put_numbers(image->bytes + image->size);
    image->size += BINARY;
}

static int read_document(const char *document, MoTechModel *out) {
    Image image;
    build(&image, document);
    return motech_model_read(image.bytes, image.size, out);
}

static void test_reads_model(void) {
    MoTechModel model = {0};
    CHECK_EQ(read_document(WHOLE, &model), MOTECH_OK);
    CHECK_EQ(model.vertex_count, 3u);
    CHECK_EQ(model.index_count, 3u);
    CHECK_EQ(model.part_count, 1u);
    CHECK_EQ(model.bone_count, 2u);
    CHECK_EQ(model.node_count, 3u);
    if (model.vertex_count == 3 && model.bone_count == 2) {
        CHECK_EQ(model.vertices[0].joint, 0u);
        CHECK_EQ(model.vertices[1].joint, 1u);
        CHECK_EQ(model.vertices[2].joint, 0u);
        CHECK(model.vertices[2].position.y == 2.0f && model.vertices[1].u == 0.5f);
        CHECK_EQ(model.indices[0], 2u);
        CHECK_EQ(model.bones[1].node, 2u);
        CHECK(model.bones[1].inverse_bind[0] == 1.0f && model.bones[1].inverse_bind[1] == 0.0f);
        CHECK_STR(model.materials[0].picture, "textures/fixture/a.png");
        CHECK(model.materials[0].two_sided && model.materials[0].cutoff == 0.5f);
        CHECK_EQ(model.materials[0].wrap_u, MOTECH_WRAP_MIRROR);
        CHECK_EQ(model.materials[0].wrap_v, MOTECH_WRAP_REPEAT);
        CHECK(model.materials[0].color[3] == 1.0f);
    }
    CHECK_EQ(motech_model_node(&model, "top"), 2);
    CHECK_EQ(motech_model_node(&model, "tail"), -1);
    if (model.node_count == 3) {
        CHECK_EQ(model.nodes[2].parent, 1);
        CHECK_EQ(model.nodes[1].parent, -1);
        CHECK(model.nodes[2].position.y == 1.0f && model.nodes[2].scale.x == 1.0f);
    }
    motech_model_free(&model);
    motech_model_free(&model);
}

/* A prop has no bones. Two nodes may show one mesh, and a part may have no material. */
static void test_reads_prop(void) {
    static const char document[] =
        "{\"nodes\":[{\"name\":\"frame\",\"mesh\":0},{\"name\":\"wheel\",\"mesh\":0}]," MESH(
            "{\"attributes\":{\"POSITION\":0}}") "," ACCESSORS "," VIEWS "}";
    MoTechModel model = {0};
    CHECK_EQ(read_document(document, &model), MOTECH_OK);
    CHECK_EQ(model.part_count, 2u);
    CHECK_EQ(model.vertex_count, 6u);
    CHECK_EQ(model.bone_count, 0u);
    if (model.part_count == 2 && model.index_count == 6) {
        CHECK_EQ(model.parts[1].node, 1u);
        CHECK_EQ(model.parts[1].first_index, 3u);
        CHECK_EQ(model.indices[3], 3u);
        CHECK_STR(model.materials[model.parts[0].material].picture, "");
    }
    motech_model_free(&model);
}

static void test_refuses_documents(void) {
    static const struct {
        const char *document;
        int status;
    } cases[] = {
        {"{\"extensionsRequired\":[\"X\"]}", MOTECH_ERR_UNSUPPORTED},
        {"{}", MOTECH_ERR_FORMAT},
        {"not json", MOTECH_ERR_FORMAT},
        {DOC("\"nodes\":[{\"mesh\":1}]", "\"skins\":[]", LOOK, MESH(SKINNED)), MOTECH_ERR_FORMAT},
        {DOC("\"nodes\":[{\"mesh\":0,\"matrix\":[1]}]", "\"skins\":[]", LOOK, MESH(SKINNED)),
         MOTECH_ERR_UNSUPPORTED},
        {DOC("\"nodes\":[{\"mesh\":0,\"children\":[1]},{\"children\":[0]}]", "\"skins\":[]", LOOK,
             MESH(SKINNED)),
         MOTECH_ERR_FORMAT},
        {DOC("\"nodes\":[{\"children\":[2]},{\"children\":[2]},{\"mesh\":0}]", "\"skins\":[]", LOOK,
             MESH(SKINNED)),
         MOTECH_ERR_FORMAT},
        {DOC(NODES, "\"skins\":[]", LOOK, MESH(SKINNED)), MOTECH_ERR_FORMAT},
        {DOC(NODES, "\"skins\":[{\"joints\":[9]}]", LOOK, MESH(SKINNED)), MOTECH_ERR_FORMAT},
        {DOC(NODES, "\"skins\":[{},{}]", LOOK, MESH(SKINNED)), MOTECH_ERR_UNSUPPORTED},
        {DOC(NODES, SKIN, LOOK, MESH("{\"attributes\":{\"POSITION\":0},\"mode\":1}")),
         MOTECH_ERR_UNSUPPORTED},
        {DOC(NODES, SKIN, LOOK, MESH("{\"attributes\":{\"POSITION\":1}}")), MOTECH_ERR_FORMAT},
        {DOC(NODES, SKIN, LOOK, MESH("{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":2}}")),
         MOTECH_ERR_FORMAT},
        {DOC(NODES, SKIN, LOOK, MESH("{\"attributes\":{\"POSITION\":0},\"material\":4}")),
         MOTECH_ERR_FORMAT},
        {DOC(NODES, SKIN, LOOK, MESH("")), MOTECH_ERR_FORMAT},
        {DOC(NODES, SKIN, "\"materials\":[{\"alphaMode\":\"GLOW\"}]", MESH(SKINNED)),
         MOTECH_ERR_FORMAT},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        MoTechModel model = {0};
        CHECK_EQ(read_document(cases[i].document, &model), cases[i].status);
        CHECK(model.vertices == nullptr && model.nodes == nullptr);
    }
}

static void test_refuses_files(void) {
    MoTechModel model = {0};
    Image image;
    build(&image, WHOLE);
    CHECK_EQ(motech_model_read(image.bytes, image.size - 4, &model), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_model_read(image.bytes, 8, &model), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_model_read(nullptr, 0, &model), MOTECH_ERR_INVALID);
    const size_t binary = image.size - BINARY;
    image.bytes[binary + INDICES] = 9; /* a corner past the last one */
    CHECK_EQ(motech_model_read(image.bytes, image.size, &model), MOTECH_ERR_FORMAT);
    build(&image, WHOLE);
    memset(image.bytes + binary + PLACES, 0xff, 4); /* a place that is no number */
    CHECK_EQ(motech_model_read(image.bytes, image.size, &model), MOTECH_ERR_FORMAT);
    build(&image, WHOLE);
    image.bytes[binary + JOINTS] = 7; /* a bone that is not there */
    CHECK_EQ(motech_model_read(image.bytes, image.size, &model), MOTECH_ERR_FORMAT);
    CHECK(model.vertices == nullptr);
}

int main(void) {
    test_begin();
    test_reads_model();
    test_reads_prop();
    test_refuses_documents();
    test_refuses_files();
    return test_finish();
}
