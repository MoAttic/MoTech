/* The light scene and light bake files, all in memory. */
#include <stdlib.h>

#include "check.h"
#include "motech/light_scene.h"

enum : uint32_t { BUFFER = 8192, LIGHTS = 4, SURFACES = 2, IMAGES = 3, BINDINGS = 2 };

static const MoTechLightVertex kQuad[] = {
    {{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}},
    {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {4.0f, -2.5f}, {1.0f, 0.0f}},
    {{1.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {0.3f, 0.6f}, {1.0f, 0.7f}},
    {{0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {-1.0f, 8.0f}, {0.1f, 1.0f}},
};
static const uint32_t kIndices[] = {0, 1, 2, 0, 2, 3};

/* A scene and a bake that a test may change before it uses them. */
typedef struct Fixture {
    MoTechLightVertex vertices[4];
    uint32_t indices[6];
    MoTechLightSurface surfaces[SURFACES];
    MoTechLightSceneLight lights[LIGHTS];
    MoTechLightScene scene;
    uint8_t rgbm[16];
    uint8_t halves[32];
    uint8_t blocks[16];
    MoTechLightImage images[IMAGES];
    MoTechLightBinding bindings[BINDINGS];
    MoTechLightBake bake;
} Fixture;

static MoTechLight point_light(float x, uint32_t flags) {
    return (MoTechLight){.type = MOTECH_LIGHT_POINT,
                         .flags = flags,
                         .position = {x, 2.0f, 0.3f},
                         .color = {1.0f, 0.5f, 0.1f},
                         .intensity = 3.0f,
                         .attenuation = {0.0f, 0.0f, 1.0f, 8.0f}};
}

static void build(Fixture *f) {
    *f = (Fixture){0};
    memcpy(f->vertices, kQuad, sizeof kQuad);
    memcpy(f->indices, kIndices, sizeof kIndices);
    for (uint32_t i = 0; i < SURFACES; i++) {
        f->surfaces[i] = (MoTechLightSurface){.room = 1,
                                              .surface = i * 5,
                                              .material = 7,
                                              .flags = MOTECH_SURFACE_DEFAULT,
                                              .vertex_count = 4,
                                              .index_count = 6,
                                              .vertices = f->vertices,
                                              .indices = f->indices};
    }
    f->lights[0] = (MoTechLightSceneLight){point_light(0.0f, 0), 0};
    f->lights[1] = (MoTechLightSceneLight){point_light(1.0f, 0), 9};
    f->lights[2] = (MoTechLightSceneLight){point_light(2.0f, MOTECH_LIGHT_EFFECT), 0};
    f->lights[3] = (MoTechLightSceneLight){point_light(3.0f, MOTECH_LIGHT_DISABLED), 0};
    f->scene = (MoTechLightScene){f->surfaces, f->lights, SURFACES, LIGHTS};
    for (uint32_t i = 0; i < sizeof f->rgbm; i++) {
        f->rgbm[i] = (uint8_t)(i * 17);
        f->blocks[i] = (uint8_t)(255 - i);
    }
    f->halves[1] = 0x3c; /* the half float 1.0 */
    f->images[0] = (MoTechLightImage){MOTECH_LIGHT_ENCODING_RGBM8, 2, 2, 16, 8.0f, f->rgbm};
    f->images[1] = (MoTechLightImage){MOTECH_LIGHT_ENCODING_RGBA16F, 2, 2, 32, 0.0f, f->halves};
    f->images[2] = (MoTechLightImage){MOTECH_LIGHT_ENCODING_BC6H, 4, 4, 16, 0.0f, f->blocks};
    for (uint32_t i = 0; i < BINDINGS; i++) {
        f->bindings[i] = (MoTechLightBinding){
            1, i * 5, i, 0, 0, 2, 2, motech_light_surface_layout(&f->surfaces[i])};
    }
    f->bake = (MoTechLightBake){f->images, f->bindings, IMAGES, BINDINGS,
                                motech_light_scene_light_signature(&f->scene)};
}

static size_t write_scene(const Fixture *f, MoTechLightFileFormat format, uint8_t *out) {
    size_t wanted = 0;
    size_t size = 0;
    CHECK_EQ(motech_light_scene_write(&f->scene, format, nullptr, 0, &wanted), MOTECH_OK);
    CHECK(wanted > 0 && wanted < BUFFER);
    CHECK_EQ(motech_light_scene_write(&f->scene, format, out, BUFFER, &size), MOTECH_OK);
    CHECK_EQ(size, wanted);
    return size;
}

static size_t write_bake(const Fixture *f, MoTechLightFileFormat format, uint8_t *out) {
    size_t size = 0;
    CHECK_EQ(motech_light_bake_write(&f->bake, format, out, BUFFER, &size), MOTECH_OK);
    return size;
}

static void round_trip_scene(MoTechLightFileFormat format) {
    static Fixture f;
    static uint8_t first[BUFFER];
    static uint8_t second[BUFFER];
    build(&f);
    size_t size = write_scene(&f, format, first);
    MoTechLightScene *read = nullptr;
    CHECK_EQ(motech_light_scene_read(first, size, format, &read), MOTECH_OK);
    if (read == nullptr) {
        return;
    }
    CHECK_EQ(read->surface_count, SURFACES);
    CHECK_EQ(read->light_count, LIGHTS);
    CHECK_EQ(read->surfaces[1].surface, 5);
    CHECK_EQ(memcmp((const unsigned char *)read->surfaces[0].vertices, (const unsigned char *)kQuad,
                    sizeof kQuad),
             0);
    CHECK_EQ(memcmp(read->surfaces[0].indices, kIndices, sizeof kIndices), 0);
    CHECK_EQ(read->lights[1].group, 9);
    CHECK_NEAR(read->lights[1].light.position.z, 0.3f, 0.0);
    size_t again = 0;
    CHECK_EQ(motech_light_scene_write(read, format, second, BUFFER, &again), MOTECH_OK);
    CHECK_EQ(again, size);
    CHECK_EQ(memcmp(first, second, size), 0);
    motech_light_scene_free(read);
}

static void round_trip_bake(MoTechLightFileFormat format) {
    static Fixture f;
    static uint8_t first[BUFFER];
    static uint8_t second[BUFFER];
    build(&f);
    size_t size = write_bake(&f, format, first);
    MoTechLightBake *read = nullptr;
    CHECK_EQ(motech_light_bake_read(first, size, format, &read), MOTECH_OK);
    if (read == nullptr) {
        return;
    }
    CHECK_EQ(read->image_count, IMAGES);
    CHECK_EQ(read->light_signature, f.bake.light_signature);
    for (uint32_t i = 0; i < IMAGES; i++) {
        CHECK_EQ(read->images[i].encoding, f.images[i].encoding);
        CHECK_EQ(memcmp(read->images[i].bytes, f.images[i].bytes, f.images[i].byte_count), 0);
    }
    CHECK_EQ(read->bindings[1].layout, f.bindings[1].layout);
    CHECK_EQ(motech_light_bake_binds(read, &f.scene), MOTECH_OK);
    size_t again = 0;
    CHECK_EQ(motech_light_bake_write(read, format, second, BUFFER, &again), MOTECH_OK);
    CHECK_EQ(again, size);
    CHECK_EQ(memcmp(first, second, size), 0);
    motech_light_bake_free(read);
}

static void uv2_bounds(void) {
    static Fixture f;
    const float bad[] = {-0.001f, 1.001f, NAN, INFINITY};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        build(&f);
        f.vertices[2].uv2[1] = bad[i];
        size_t size = 0;
        CHECK(!motech_light_scene_valid(&f.scene));
        CHECK_EQ(motech_light_scene_write(&f.scene, MOTECH_LIGHT_FILE_BINARY, nullptr, 0, &size),
                 MOTECH_ERR_INVALID);
    }
    build(&f);
    float uv[2] = {0};
    f.bindings[0].x = 1;
    f.bindings[0].width = 1;
    CHECK(motech_light_binding_uv(&f.bindings[0], &f.images[0], (float[2]){1.0f, 0.5f}, uv));
    CHECK_NEAR(uv[0], 1.0f, 1e-6);
    CHECK_NEAR(uv[1], 0.5f, 1e-6);
    f.bindings[0].width = 2;
    CHECK(!motech_light_binding_uv(&f.bindings[0], &f.images[0], uv, uv));
    CHECK(!motech_light_bake_valid(&f.bake));
}

/* uv1 may pass 0 to 1, must be finite and is no part of the layout that a bake was made for. */
static void uv1_albedo(void) {
    static Fixture f;
    const float bad[] = {NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        build(&f);
        f.vertices[1].uv1[i % 2] = bad[i];
        CHECK(!motech_light_scene_valid(&f.scene));
    }
    build(&f);
    f.vertices[2].uv1[0] = 1000.0f;
    CHECK(motech_light_scene_valid(&f.scene));
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_OK);
}

