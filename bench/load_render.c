#include <math.h>
#include <stdlib.h>

#include "bench.h"
#include "motech/scene.h"

/* The shared scene renderer, which draws on the processor: a floor and turning boxes under a sun
 * and two lamps, with every light and shadow on. */

enum : uint32_t {
    WIDTH = 96,
    HEIGHT = 54,
    FLOOR_CELLS = 8,
    FLOOR_CORNERS = (FLOOR_CELLS + 1) * (FLOOR_CELLS + 1),
    FLOOR_INDICES = FLOOR_CELLS * FLOOR_CELLS * 6,
    BOX_SIDES = 6,
    BOX_CORNERS = BOX_SIDES * 4,
    BOX_INDICES = BOX_SIDES * 6,
    BOXES = 12,
    BOX_ROW = 4
};

typedef struct Stage {
    MoTechSoftScene *scene;
    MoTechSceneVertex floor[FLOOR_CORNERS];
    uint32_t floor_indices[FLOOR_INDICES];
    MoTechSceneVertex box[BOX_CORNERS];
    uint32_t box_indices[BOX_INDICES];
    MoTechSceneMesh floor_mesh;
    MoTechSceneMesh box_mesh;
    uint64_t digest;
    uint8_t pixels[(size_t)WIDTH * HEIGHT * 4];
} Stage;

/** The two triangles of a square whose corners are a, a + 1, a + row and a + row + 1. */
static void put_square(uint32_t *out, uint32_t a, uint32_t row) {
    const uint32_t square[] = {a, a + row, a + 1, a + 1, a + row, a + row + 1};
    for (size_t i = 0; i < sizeof square / sizeof square[0]; i++) {
        out[i] = square[i];
    }
}

static void make_floor(Stage *s) {
    constexpr uint32_t ROW = FLOOR_CELLS + 1;
    for (uint32_t i = 0; i < FLOOR_CORNERS; i++) {
        const uint32_t across = i % ROW;
        const uint32_t along = i / ROW;
        s->floor[i] =
            (MoTechSceneVertex){.position = {(float)across - 4.0f, 0, (float)along - 4.0f},
                                .normal = {0, 1, 0},
                                .color = {1, 1, 1, 1}};
    }
    for (uint32_t i = 0; i < FLOOR_CELLS * FLOOR_CELLS; i++) {
        put_square(&s->floor_indices[(size_t)i * 6], i / FLOOR_CELLS * ROW + i % FLOOR_CELLS, ROW);
    }
    s->floor_mesh = (MoTechSceneMesh){.vertices = s->floor,
                                      .indices = s->floor_indices,
                                      .vertex_count = FLOOR_CORNERS,
                                      .index_count = FLOOR_INDICES,
                                      .material = motech_material_default()};
}

