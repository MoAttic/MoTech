#include "check.h"
#include "motech/engine.h"
#include "motech/gpu.h"
#include "motech/profiler.h"

/*
 * The profiler seam. A build with the seam proves that the engine and the GPU module send exact
 * zones, frames and render counts to the bound table. A build without it proves that every macro is
 * an empty expression that never evaluates its arguments.
 */

#if MOTECH_PROFILE

enum { ZONES_MAX = 8, SIDE = 8 };

/** The sums of one zone in the test profiler. */
typedef struct Zone {
    const MoTechProfileSite *site;
    uint64_t count, ns, began;
} Zone;

/** A profiler that adds up what it hears on a clock that the test moves. */
typedef struct Heard {
    uint64_t now;
    Zone zones[ZONES_MAX];
    size_t zone_count;
    uint64_t counters[MOTECH_PROFILE_COUNTER_COUNT];
    uint64_t arena_used, arena_capacity, gpu_ns, frames;
    const void *stack;
    const void *sent, *taken;
    uint64_t pass_start, pass_ns;
} Heard;

static Heard g_heard;

static Zone *zone_of(const MoTechProfileSite *site) {
    for (size_t i = 0; i < g_heard.zone_count; i++) {
        if (g_heard.zones[i].site == site) {
            return &g_heard.zones[i];
        }
    }
    CHECK(g_heard.zone_count < ZONES_MAX);
    Zone *fresh = &g_heard.zones[g_heard.zone_count % ZONES_MAX];
    g_heard.zone_count++;
    *fresh = (Zone){.site = site};
    return fresh;
}

static const Zone *zone_named(const char *name) {
    static const MoTechProfileSite nowhere = {.name = "missing"};
    static const Zone missing = {.site = &nowhere};
    for (size_t i = 0; i < g_heard.zone_count; i++) {
        if (strcmp(g_heard.zones[i].site->name, name) == 0) {
            return &g_heard.zones[i];
        }
    }
    return &missing;
}

static void on_begin(void *self, const MoTechProfileSite *site) {
    CHECK(self == &g_heard);
    zone_of(site)->began = g_heard.now;
}

static void on_end(void *self, const MoTechProfileSite *site) {
    CHECK(self == &g_heard);
    Zone *zone = zone_of(site);
    zone->count++;
    zone->ns += g_heard.now - zone->began;
}

static void on_count(void *self, uint32_t counter, uint64_t amount) {
    CHECK(self == &g_heard && counter < MOTECH_PROFILE_COUNTER_COUNT);
    if (counter < MOTECH_PROFILE_COUNTER_COUNT) {
        g_heard.counters[counter] += amount;
    }
}

static void on_arena(void *self, const MoTechProfileSite *site, uint64_t used, uint64_t capacity) {
    CHECK(self == &g_heard && site->tag == MOTECH_PROFILE_TAG_PACK);
    g_heard.arena_used += used;
    g_heard.arena_capacity = capacity;
}

static void on_gpu_time(void *self, uint64_t ns) {
    CHECK(self == &g_heard);
    g_heard.gpu_ns += ns;
}

static void on_frame_end(void *self) {
    CHECK(self == &g_heard);
    g_heard.frames++;
}

static void on_stack(void *self, const void *stack) {
    CHECK(self == &g_heard);
    g_heard.stack = stack;
}

static uint64_t on_now(void *self) {
    CHECK(self == &g_heard);
    return g_heard.now;
}

static void on_send(void *self, const void *key) {
    CHECK(self == &g_heard);
    g_heard.sent = key;
}

static void on_take(void *self, const MoTechProfileSite *site, const void *key) {
    CHECK(self == &g_heard && strcmp(site->name, "Job Take") == 0);
    g_heard.taken = key;
}

static void on_gpu_pass(void *self, const MoTechProfileSite *site, uint64_t start_ns, uint64_t ns) {
    CHECK(self == &g_heard && strcmp(site->name, "Shadow Pass") == 0);
    g_heard.pass_start = start_ns;
    g_heard.pass_ns = ns;
}

static const MoTechProfilerApi HEARING = {.table = MOTECH_TABLE_HEADER(MoTechProfilerApi),
                                          .self = &g_heard,
                                          .zone_begin = on_begin,
                                          .zone_end = on_end,
                                          .count = on_count,
                                          .arena = on_arena,
                                          .gpu_time = on_gpu_time,
                                          .frame_end = on_frame_end,
                                          .stack = on_stack,
                                          .now = on_now,
                                          .send = on_send,
                                          .take = on_take,
                                          .gpu_pass = on_gpu_pass};

