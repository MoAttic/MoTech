#include "check.h"
#include "pixels.h"
#include "tiny.h"
#include "tiny_clock.h"

static constexpr uint32_t SIDE = 4;
static constexpr size_t PIXELS = 16;
static constexpr size_t STAGES = 2;

/* A scene of one color a frame, which fails at a chosen frame. */
typedef struct Fake {
    uint32_t pixels[PIXELS];
    uint32_t drawn;
    uint32_t fail_at; /* the frame that fails, one past the last for none */
    uint32_t taken;   /* the first pixel that the sink got */
} Fake;

static const uint32_t *fake_draw(void *self, uint32_t frame) {
    Fake *fake = self;
    fake->drawn++;
    for (size_t i = 0; i < PIXELS; i++) {
        fake->pixels[i] = MOTECH_PIXEL_BLACK + frame;
    }
    return frame == fake->fail_at ? nullptr : fake->pixels;
}

static size_t fake_triangles(void *self) {
    const Fake *fake = self;
    return fake->drawn;
}

/* Each frame spends 3 ms in the first stage and 1 ms in the second one. */
static void fake_stages(void *self, MoTechTinyStages *sum) {
    (void)self;
    sum->ns[0] += 3000000u;
    sum->ns[1] += 1000000u;
}

static bool fake_take(void *self, const uint32_t *pixels, uint32_t width, uint32_t height) {
    Fake *fake = self;
    fake->taken = pixels[0];
    return width == SIDE && height == SIDE;
}

static MoTechTinyHost steady_host(void) {
    return motech_tiny_clock_host(&(MoTechTinyClock){
        .now_step_ns = 10000000u, .cpu_step_ns = 8000000u, .peak_bytes = 32u << 20u, .load = 1.5});
}

static MoTechTinyScene scene_of(Fake *fake) {
    return (MoTechTinyScene){
        .self = fake, .draw = fake_draw, .triangles = fake_triangles, .add_stages = fake_stages};
}

static uint64_t shown_ns(void *self) {
    (void)self;
    return 20000000u;
}

static uint64_t gpu_ns(void *self) {
    (void)self;
    return 2000000u;
}

static void check_sum(void) {
    /* 200 frames: 198 of 10 ms, one of 20 ms and one of 30 ms. */
    uint64_t frames[200];
    for (size_t i = 0; i < 200u; i++) {
        frames[i] = 10000000u;
    }
    frames[50] = 20000000u;
    frames[120] = 30000000u;
    MoTechTinyNumbers n;
    CHECK(motech_tiny_sum(frames, 200, &n) && n.frames == 200);
    CHECK_NEAR(n.least_fps, 1000.0 / 30.0, 1e-6);
    CHECK_NEAR(n.average_fps, 200.0 * 1000.0 / 2030.0, 1e-6);
    CHECK_NEAR(n.low_fps, 1000.0 / 25.0, 1e-6);
    CHECK_NEAR(n.p50_ms, 10.0, 1e-6);
    CHECK_NEAR(n.p99_ms, 20.0, 1e-6);
    CHECK(!motech_tiny_sum(frames, 0, &n));
}

static void check_run(void) {
    Fake fake = {.fail_at = 3};
    const MoTechTinyScene scene = scene_of(&fake);
    const MoTechTinyHost host = steady_host();
    const MoTechTinyRun run = {.frames = 3, .warm = 1, .width = SIDE, .height = SIDE};
    const MoTechTinySink sink = {fake_take, &fake};
    MoTechTinyResult result;
    CHECK(motech_tiny_run(&run, &host, &scene, &sink, &result));
    CHECK_EQ(result.numbers.frames, 2u);
    CHECK_NEAR(result.numbers.p50_ms, 10.0, 1e-6);
    CHECK_NEAR(result.numbers.cpu_ms, 8.0, 1e-6);
    CHECK_NEAR(result.numbers.peak_mib, 32.0, 1e-6);
    CHECK_NEAR(result.numbers.load, 1.5, 1e-6);
    CHECK_EQ(result.numbers.stage_count, 0u);
    CHECK_EQ(result.triangles, 3u);
    CHECK_EQ(fake.taken, MOTECH_PIXEL_BLACK + 2u);
    /* The hash is over the first and the last picture. */
    uint32_t first[PIXELS];
    for (size_t i = 0; i < PIXELS; i++) {
        first[i] = MOTECH_PIXEL_BLACK;
    }
    const uint64_t hash = motech_pixels_hash(MOTECH_PIXELS_HASH, first, PIXELS);
    CHECK_EQ(result.pictures, motech_pixels_hash(hash, fake.pixels, PIXELS));
}

