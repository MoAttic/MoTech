#include "check.h"
#include "pixels.h"
#include "tiny.h"
#include "tiny_clock.h"

enum { SIDE = 4, STAGES = 2 };

/* A scene of one color a frame, which fails at a chosen frame. */
typedef struct Fake {
    uint32_t pixels[SIDE * SIDE];
    uint32_t drawn;
    uint32_t fail_at; /* the frame that fails, one past the last for none */
    uint32_t taken;   /* the first pixel that the sink got */
} Fake;

static const uint32_t *fake_draw(void *self, uint32_t frame) {
    Fake *fake = self;
    fake->drawn++;
    for (size_t i = 0; i < SIDE * SIDE; i++) {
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
    return (MoTechTinyScene){fake, fake_draw, fake_triangles, fake_stages};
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
    uint32_t first[SIDE * SIDE];
    for (size_t i = 0; i < SIDE * SIDE; i++) {
        first[i] = MOTECH_PIXEL_BLACK;
    }
    const uint64_t hash = motech_pixels_hash(MOTECH_PIXELS_HASH, first, SIDE * SIDE);
    CHECK_EQ(result.pictures, motech_pixels_hash(hash, fake.pixels, SIDE * SIDE));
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
    check_report();
    return test_finish();
}
