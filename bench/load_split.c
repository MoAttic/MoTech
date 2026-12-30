#include <stdlib.h>

#include "bench.h"
#include "motech/shadow.h"
#include "motech/viewport.h"
#include "null_gl.h"

/*
 * A split screen of 8 views with 16 actors. The list load replays what a busy picture of 8 views
 * records on the GL device: 920 passes on one target, 2096 draws and about 56000 triangles, where
 * most passes keep the target and draw two or three times. The light load is what the picture asks
 * of the engine for its actors: the cells of the views, a shadow plan of its own for each actor
 * with the eyes of all views, and the rows of every light.
 */

enum : uint32_t {
    VIEWS = 8,
    ACTORS = 16,
    PASSES = 920,
    DRAWS = 2096,
    TRIANGLES = 27, /* of a draw */
    CORNERS = 3 * TRIANGLES,
    TEXTURES = 64,
    TEXTURE_SIDE = 4,
    TEXTURE_RUN = 6,  /* one draw in so many keeps the texture of the draw before */
    PIPELINE_RUN = 6, /* the draws between two changes of blend and depth write */
    TARGET = 1,
    FIRST_TEXTURE = 2,
    LIGHTS = 32,
    SUNS = 1,
    TILES_EACH = 4,
    KEEP_BITS = 10
};

typedef struct Split {
    MoTechGpuGl *gl;
    const MoTechGpuApi *api;
    MoTechViewportCell cells[VIEWS];
    MoTechGpuVertex vertices[(size_t)DRAWS * CORNERS];
    MoTechGpuDraw draws[DRAWS];
    MoTechGpuCommand passes[PASSES];
    NullGlCounts counts; /* of the last step */
    uint64_t digest;
} Split;

/** Cuts the picture into its views. */
static bool cut_views(MoTechViewportCell cells[VIEWS]) {
    const MoTechViewportGridSpec spec = {
        .area = {0, 0, NULL_GL_WIDTH, NULL_GL_HEIGHT}, .count = VIEWS, .cell_aspect = 1.0f};
    MoTechViewportGridLayout layout;
    return motech_viewport_grid_plan(&spec, &layout) == MOTECH_OK &&
           motech_viewport_grid_fill(&layout, cells, VIEWS) == MOTECH_OK;
}

static MoTechGpuPipeline pipeline_of(const MoTechViewportCell *cell, uint32_t draw) {
    const uint32_t clear = draw / PIPELINE_RUN % 2;
    const uint32_t texture = (draw - draw / TEXTURE_RUN) % TEXTURES;
    const MoTechViewportPixels box = cell->scissor;
    return (MoTechGpuPipeline){
        .one = 1.0f,
        .blend = {.enabled = clear,
                  .source = MOTECH_GPU_FACTOR_SOURCE_ALPHA,
                  .destination = MOTECH_GPU_FACTOR_ONE_MINUS_SOURCE_ALPHA,
                  .source_scale = 1.0f},
        .depth_test = 1,
        .depth_compare = MOTECH_GPU_COMPARE_GREATER_EQUAL,
        .depth_write = 1 - clear,
        .color_mask = 15,
        .textured = 1,
        .sampler = {.texture = FIRST_TEXTURE + texture, .linear = 1, .uv_scale = 1.0f},
        .scissor = {box.px_x, box.px_y, box.px_w, box.px_h}};
}

static void fill_vertices(Split *s) {
    uint32_t seed = 5;
    for (size_t i = 0; i < sizeof s->vertices / sizeof s->vertices[0]; i++) {
        constexpr uint32_t STEPS = 1u << KEEP_BITS;
        const float x = (float)(bench_next(&seed) % STEPS) / (float)STEPS;
        const float y = (float)(bench_next(&seed) % STEPS) / (float)STEPS;
        s->vertices[i] = (MoTechGpuVertex){.x = x * (float)NULL_GL_WIDTH,
                                           .y = y * (float)NULL_GL_HEIGHT,
                                           .z = 0.5f,
                                           .w = 1.0f,
                                           .s = x,
                                           .t = y,
                                           .q = 1.0f,
                                           .r = 1.0f,
                                           .g = x,
                                           .b = y,
                                           .a = 1.0f,
                                           .fog = 1.0f};
    }
}