/* Each callback is mandatory on its own. */
static void test_every_callback(void) {
    MoTechProfilerApi bad[11];
    constexpr size_t count = sizeof(bad) / sizeof(bad[0]);
    for (size_t i = 0; i < count; i++) {
        bad[i] = HEARING;
    }
    bad[0].zone_begin = nullptr;
    bad[1].zone_end = nullptr;
    bad[2].count = nullptr;
    bad[3].arena = nullptr;
    bad[4].gpu_time = nullptr;
    bad[5].frame_end = nullptr;
    bad[6].stack = nullptr;
    bad[7].now = nullptr;
    bad[8].send = nullptr;
    bad[9].take = nullptr;
    bad[10].gpu_pass = nullptr;
    for (size_t i = 0; i < count; i++) {
        CHECK_EQ(motech_profile_api_check(&bad[i]), MOTECH_ERR_CONTRACT);
    }
    CHECK_EQ(motech_profile_unbind(nullptr), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_profile_unbind(&HEARING), MOTECH_ERR_NOT_FOUND);
}

/* After an unbind no mark arrives, and the table binds again. */
static void test_rebind(void) {
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_INDICES, 1);
    MOTECH_PROFILE_GPU_TIME(1);
    MOTECH_PROFILE_STACK(nullptr);
    compile_for(5, MOTECH_PROFILE_SHADER);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_SHADER_CREATES], 2u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_INDICES], 0u);
    CHECK_EQ(g_heard.gpu_ns, 77u);
    CHECK(g_heard.stack == &g_heard);
    CHECK_EQ(motech_profile_unbind(&HEARING), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_profile_bind(&HEARING), MOTECH_OK);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_INDICES, UINT64_MAX);
    MOTECH_PROFILE_STACK(nullptr);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_INDICES], UINT64_MAX);
    CHECK(g_heard.stack == nullptr);
    CHECK_EQ(motech_profile_unbind(&HEARING), MOTECH_OK);
}

static void test_binding(void) {
    MoTechProfilerApi bad = HEARING;
    CHECK_EQ(motech_profile_api_check(nullptr), MOTECH_ERR_INVALID);
    bad.table.struct_size = (uint32_t)offsetof(MoTechProfilerApi, gpu_pass);
    CHECK_EQ(motech_profile_bind(&bad), MOTECH_ERR_CONTRACT);
    bad = HEARING;
    bad.frame_end = nullptr;
    CHECK_EQ(motech_profile_bind(&bad), MOTECH_ERR_CONTRACT);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1); /* no profiler, so nobody hears it */
    CHECK_EQ(motech_profile_bind(&HEARING), MOTECH_OK);
    CHECK_EQ(motech_profile_bind(&HEARING), MOTECH_ERR_EXISTS);
    CHECK_EQ(motech_profile_unbind(&bad), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_DRAWS], 0u);
}

/* A game whose tick takes 700 and whose picture takes 50. */

static int game_init(void *self, const MoTechHost *host) {
    (void)self;
    return host ? MOTECH_OK : MOTECH_ERR_INVALID;
}

static void game_shutdown(void *self) {
    (void)self;
}

static void game_tick(void *self, double fixed_dt) {
    (void)self;
    (void)fixed_dt;
    g_heard.now += 700;
}

static void game_render(void *self, double alpha) {
    (void)self;
    (void)alpha;
    g_heard.now += 50;
}

static void game_on_input(void *self, const MoTechInputEvent *event) {
    (void)self;
    (void)event;
}

static void game_reseed(void *self, uint64_t seed) {
    (void)self;
    (void)seed;
}

static int game_state(void *self, MoTechStateSet *out) {
    (void)self;
    out->count = 0;
    return MOTECH_OK;
}

static void game_on_event(void *self, const MoTechTickEvent *event) {
    (void)self;
    (void)event;
}