static void binding_to_a_scene(void) {
    static Fixture f;
    build(&f);
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_OK);
    CHECK(motech_light_bake_find(&f.bake, 1, 5) == &f.bindings[1]);
    CHECK(motech_light_bake_find(&f.bake, 2, 5) == nullptr);
    f.vertices[3].uv2[0] = 0.2f;
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_ERR_FORMAT);
    build(&f);
    f.bake.binding_count = 1;
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_ERR_NOT_FOUND);
    f.surfaces[1].flags |= MOTECH_SURFACE_UNLIT;
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_OK);
    build(&f);
    f.scene.surface_count = 1;
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_ERR_NOT_FOUND);
}

/* The surfaces match throughout, so only the lights can refuse the bake. */
static void binding_to_the_lights(void) {
    static Fixture f;
    build(&f);
    uint64_t baked = f.bake.light_signature;
    f.bake.light_signature = baked + 1;
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_ERR_FORMAT);
    f.bake.light_signature = baked;
    float *members[] = {
        &f.lights[0].light.position.x,    &f.lights[0].light.color.y,
        &f.lights[0].light.intensity,     &f.lights[0].light.attenuation.range,
        &f.lights[0].light.source_radius,
    };
    for (size_t i = 0; i < sizeof members / sizeof members[0]; i++) {
        float kept = *members[i];
        *members[i] = kept + 0.25f;
        CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_ERR_FORMAT);
        *members[i] = kept;
    }
    f.lights[0].light.flags = MOTECH_LIGHT_NO_SHADOW;
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_ERR_FORMAT);
    build(&f);
    f.lights[1].group = 0; /* one more baked light */
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_ERR_FORMAT);
    build(&f);
    f.scene.light_count = 0;
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_ERR_FORMAT);
    /* A live, an effect and a disabled light are in no bake. */
    build(&f);
    for (uint32_t i = 1; i < LIGHTS; i++) {
        f.lights[i].light.intensity = 9.0f;
    }
    CHECK_EQ(motech_light_scene_light_signature(&f.scene), baked);
    CHECK_EQ(motech_light_bake_binds(&f.bake, &f.scene), MOTECH_OK);
}

