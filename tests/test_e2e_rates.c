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
    for (uint64_t f = 0; f < frames; f++) {
        CHECK(motech_engine_advance(e, frame_dt) >= 0);
        CHECK(env.game.alpha >= 0.0 && env.game.alpha < 1.0);
    }
    double simulated = (double)frames * frame_dt;
    CHECK_NEAR((double)env.game.ticks, floor(simulated * fixed_hz), 1.0);
    CHECK_NEAR(env.game.tick_dt * fixed_hz, 1.0, 1e-12);
    CHECK_EQ((uint64_t)env.game.renders, frames);
    CHECK_EQ((uint64_t)env.game.frames_drawn, frames);
    teardown(&env);
}

/* Layout, viewport and interpolation math at the largest and the oddest surfaces. */
static void check_weird_math(void) {
    for (unsigned i = 0; i < WEIRD_SURFACES + 3; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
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
    MoTechConformance report;
    motech_conformance_init(&report, report_line, nullptr);
    CHECK_EQ(motech_conformance_viewport(&report), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    memfs_free(&g_fs);
    return test_finish();
}