static void test_engine_zones(void) {
    static const MoTechGameModApi game = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                                          .init = game_init,
                                          .tick = game_tick,
                                          .render = game_render,
                                          .on_input = game_on_input,
                                          .shutdown = game_shutdown,
                                          .reseed = game_reseed,
                                          .state = game_state,
                                          .on_event = game_on_event};
    const MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                                   .kind = MOTECH_PLUGIN_GAMEMOD,
                                   .api_size = (uint32_t)sizeof game,
                                   .name = "game",
                                   .api = &game};
    MoTechEngine *engine = motech_engine_create(nullptr);
    CHECK(engine != nullptr);
    CHECK_EQ(motech_engine_register_plugin(engine, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(engine), MOTECH_OK);
    const double step = motech_engine_fixed_dt(engine);
    CHECK_EQ(motech_engine_advance(engine, step), 1);
    CHECK_EQ(motech_engine_advance(engine, 2.0 * step), 2);
    motech_engine_destroy(engine);
    CHECK_EQ(zone_named("Tick Run")->count, 3u);
    CHECK_EQ(zone_named("Tick Run")->ns, 2100u);
    CHECK_EQ(zone_named("Tick Run")->site->tag, (uint32_t)MOTECH_PROFILE_TAG_GAME);
    CHECK_EQ(zone_named("Frame Render")->count, 2u);
    CHECK_EQ(zone_named("Frame Render")->ns, 100u);
    CHECK_EQ(g_heard.frames, 2u);
}

/** A pipeline that draws opaque triangles over everything. */
static MoTechGpuPipeline plain_pipeline(void) {
    return (MoTechGpuPipeline){
        .one = 1.0f, .color_mask = 0xfu, .scissor = {.width = SIDE, .height = SIDE}};
}

static void test_render_counts(void) {
    static uint32_t pixels[4 * 2];
    MoTechGpuVertex vertices[9] = {0};
    for (size_t i = 0; i < sizeof vertices / sizeof vertices[0]; i++) {
        vertices[i].w = 1.0f;
    }
    const MoTechGpuDraw draws[] = {
        {.first_vertex = 0, .vertex_count = 3, .pipeline = plain_pipeline()},
        {.first_vertex = 3, .vertex_count = 6, .pipeline = plain_pipeline()}};
    const MoTechGpuCommand commands[] = {
        {.kind = MOTECH_GPU_CREATE_TARGET,
         .as.target = {.target = 1, .width = SIDE, .height = SIDE}},
        {.kind = MOTECH_GPU_CREATE_TEXTURE,
         .as.texture = {.texture = 2, .width = SIDE, .height = SIDE, .levels = 1}},
        {.kind = MOTECH_GPU_UPLOAD_TEXTURE,
         .as.upload = {.name = 2,
                       .rect = {.width = 4, .height = 2},
                       .pixels = pixels,
                       .pixel_count = sizeof pixels / sizeof pixels[0]}},
        {.kind = MOTECH_GPU_PASS,
         .as.pass = {.color = 1, .clears_color = 1, .draws = draws, .draw_count = 2}},
        {.kind = MOTECH_GPU_COPY_TARGET,
         .as.copy = {.target = 1, .texture = 2, .rect = {.width = SIDE, .height = SIDE}}}};
    const MoTechGpuList list = {.table = MOTECH_TABLE_HEADER(MoTechGpuList),
                                .commands = commands,
                                .command_count = sizeof commands / sizeof commands[0],
                                .vertices = vertices,
                                .vertex_count = sizeof vertices / sizeof vertices[0]};
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    const MoTechGpuApi *gpu = motech_gpu_soft_api(soft);
    CHECK_EQ(gpu->replay(gpu->self, &list), MOTECH_OK);
    /* the names are taken now, so this replay fails and draws nothing, and its zone still ends */
    CHECK_EQ(gpu->replay(gpu->self, &list), MOTECH_ERR_EXISTS);
    motech_gpu_soft_destroy(soft);
    CHECK_EQ(zone_named("List Replay")->count, 2u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_PASSES], 1u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_CLEARS], 1u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_DRAWS], 2u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_VERTICES], 9u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_PIPELINE_CHANGES], 2u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_COPIES], 1u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_TEXTURE_BYTES], sizeof pixels);
}

/** Compiles one thing that takes some time. */
static void compile_for(uint64_t ns, uint32_t bits) {
    MOTECH_PROFILE_COMPILE_BEGIN(compile_zone, "Pipeline Compile", MOTECH_PROFILE_TAG_GPU);
    g_heard.now += ns;
    MOTECH_PROFILE_COMPILE_END(compile_zone, bits);
}

/* A compile counts what it made, whether a cache had it, and its time. */
static void test_compiles(void) {
    compile_for(900, MOTECH_PROFILE_PIPELINE);
    compile_for(30, MOTECH_PROFILE_PIPELINE | MOTECH_PROFILE_WARM);
    compile_for(200, MOTECH_PROFILE_SHADER);
    compile_for(7, MOTECH_PROFILE_SHADER | MOTECH_PROFILE_WARM);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_PIPELINE_CREATES], 2u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_SHADER_CREATES], 2u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_COLD_COMPILES], 2u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_WARM_COMPILES], 2u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_COLD_COMPILE_NS], 1100u);
    CHECK_EQ(g_heard.counters[MOTECH_PROFILE_WARM_COMPILE_NS], 37u);
    CHECK_EQ(zone_named("Pipeline Compile")->count, 4u);
    CHECK_EQ(zone_named("Pipeline Compile")->ns, 1137u);
}