static void group_filtering(void) {
    static Fixture f;
    build(&f);
    MoTechLight lights[LIGHTS] = {0};
    MoTechLightList list = {lights, LIGHTS, 0};
    CHECK_EQ(motech_light_scene_baked_lights(&f.scene, &list), MOTECH_OK);
    CHECK_EQ(list.count, 1);
    CHECK_NEAR(lights[0].position.x, 0.0f, 0.0);
    CHECK_EQ(motech_light_scene_live_lights(&f.scene, MOTECH_LIGHT_BACKEND_BAKED, &list),
             MOTECH_OK);
    CHECK_EQ(list.count, 2);
    CHECK_NEAR(lights[0].position.x, 1.0f, 0.0);
    CHECK_NEAR(lights[1].position.x, 2.0f, 0.0);
    CHECK_EQ(motech_light_scene_live_lights(&f.scene, MOTECH_LIGHT_BACKEND_AUTHENTIC, &list),
             MOTECH_OK);
    CHECK_EQ(list.count, 0);
    CHECK_EQ(motech_light_scene_live_lights(&f.scene, MOTECH_LIGHT_BACKEND_TRACED, &list),
             MOTECH_OK);
    CHECK_EQ(list.count, LIGHTS);
    CHECK_EQ(motech_light_scene_group_lights(&f.scene, 9, &list), MOTECH_OK);
    CHECK_EQ(list.count, 1);
    CHECK_NEAR(lights[0].position.x, 1.0f, 0.0);
    MoTechLightBackend unknown_backend;
    memcpy(&unknown_backend, &(const int){99}, sizeof unknown_backend);
    CHECK_EQ(motech_light_scene_live_lights(&f.scene, unknown_backend, &list), MOTECH_ERR_INVALID);
    list = (MoTechLightList){lights, 1, 77};
    CHECK_EQ(motech_light_scene_live_lights(&f.scene, MOTECH_LIGHT_BACKEND_BAKED, &list),
             MOTECH_ERR_FULL);
    CHECK_EQ(list.count, 77);
}