/** Shares the draws over the passes and the passes over the views, in order. */
static void fill_passes(Split *s) {
    constexpr uint32_t OF_VIEW = PASSES / VIEWS;
    for (uint32_t p = 0; p < PASSES; p++) {
        const uint32_t first = p * DRAWS / PASSES;
        const uint32_t end = (p + 1) * DRAWS / PASSES;
        for (uint32_t d = first; d < end; d++) {
            s->draws[d] =
                (MoTechGpuDraw){pipeline_of(&s->cells[p / OF_VIEW], d), d * CORNERS, CORNERS};
        }
        s->passes[p] = (MoTechGpuCommand){.kind = MOTECH_GPU_PASS,
                                          .as.pass = {.color = TARGET,
                                                      .depth = TARGET,
                                                      .clears_color = p == 0,
                                                      .clears_depth = p == 0,
                                                      .draws = &s->draws[first],
                                                      .draw_count = end - first}};
    }
}

static bool replay(const Split *s, const MoTechGpuCommand *commands, size_t count) {
    const MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), commands, count, s->vertices,
                                sizeof s->vertices / sizeof s->vertices[0]};
    return s->api->replay(s->api->self, &list) == MOTECH_OK;
}

static bool make_surfaces(const Split *s) {
    MoTechGpuCommand commands[1 + TEXTURES] = {
        {.kind = MOTECH_GPU_CREATE_TARGET,
         .as.target = {TARGET, NULL_GL_WIDTH, NULL_GL_HEIGHT, 1}}};
    for (uint32_t i = 0; i < TEXTURES; i++) {
        commands[1 + i] =
            (MoTechGpuCommand){.kind = MOTECH_GPU_CREATE_TEXTURE,
                               .as.texture = {FIRST_TEXTURE + i, TEXTURE_SIDE, TEXTURE_SIDE, 1}};
    }
    return replay(s, commands, 1 + TEXTURES);
}

static void close_split(void *state) {
    Split *s = state;
    motech_gpu_gl_destroy(s->gl);
    free(s);
}

static void *open_split(const BenchLoad *load) {
    Split *s = calloc(1, sizeof *s);
    if (!s) {
        return nullptr;
    }
    const MoTechGlHost host = null_gl_host(load->variant);
    char error[256] = {0};
    s->digest = BENCH_DIGEST;
    fill_vertices(s);
    bool good = cut_views(s->cells);
    fill_passes(s);
    good = good && motech_gpu_gl_create(&host, &s->gl, error, sizeof error) == MOTECH_OK;
    s->api = motech_gpu_gl_api(s->gl);
    if (!good || !make_surfaces(s)) {
        close_split(s);
        return nullptr;
    }
    return s;
}

static bool step_split(void *state, uint32_t) {
    Split *s = state;
    null_gl_reset();
    const bool good = replay(s, s->passes, PASSES);
    s->counts = null_gl_counts();
    s->digest = bench_mix(s->digest, &s->counts, sizeof s->counts);
    return good;
}

static bool finish_split(void *state, BenchFacts *facts) {
    const Split *s = state;
    *facts = (BenchFacts){.digest = s->digest,
                          .counters = {{"views", VIEWS},
                                       {"passes", PASSES},
                                       {"draws_recorded", DRAWS},
                                       {"gl_calls", s->counts.calls},
                                       {"gl_draws", s->counts.draws},
                                       {"gl_state_changes", s->counts.state_changes},
                                       {"gl_texture_binds", s->counts.texture_binds},
                                       {"gl_buffer_bytes", s->counts.buffer_bytes}}};
    return true;
}

typedef struct Lit {
    MoTechLight lights[LIGHTS];
    MoTechShadowCaster actors[ACTORS];
    MoTechVec3 eyes[VIEWS];
    MoTechLevelLight level;
    MoTechShadowPlan plans[ACTORS];
    MoTechLightRow rows[LIGHTS];
    uint64_t digest;
} Lit;

/** A number from -1 to 1. */
static float spread(uint32_t *seed) {
    constexpr uint32_t STEPS = 1u << KEEP_BITS;
    return (float)(bench_next(seed) % (2 * STEPS)) / (float)STEPS - 1.0f;
}