static void make_box(Stage *s) {
    static const MoTechVec3 normals[BOX_SIDES] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                                  {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    for (uint32_t side = 0; side < BOX_SIDES; side++) {
        const MoTechVec3 n = normals[side];
        const MoTechVec3 u = {fabsf(n.y), fabsf(n.z), fabsf(n.x)};
        const MoTechVec3 v = motech_vec3_cross(u, n);
        for (uint32_t corner = 0; corner < 4; corner++) {
            const float across = corner % 2 == 0 ? -0.4f : 0.4f;
            const float along = corner / 2 == 0 ? -0.4f : 0.4f;
            MoTechVec3 at = motech_vec3_scale(n, 0.4f);
            at = motech_vec3_add(at, motech_vec3_scale(u, across));
            at = motech_vec3_add(at, motech_vec3_scale(v, along));
            s->box[side * 4 + corner] =
                (MoTechSceneVertex){.position = at, .normal = n, .color = {1, 1, 1, 1}};
        }
        put_square(&s->box_indices[(size_t)side * 6], side * 4, 2);
    }
    s->box_mesh = (MoTechSceneMesh){.vertices = s->box,
                                    .indices = s->box_indices,
                                    .vertex_count = BOX_CORNERS,
                                    .index_count = BOX_INDICES,
                                    .material = motech_material_default()};
    s->box_mesh.material.flags |= MOTECH_SURFACE_DOUBLE_SIDED;
}

static void close_stage(void *state) {
    Stage *s = state;
    motech_soft_scene_destroy(s->scene);
    free(s);
}

static void *open_stage(const BenchLoad *) {
    Stage *s = calloc(1, sizeof *s);
    if (!s) {
        return nullptr;
    }
    s->digest = BENCH_DIGEST;
    make_floor(s);
    make_box(s);
    s->scene = motech_soft_scene_create();
    const MoTechSceneGeometry level = {&s->floor_mesh, 1};
    const MoTechSceneApi *api = s->scene ? motech_soft_scene_api(s->scene) : nullptr;
    if (!api || api->set_geometry(api->self, &level) != MOTECH_OK ||
        api->set_lighting(api->self, MOTECH_LIGHTING_ALL) != MOTECH_OK) {
        close_stage(s);
        return nullptr;
    }
    return s;
}

/** Starts a frame with its camera and its lights and returns the failed calls. */
static int begin_frame(const MoTechSceneApi *api) {
    const MoTechSceneCamera camera = {{0, 4, 7}, {0, -0.5f, -1}, {0, 1, 0}, 1.0f, 0.1f, 100.0f};
    const MoTechSceneEnvironment air = {{0.05f, 0.05f, 0.05f}, {0.1f, 0.2f, 0.4f}};
    const MoTechLight sun = {.type = MOTECH_LIGHT_DIRECTIONAL,
                             .direction = {-0.4f, -1, -0.3f},
                             .color = {1, 1, 0.9f},
                             .intensity = 2.0f};
    int bad = api->begin_scene(api->self, WIDTH, HEIGHT) != MOTECH_OK;
    bad += api->set_camera(api->self, &camera) != MOTECH_OK;
    bad += api->set_environment(api->self, &air) != MOTECH_OK;
    bad += api->submit_light(api->self, &sun) != MOTECH_OK;
    for (int i = 0; i < 2; i++) {
        const MoTechLight lamp = {.type = MOTECH_LIGHT_POINT,
                                  .position = {i == 0 ? -2.5f : 2.5f, 2, 1},
                                  .color = {1, 0.6f, 0.3f},
                                  .intensity = 6.0f,
                                  .attenuation = motech_attenuation_inverse_square(8.0f)};
        bad += api->submit_light(api->self, &lamp) != MOTECH_OK;
    }
    return bad;
}

static bool draw_stage(void *state, uint32_t step) {
    Stage *s = state;
    const MoTechSceneApi *api = motech_soft_scene_api(s->scene);
    int bad = begin_frame(api);
    for (uint32_t i = 0; i < BOXES; i++) {
        const uint32_t row = i / BOX_ROW;
        const MoTechVec3 at = {(float)(i % BOX_ROW) * 1.6f - 2.4f, 0.6f, (float)row * 1.6f - 2.0f};
        const MoTechMat4 place = motech_mat4_translation(at);
        const MoTechMat4 turn = motech_mat4_rotation_y((float)(step + i) * 0.1f);
        const MoTechSceneInstance box = {.mesh = &s->box_mesh,
                                         .transform = motech_mat4_mul(&place, &turn)};
        bad += api->submit_instance(api->self, &box) != MOTECH_OK;
    }
    uint32_t width = 0;
    uint32_t height = 0;
    bad += api->end_scene(api->self) != MOTECH_OK;
    bad += api->readback_rgba(api->self, s->pixels, sizeof s->pixels, &width, &height) != MOTECH_OK;
    s->digest = bench_mix(s->digest, &s->pixels[sizeof s->pixels / 2], WIDTH);
    return bad == 0;
}

static bool finish_stage(void *state, BenchFacts *facts) {
    const Stage *s = state;
    *facts = (BenchFacts){.digest = bench_mix(s->digest, s->pixels, sizeof s->pixels),
                          .counters = {{"pixels", (uint64_t)WIDTH * HEIGHT},
                                       {"triangles", (FLOOR_INDICES + BOXES * BOX_INDICES) / 3},
                                       {"lights", 3}}};
    return true;
}

static const BenchLoad LOADS[] = {{.name = "tiny.scene",
                                   .threads = 1,
                                   .steps = 10,
                                   .rounds = 7,
                                   .smoke_steps = 1,
                                   .open = open_stage,
                                   .step = draw_stage,
                                   .finish = finish_stage,
                                   .close = close_stage}};

const BenchGroup BENCH_TINY_SCENE = {"tiny_scene", LOADS, sizeof LOADS / sizeof LOADS[0]};