/* Refused with this status, and the output is left alone. */
static void refuses_scene(const uint8_t *data, size_t size, MoTechLightFileFormat format,
                          int status) {
    MoTechLightScene *read = nullptr;
    CHECK_EQ(motech_light_scene_read(data, size, format, &read), status);
    CHECK(read == nullptr);
}

/* A scene and a bake are of version 2. No reader takes another. */
static void one_version(void) {
    static Fixture f;
    static uint8_t file[BUFFER];
    CHECK_EQ(MOTECH_LIGHT_SCENE_VERSION, 2);
    CHECK_EQ(MOTECH_LIGHT_BAKE_VERSION, 2);
    build(&f);
    size_t size = write_scene(&f, MOTECH_LIGHT_FILE_BINARY, file);
    CHECK_EQ(file[4], 2);
    static const uint8_t others[] = {0, 1, 3};
    for (size_t i = 0; i < sizeof others; i++) {
        file[4] = others[i];
        refuses_scene(file, size, MOTECH_LIGHT_FILE_BINARY, MOTECH_ERR_VERSION);
    }
    size = write_bake(&f, MOTECH_LIGHT_FILE_BINARY, file);
    CHECK_EQ(file[4], 2);
    MoTechLightBake *read = nullptr;
    for (size_t i = 0; i < sizeof others; i++) {
        file[4] = others[i]; /* 1 is the bake without a light signature */
        CHECK_EQ(motech_light_bake_read(file, size, MOTECH_LIGHT_FILE_BINARY, &read),
                 MOTECH_ERR_VERSION);
        CHECK(read == nullptr);
    }
}

/* Every cut and every single changed byte. A change may stay valid, but none may break a read. */
static void damaged(const uint8_t *file, size_t size, MoTechLightFileFormat format, size_t stride) {
    static uint8_t copy[BUFFER];
    memcpy(copy, file, size);
    for (size_t cut = 0; cut < size; cut += stride) {
        refuses_scene(copy, cut, format, MOTECH_ERR_FORMAT);
    }
    for (size_t i = 0; i < size; i += stride) {
        copy[i] ^= 0x55u;
        MoTechLightScene *read = nullptr;
        int status = motech_light_scene_read(copy, size, format, &read);
        CHECK((status == MOTECH_OK) == (read != nullptr));
        motech_light_scene_free(read);
        copy[i] = file[i];
    }
    copy[size] = '!';
    refuses_scene(copy, size + 1, format, MOTECH_ERR_FORMAT);
}

static void corrupt_binary(void) {
    static Fixture f;
    static uint8_t file[BUFFER];
    build(&f);
    size_t size = write_scene(&f, MOTECH_LIGHT_FILE_BINARY, file);
    damaged(file, size, MOTECH_LIGHT_FILE_BINARY, 7);
    file[11] = 0xff; /* a surface count past the limit */
    refuses_scene(file, size, MOTECH_LIGHT_FILE_BINARY, MOTECH_ERR_FORMAT);
    size = write_bake(&f, MOTECH_LIGHT_FILE_BINARY, file);
    refuses_scene(file, size, MOTECH_LIGHT_FILE_BINARY, MOTECH_ERR_FORMAT);
}

/* Changes the first copy of `from` to `to`, of the same length, and expects the refusal. */
static void refuses_edit(const char *file, size_t size, const char *from, const char *to,
                         int status) {
    static char copy[BUFFER];
    memcpy(copy, file, size);
    copy[size] = 0;
    char *at = strstr(copy, from);
    CHECK(at != nullptr && strlen(from) == strlen(to));
    if (at == nullptr) {
        return;
    }
    memcpy(at, to, strlen(to));
    refuses_scene((const uint8_t *)copy, size, MOTECH_LIGHT_FILE_JSON, status);
}