static void *open_lit(const BenchLoad *) {
    Lit *l = calloc(1, sizeof *l);
    if (!l) {
        return nullptr;
    }
    constexpr float ROOM = 20.0f; /* half the side of the level in metres */
    uint32_t seed = 9;
    l->digest = BENCH_DIGEST;
    l->level = (MoTechLevelLight){.rim_direction = {0, -1, 0}, .exposure = 1.0f, .ceiling = 1.0f};
    if (!motech_light_style_get(MOTECH_LIGHT_STYLE_AUTHENTIC_DARK, &l->level.style)) {
        free(l);
        return nullptr;
    }
    for (uint32_t i = 0; i < LIGHTS; i++) {
        l->lights[i] =
            (MoTechLight){.type = i < SUNS ? MOTECH_LIGHT_DIRECTIONAL : MOTECH_LIGHT_POINT,
                          .position = {spread(&seed) * ROOM, 4.0f, spread(&seed) * ROOM},
                          .direction = {0.3f, -1.0f, 0.2f},
                          .color = {1, 1, 1},
                          .intensity = 20.0f,
                          .attenuation = motech_attenuation_inverse_square(15.0f),
                          .source_radius = 0.05f};
    }
    for (uint32_t i = 0; i < VIEWS; i++) {
        l->eyes[i] = motech_vec3(spread(&seed) * ROOM, 1.7f, spread(&seed) * ROOM);
    }
    return l;
}

/** Moves the actors, plans each on its own as a title with walls does, and packs every light. */
static bool step_lit(void *state, uint32_t step) {
    Lit *l = state;
    uint32_t seed = step + 1;
    MoTechViewportCell cells[VIEWS];
    bool good = cut_views(cells);
    for (uint32_t i = 0; good && i < ACTORS; i++) {
        l->actors[i] =
            (MoTechShadowCaster){.center = {spread(&seed) * 20.0f, 0.9f, spread(&seed) * 20.0f},
                                 .radius = 1.0f,
                                 .id = i,
                                 .half = {0.4f, 0.9f, 0.4f}};
        const MoTechShadowRequest request = {.lights = l->lights,
                                             .casters = &l->actors[i],
                                             .eyes = l->eyes,
                                             .light_count = LIGHTS,
                                             .caster_count = 1,
                                             .eye_count = VIEWS,
                                             .budget = {.atlas_side = 2048,
                                                        .tile_side_max = 256,
                                                        .tile_side_min = 256,
                                                        .tile_count = TILES_EACH,
                                                        .tiles_per_caster = TILES_EACH,
                                                        .throw_length = 3.0f}};
        good = motech_shadow_plan(&request, &l->plans[i]) == MOTECH_OK;
    }
    for (uint32_t i = 0; good && i < LIGHTS; i++) {
        good =
            motech_light_pack(&l->lights[i], i, &l->level, &l->plans[0], &l->rows[i]) == MOTECH_OK;
    }
    /* one actor for each picture, so the digest takes little of the time */
    const MoTechShadowPlan *plan = &l->plans[step % ACTORS];
    l->digest = bench_mix(l->digest, plan->tiles, plan->tile_count * sizeof plan->tiles[0]);
    l->digest = bench_mix(l->digest, &l->rows[step % LIGHTS], sizeof l->rows[0]);
    return good;
}

static bool finish_lit(void *state, BenchFacts *facts) {
    const Lit *l = state;
    *facts = (BenchFacts){.digest = l->digest,
                          .counters = {{"views", VIEWS}, {"actors", ACTORS}, {"lights", LIGHTS}}};
    return true;
}

static const BenchLoad LOADS[] = {{.name = "split.list",
                                   .threads = 1,
                                   .steps = 100,
                                   .rounds = 20,
                                   .smoke_steps = 1,
                                   .variant = MOTECH_GL_ES_30,
                                   .open = open_split,
                                   .step = step_split,
                                   .finish = finish_split,
                                   .close = close_split},
                                  {.name = "split.light",
                                   .threads = 1,
                                   .steps = 100,
                                   .rounds = 40,
                                   .smoke_steps = 2,
                                   .open = open_lit,
                                   .step = step_lit,
                                   .finish = finish_lit,
                                   .close = free}};

const BenchGroup BENCH_SPLIT = {"split", LOADS, sizeof LOADS / sizeof LOADS[0]};