/* A handoff and a pass of the GPU arrive with what they were given. */
static void test_handoff_and_pass(void) {
    static const MoTechProfileSite pass = {"Shadow Pass",          "src/a.c",           1,
                                           MOTECH_PROFILE_TAG_GPU, MOTECH_PROFILE_WALL, 0};
    MOTECH_PROFILE_SEND(&pass);
    CHECK(g_heard.sent == &pass && g_heard.taken == nullptr);
    MOTECH_PROFILE_TAKE("Job Take", MOTECH_PROFILE_TAG_GAME, &pass);
    CHECK(g_heard.taken == &pass);
    motech_profile_gpu_pass(&pass, 40, 2);
    CHECK_EQ(g_heard.pass_start, 40u);
    CHECK_EQ(g_heard.pass_ns, 2u);
}

static void test_other_marks(void) {
    MOTECH_PROFILE_ARENA("Pack Arena", MOTECH_PROFILE_TAG_PACK, 100, 4096);
    MOTECH_PROFILE_ARENA("Pack Arena", MOTECH_PROFILE_TAG_PACK, 28, 4096);
    MOTECH_PROFILE_GPU_TIME(77);
    MOTECH_PROFILE_STACK(&g_heard);
    CHECK_EQ(g_heard.arena_used, 128u);
    CHECK_EQ(g_heard.arena_capacity, 4096u);
    CHECK_EQ(g_heard.gpu_ns, 77u);
    CHECK(g_heard.stack == &g_heard);
    CHECK_EQ(motech_profile_unbind(&HEARING), MOTECH_OK);
    MOTECH_PROFILE_FRAME_END();
    CHECK_EQ(g_heard.frames, 2u);
}

int main(void) {
    test_begin();
    test_every_callback();
    test_binding();
    test_engine_zones();
    test_render_counts();
    test_compiles();
    test_handoff_and_pass();
    test_other_marks();
    test_rebind();
    return test_finish();
}

#else

#define TEXT_OF(...) #__VA_ARGS__
#define EXPANDED(...) TEXT_OF(__VA_ARGS__)

int main(void) {
    test_begin();
    static const char nothing[] = "((void)0)";
    CHECK_STR(EXPANDED(MOTECH_PROFILE_BEGIN(zone, "Tick Run", 1, 1)), nothing);
    CHECK_STR(EXPANDED(MOTECH_PROFILE_END(zone)), nothing);
    CHECK_STR(EXPANDED(MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1)), nothing);
    CHECK_STR(EXPANDED(MOTECH_PROFILE_ARENA("Pack Arena", 1, 2, 3)), nothing);
    CHECK_STR(EXPANDED(MOTECH_PROFILE_GPU_TIME(1)), nothing);
    CHECK_STR(EXPANDED(MOTECH_PROFILE_FRAME_END()), nothing);
    CHECK_STR(EXPANDED(MOTECH_PROFILE_STACK(nullptr)), nothing);
    CHECK_STR(EXPANDED(MOTECH_PROFILE_COMPILE_BEGIN(zone, "Shader Compile", 1)), nothing);
    CHECK_STR(EXPANDED(MOTECH_PROFILE_COMPILE_END(zone, 1)), nothing);
    CHECK_STR(EXPANDED(MOTECH_PROFILE_SEND(nullptr)), nothing);
    CHECK_STR(EXPANDED(MOTECH_PROFILE_TAKE("Job Take", 1, nullptr)), nothing);
    /* an argument that would not even compile proves that no macro evaluates one */
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, no_such_name++);
    MOTECH_PROFILE_ARENA(no_such_name, no_such_name, no_such_name, no_such_name);
    MOTECH_PROFILE_GPU_TIME(no_such_name);
    MOTECH_PROFILE_STACK(no_such_name);
    MOTECH_PROFILE_COMPILE_BEGIN(no_such_name, no_such_name, no_such_name);
    MOTECH_PROFILE_COMPILE_END(no_such_name, no_such_name);
    MOTECH_PROFILE_SEND(no_such_name);
    MOTECH_PROFILE_TAKE(no_such_name, no_such_name, no_such_name);
    return test_finish();
}

#endif