static void corrupt_json(void) {
    static Fixture f;
    static char file[BUFFER];
    build(&f);
    size_t size = write_scene(&f, MOTECH_LIGHT_FILE_JSON, (uint8_t *)file);
    damaged((const uint8_t *)file, size, MOTECH_LIGHT_FILE_JSON, 13);
    refuses_edit(file, size, "light-scene/2", "light-scene/1", MOTECH_ERR_VERSION);
    refuses_edit(file, size, "light-scene/2", "light-stage/2", MOTECH_ERR_FORMAT);
    refuses_edit(file, size, "\"uv1\"", "\"uv3\"", MOTECH_ERR_FORMAT);
    refuses_edit(file, size, "\"room\"", "\"boom\"", MOTECH_ERR_FORMAT);
    refuses_edit(file, size, "[0,1,2,", "[0,1,9,", MOTECH_ERR_FORMAT);
    refuses_edit(file, size, "\"uv2\":[0,0]", "\"uv2\":[0,2]", MOTECH_ERR_FORMAT);
    refuses_edit(file, size, "\"uv2\":[0,0]", "\"uv2\":[-,0]", MOTECH_ERR_FORMAT);
}

static void corrupt_images(void) {
    static Fixture f;
    build(&f);
    f.halves[1] = 0xbc; /* -1.0 */
    CHECK(!motech_light_bake_valid(&f.bake));
    f.halves[1] = 0x7c; /* infinity */
    CHECK(!motech_light_bake_valid(&f.bake));
    build(&f);
    f.images[0].range = 0.0f;
    CHECK(!motech_light_bake_valid(&f.bake));
    build(&f);
    f.images[2].width = 6;
    CHECK(!motech_light_bake_valid(&f.bake));
    CHECK_EQ(motech_light_image_bytes(MOTECH_LIGHT_ENCODING_BC6H, 8, 4), 32);
    CHECK_EQ(motech_light_image_bytes(MOTECH_LIGHT_ENCODING_COUNT, 4, 4), 0);
    CHECK_EQ(motech_light_image_bytes(MOTECH_LIGHT_ENCODING_RGBM8, 8193, 1), 0);
    build(&f);
    static uint8_t file[BUFFER];
    size_t size = write_bake(&f, MOTECH_LIGHT_FILE_JSON, file);
    MoTechLightBake *read = nullptr;
    uint8_t *text = (uint8_t *)strstr((char *)file, "\"bytes\":\"");
    CHECK(text != nullptr);
    if (text != nullptr) {
        text[sizeof "\"bytes\":\"" - 1] = '*'; /* no base64 digit */
        CHECK_EQ(motech_light_bake_read(file, size, MOTECH_LIGHT_FILE_JSON, &read),
                 MOTECH_ERR_FORMAT);
    }
    CHECK(read == nullptr);
}

static void refused_writes(void) {
    static Fixture f;
    build(&f);
    uint8_t out[4] = {0xaa, 0xaa, 0xaa, 0xaa};
    size_t size = 0;
    CHECK_EQ(motech_light_scene_write(&f.scene, MOTECH_LIGHT_FILE_BINARY, out, sizeof out, &size),
             MOTECH_ERR_FULL);
    CHECK_EQ(out[0], 0xaa);
    f.surfaces[1].surface = 0; /* the key of the first surface */
    CHECK(!motech_light_scene_valid(&f.scene));
    build(&f);
    f.lights[0].light.outer_cone = NAN;
    CHECK(!motech_light_scene_valid(&f.scene));
}

int main(void) {
    test_begin();
    round_trip_scene(MOTECH_LIGHT_FILE_BINARY);
    round_trip_scene(MOTECH_LIGHT_FILE_JSON);
    round_trip_bake(MOTECH_LIGHT_FILE_BINARY);
    round_trip_bake(MOTECH_LIGHT_FILE_JSON);
    uv2_bounds();
    uv1_albedo();
    one_version();
    binding_to_a_scene();
    binding_to_the_lights();
    group_filtering();
    corrupt_binary();
    corrupt_json();
    corrupt_images();
    refused_writes();
    return test_finish();
}
