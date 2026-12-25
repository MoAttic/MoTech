#include "fake_game.h"
#include "weird.h"

/* Weird sizes and rates: 984 Hz, 37 Hz and 20000 by 10984, 1337 by 777, 419 by 1999. */

/* A booted game at one weird fixed rate, driven by a render of another rate, with no table. */
static void run_weird_rate(double fixed_hz, double render_hz, double seconds) {
    Env env;
    const Setup setup = {.fixed_hz = fixed_hz, .side = SMALL_SIDE, .physics = true};
    MoTechEngine *e = build(&env, &setup);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_NEAR(motech_tick_rate_hz(motech_engine_tick_rate(e)), fixed_hz, 1e-9);
    double frame_count = ceil(render_hz * seconds);
    uint64_t frames = (uint64_t)frame_count;
    double frame_dt = 1.0 / render_hz;
    static MoTechFrameSample samples[1];
    MoTechFrameRing ring;
    CHECK_EQ(motech_frame_ring_init(&ring, samples, 1, 1.0), MOTECH_OK);
    motech_engine_set_frame_ring(e, &ring);
    int stepped = 0;
    for (uint64_t f = 0; f < frames; f++) {
        const int ran = motech_engine_advance(e, frame_dt);
        CHECK(ran >= 0);
        stepped += ran;
        CHECK(env.game.alpha >= 0.0 && env.game.alpha < 1.0);
        MoTechFrameSample got = {0};
        CHECK_EQ(motech_frame_ring_sample(&ring, 0, &got), MOTECH_OK);
        CHECK_EQ(got.ticks, (uint32_t)ran);
        CHECK_EQ(got.alpha, env.game.alpha);
        CHECK_EQ(got.seconds, frame_dt);
    }
    CHECK_EQ(stepped, env.game.ticks);
    CHECK_EQ(motech_engine_tick_count(e), (uint64_t)env.game.ticks);
    CHECK_EQ(ring.frames, frames);
    /* the clock is exact to a nanosecond, far below a millionth of a tick at these rates */
    double due = (double)frames * frame_dt * fixed_hz;
    CHECK((double)env.game.ticks >= floor(due - 1e-5));
    CHECK((double)env.game.ticks <= floor(due + 1e-5));
    CHECK_NEAR(env.game.tick_dt * fixed_hz, 1.0, 1e-12);
    CHECK_EQ((uint64_t)env.game.renders, frames);
    CHECK_EQ((uint64_t)env.game.frames_drawn, frames);
    teardown(&env);
}

/* A frame far longer than the step cap runs the cap, drops the rest and keeps no debt. */
static void run_spiral_guard(void) {
    enum { CAP = 8, FRAMES = 5 };
    Env env;
    const Setup setup = {.fixed_hz = WEIRD_HZ_HIGH, .side = SMALL_SIDE, .physics = true};
    MoTechEngine *e = build(&env, &setup);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    for (int f = 0; f < FRAMES; f++) {
        CHECK_EQ(motech_engine_advance(e, f == 0 ? 1.0 : 1.0 / WEIRD_HZ_LOW), CAP);
        CHECK_EQ(env.game.alpha, 0.0);
    }
    CHECK_EQ(env.game.ticks, CAP * FRAMES);
    CHECK_EQ(motech_engine_advance(e, 0.0), 0);

    /* a dt that is no length of time neither ticks nor renders */
    const double bad[] = {-1.0 / WEIRD_HZ_LOW, (double)NAN, (double)INFINITY};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_engine_advance(e, bad[i]), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(env.game.ticks, CAP * FRAMES);
    CHECK_EQ(env.game.renders, FRAMES + 1);
    teardown(&env);
}

/* What a run through several rates left behind. */
typedef struct Trace {
    int ticks;
    double alpha;
    double tick_dt;
    float head_y;
} Trace;

/* One booted game that moves through weird rates while it runs. */
static Trace run_rate_changes(void) {
    static const double rates[] = {984.0, 1.0, 37.0};
    Env env;
    const Setup setup = {.fixed_hz = WEIRD_HZ_LOW, .side = SMALL_SIDE, .physics = true};
    MoTechEngine *e = build(&env, &setup);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_EQ(motech_engine_set_tick_rate(e, (MoTechTickRate){0, MOTECH_NS_PER_SECOND}),
             MOTECH_ERR_INVALID);
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        CHECK_EQ(motech_engine_set_tick_rate(e, per_second(rates[i])), MOTECH_OK);
        /* the change applies with the next tick, which these frames are long enough to reach */
        CHECK(motech_engine_advance(e, 1.5) >= 1);
        CHECK(motech_engine_advance(e, 1.5) >= 1);
        CHECK(motech_tick_rate_equal(motech_engine_tick_rate(e), per_second(rates[i])));
        CHECK_NEAR(env.game.tick_dt * rates[i], 1.0, 1e-12);
        CHECK(env.game.alpha >= 0.0 && env.game.alpha < 1.0);
    }
    MoTechBodyState head = {0};
    CHECK_EQ(env.game.physics->body_state(env.game.world, env.game.head, &head), MOTECH_OK);
    const Trace trace = {env.game.ticks, env.game.alpha, env.game.tick_dt, head.position.y};
    teardown(&env);
    return trace;
}