static void check_stages(void) {
    Fake fake = {.fail_at = 3};
    const MoTechTinyScene scene = scene_of(&fake);
    const MoTechTinyHost host = steady_host();
    const MoTechTinyRun run = {
        .frames = 3, .warm = 1, .width = SIDE, .height = SIDE, .stage_count = STAGES};
    MoTechTinyResult result;
    CHECK(motech_tiny_run(&run, &host, &scene, nullptr, &result));
    CHECK_EQ(result.numbers.stage_count, STAGES);
    CHECK_NEAR(result.numbers.stage_ms[0], 3.0, 1e-6);
    CHECK_NEAR(result.numbers.stage_ms[1], 1.0, 1e-6);
}

static void check_refusals(void) {
    Fake fake = {.fail_at = 1};
    MoTechTinyScene scene = scene_of(&fake);
    const MoTechTinyHost host = steady_host();
    MoTechTinyRun run = {.frames = 3, .warm = 1, .width = SIDE, .height = SIDE};
    MoTechTinyResult result;
    CHECK(!motech_tiny_run(&run, &host, &scene, nullptr, &result)); /* a frame failed */
    fake.fail_at = 3;
    run.warm = 3;
    CHECK(!motech_tiny_run(&run, &host, &scene, nullptr, &result));
    run.warm = 1;
    run.height = 0;
    CHECK(!motech_tiny_run(&run, &host, &scene, nullptr, &result));
    run.height = SIDE;
    run.stage_count = MOTECH_TINY_STAGES_MOST + 1u;
    CHECK(!motech_tiny_run(&run, &host, &scene, nullptr, &result));
    run.stage_count = STAGES;
    scene.add_stages = nullptr;
    CHECK(!motech_tiny_run(&run, &host, &scene, nullptr, &result));
    run.stage_count = 0;
    const MoTechTinyHost none = {0};
    CHECK(!motech_tiny_run(&run, &none, &scene, nullptr, &result));
}

/* A game with its own frame time and a GPU, on a host that knows no memory and no load. */
static void check_optional(void) {
    Fake fake = {.fail_at = 3};
    MoTechTinyScene scene = scene_of(&fake);
    scene.frame_ns = shown_ns;
    scene.gpu_ns = gpu_ns;
    MoTechTinyHost host = steady_host();
    host.peak_bytes = nullptr;
    host.load = nullptr;
    MoTechTinyRun run = {.frames = 3, .warm = 1, .width = SIDE, .height = SIDE};
    MoTechTinyResult result;
    CHECK(motech_tiny_run(&run, &host, &scene, nullptr, &result));
    CHECK_NEAR(result.numbers.p50_ms, 20.0, 1e-6);
    CHECK(result.numbers.has_gpu && !result.numbers.has_peak && !result.numbers.has_load);
    CHECK_NEAR(result.numbers.gpu_ms, 2.0, 1e-6);
    CHECK(!result.numbers.within_budget);
    char text[512];
    CHECK(motech_tiny_report(&result.numbers, nullptr, text, sizeof text));
    CHECK(strstr(text, " gpu_ms=2.000 peak_ram_mib=unavailable load=unavailable\n") != nullptr);
}

/* The clock makes every frame take 8 ms of the processor. */
static void check_budget(void) {
    Fake fake = {.fail_at = 3};
    const MoTechTinyScene scene = scene_of(&fake);
    const MoTechTinyHost host = steady_host();
    MoTechTinyRun run = {
        .frames = 3, .warm = 1, .width = SIDE, .height = SIDE, .cpu_budget_ms = 8.0};
    MoTechTinyResult result;
    char text[512];
    CHECK(motech_tiny_run(&run, &host, &scene, nullptr, &result));
    CHECK(result.numbers.within_budget);
    run.cpu_budget_ms = 4.2;
    CHECK(motech_tiny_run(&run, &host, &scene, nullptr, &result));
    CHECK(!result.numbers.within_budget);
    CHECK(motech_tiny_report(&result.numbers, nullptr, text, sizeof text));
    CHECK(strstr(text, " gpu_ms=unavailable peak_ram_mib=32.00 load=1.50 cpu_budget_ms=4.200 "
                       "budget=fail\n") != nullptr);
    run.cpu_budget_ms = -1.0;
    CHECK(!motech_tiny_run(&run, &host, &scene, nullptr, &result));
}

static void check_report(void) {
    const MoTechTinyNumbers n = {.frames = 2, .stage_count = 1, .stage_ms = {0.25}};
    static const char *const names[] = {"clear"};
    char text[512];
    CHECK(!motech_tiny_report(&n, nullptr, text, sizeof text));
    CHECK(motech_tiny_report(&n, names, text, sizeof text));
    CHECK(strstr(text, "benchmark: frames=2 ") != nullptr);
    CHECK(strstr(text, "stages_ms: clear=0.250\n") != nullptr);
    const size_t whole = strlen(text);
    CHECK(!motech_tiny_report(&n, names, text, whole));
    CHECK(motech_tiny_report(&n, names, text, whole + 1u));
}

int main(void) {
    test_begin();
    check_sum();
    check_run();
    check_stages();
    check_refusals();
    check_optional();
    check_budget();
    check_report();
    return test_finish();
}