static void check_rate_changes_repeat(void) {
    const Trace a = run_rate_changes();
    const Trace b = run_rate_changes();
    CHECK(a.ticks > 0);
    CHECK_EQ(a.ticks, b.ticks);
    CHECK_EQ(a.alpha, b.alpha);
    CHECK_EQ(a.tick_dt, b.tick_dt);
    CHECK_EQ(a.head_y, b.head_y);
}

/* Layout, viewport and interpolation math at the largest and the oddest surfaces. */
static void check_weird_math(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES + 3; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        if (i == WEIRD_SURFACES) {
            w = 1.0f;
            h = 1.0f;
        }
        double percent = weird_fraction(i + 40) * (double)MOTECH_UI_MAX_SAFE_PERCENT;
        MoTechUiLayout layout;
        motech_ui_layout_compute(&layout, w, h, (float)percent, 0.0f);
        CHECK_REL(layout.safe.x, (double)w * percent / 100.0, 5e-5);
        CHECK_REL(layout.safe.y, (double)h * percent / 100.0, 5e-5);
        CHECK_REL(2.0 * wd(layout.safe.x) + wd(layout.safe.w), w, 5e-5);

        MoTechViewportRect fit = {0, 0, 0, 0};
        CHECK_EQ(motech_viewport_fit(w, h, layout.safe.w / layout.safe.h, &fit), MOTECH_OK);
        CHECK_REL(wd(fit.w) / wd(fit.h), wd(layout.safe.w) / wd(layout.safe.h), 5e-5);
        CHECK(wd(fit.w) <= wd(w) * (1.0 + 1e-6) && wd(fit.h) <= wd(h) * (1.0 + 1e-6));
        /* the fit touches two edges of the surface and sits in its middle */
        CHECK_REL(fmax(wd(fit.w) / wd(w), wd(fit.h) / wd(h)), 1.0, 5e-5);
        CHECK_REL(2.0 * wd(fit.x) + wd(fit.w), w, 5e-5);
        CHECK_REL(2.0 * wd(fit.y) + wd(fit.h), h, 5e-5);

        /* the engine alpha at a weird rate drives the interpolation of an x position over w */
        double alpha = weird_fraction(i + 80);
        float at = 0.0f;
        CHECK_EQ(motech_interp_scalar(0.0f, w, alpha, &at), MOTECH_OK);
        CHECK_REL(at, alpha * (double)w, 5e-6);
    }
}

/* Every check refuses to run without a report instead of writing through it. */
static void check_no_report(void) {
    motech_conformance_init(nullptr, nullptr, nullptr);
    const int refused[] = {
        motech_conformance_console(nullptr, nullptr),
        motech_conformance_engine(nullptr, nullptr),
        motech_conformance_pack(nullptr, nullptr, nullptr),
        motech_conformance_input(nullptr),
        motech_conformance_ui(nullptr),
        motech_conformance_audio(nullptr, nullptr, nullptr),
        motech_conformance_config(nullptr, nullptr),
        motech_conformance_render(nullptr, nullptr),
        motech_conformance_scene(nullptr, nullptr),
        motech_conformance_run_all(nullptr, nullptr, nullptr),
    };
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        CHECK_EQ(refused[i], MOTECH_ERR_INVALID);
    }
}

int main(void) {
    test_begin();
    make_game_files();
    check_no_report();
    check_weird_math();
    run_weird_rate(WEIRD_HZ_HIGH, 419.0, 0.15);
    run_weird_rate(WEIRD_HZ_LOW, WEIRD_HZ_HIGH, 0.15);
    run_weird_rate(419.0, WEIRD_HZ_LOW * 13.0, 0.1);
    run_weird_rate(1.0, WEIRD_HZ_LOW, 2.5);
    run_spiral_guard();
    check_rate_changes_repeat();
    MoTechConformance report;
    motech_conformance_init(&report, report_line, nullptr);
    CHECK_EQ(motech_conformance_viewport(&report), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    memfs_free(&g_fs);
    return test_finish();
}
