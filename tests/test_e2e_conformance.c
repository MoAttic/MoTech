#include "core/conformance_toy.h"
#include "fake_game.h"
#include "motech/conformance_proof.h"
#include "stateless.h"
#include "test_cvars.h"
#include "weird.h"

/* The full conformance suite on the booted fake game with a mod layer. It renders hundreds of
 * frames, so the game draws the small one. test_e2e checks the pixels of the full one. */

static const char g_scratch[] = "/mem/e2e_conformance";

/* A mixer that plays every looping sound once. */
static MoTechAudioApi g_mixer;

static int play_once(void *self, const MoTechPlayDesc *desc) {
    if (!desc) {
        return g_mixer.play_pcm(self, desc);
    }
    MoTechPlayDesc once = *desc;
    once.loop = false;
    return g_mixer.play_pcm(self, &once);
}

/* The audio check fails a mixer without loops and restores a volume string of any length. */
static void test_audio_check(void) {
    static const char long_volume[] =
        "0.50000000000000000000000000000000000000000000000000000000000000000000000001";
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    CHECK(cvars != nullptr);
    MoTechSoftMixer *mixer =
        cvars ? motech_soft_mixer_create(48000, cvars, MOTECH_AUDIO_CEILING) : nullptr;
    CHECK(mixer != nullptr);
    if (mixer) {
        CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_S_VOLUME, long_volume), MOTECH_OK);
        MoTechConformance report;
        motech_conformance_init(&report, report_line, nullptr);
        CHECK_EQ(motech_conformance_audio(&report, motech_soft_mixer_api(mixer), cvars), MOTECH_OK);
        CHECK(strcmp(test_cvar(cvars, MOTECH_CVAR_S_VOLUME)->string, long_volume) == 0);

        g_mixer = *motech_soft_mixer_api(mixer);
        MoTechAudioApi broken = g_mixer;
        broken.play_pcm = play_once;
        motech_conformance_init(&report, nullptr, nullptr);
        CHECK_EQ(motech_conformance_audio(&report, &broken, nullptr), MOTECH_ERR_CONTRACT);
        CHECK(strstr(report.first_failure, "audible(api, MIX_FRAMES_MAX)") != nullptr);
    }
    motech_soft_mixer_destroy(mixer);
    motech_cvar_registry_destroy(cvars);
}

/* The checks of an engine at the slowest and at a fast odd tick rate. The determinism check runs
 * twice and passes the same checks. */
static void test_odd_rates(void) {
    static const int rates[] = {1, (int)WEIRD_HZ_HIGH};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        Env env;
        const Setup setup = {.fixed_hz = (double)rates[i], .side = SMALL_SIDE, .physics = true};
        MoTechEngine *e = build(&env, &setup);
        CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
        MoTechConformance first;
        MoTechConformance again;
        motech_conformance_init(&first, report_line, nullptr);
        motech_conformance_init(&again, report_line, nullptr);
        CHECK_EQ(motech_conformance_determinism(&first, e), MOTECH_OK);
        CHECK_EQ(motech_conformance_determinism(&again, e), MOTECH_OK);
        CHECK_EQ(first.passed, again.passed);
        CHECK_EQ(motech_conformance_tick_rate(&again, e), MOTECH_OK);
        /* a second of frames around 984 hertz costs more than the budget allows */
        if (rates[i] == 1) {
            CHECK_EQ(motech_conformance_timing(&again, e), MOTECH_OK);
        }
        CHECK(motech_engine_tick_rate(e).ticks == (uint64_t)rates[i]);
        teardown(&env);
    }
}

/* A missing report is refused before anything runs, and a missing engine or table fails. */
static void test_missing_arguments(void) {
    CHECK_EQ(motech_conformance_console(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_engine(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_determinism(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_config(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_timing(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_tick_rate(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_pack(nullptr, nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_input(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_ui(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_viewport(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_render(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_scene(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_audio(nullptr, nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_physics(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_animation(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_net(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_run_all(nullptr, nullptr, nullptr), MOTECH_ERR_INVALID);

    static int (*const needs_engine[])(MoTechConformance *, MoTechEngine *) = {
        motech_conformance_console, motech_conformance_engine, motech_conformance_determinism,
        motech_conformance_config,  motech_conformance_timing, motech_conformance_tick_rate};
    for (size_t i = 0; i < sizeof(needs_engine) / sizeof(needs_engine[0]); i++) {
        MoTechConformance report;
        motech_conformance_init(&report, nullptr, nullptr);
        CHECK_EQ(needs_engine[i](&report, nullptr), MOTECH_ERR_CONTRACT);
        CHECK(report.failed > 0);
        CHECK(report.first_failure[0] != 0);
    }
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_render(&report, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_scene(&report, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_audio(&report, nullptr, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_physics(&report, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_animation(&report, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_conformance_net(&report, nullptr), MOTECH_ERR_CONTRACT);
}

/* The pack check removes its scratch folder, so it refuses a root or a dot component. */
static void test_scratch_refused(void) {
    static const char *const refused[] = {"/", "//", "/mem/..", "/./", "", "mem/x", "/mem/./x"};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        MoTechConformance report;
        motech_conformance_init(&report, nullptr, nullptr);
        CHECK_EQ(motech_conformance_pack(&report, &g_fs.api, refused[i]), MOTECH_ERR_CONTRACT);
        CHECK_EQ(report.failed, 1u);
        CHECK_EQ(report.passed, 1u);
    }
}

/* Boots the fake game with a mod layer. The caller tears it down. */
static MoTechEngine *boot(Env *env) {
    static const char *mods[] = {"override"};
    static const Setup setup = {
        .fixed_hz = 64.0, .side = SMALL_SIDE, .physics = true, .mods = mods, .mod_count = 1};
    make_game_files();
    MoTechEngine *e = build(env, &setup);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    return e;
}

/* A half of the suite passed on the booted game and skipped nothing. */
static void check_half(const MoTechConformance *report) {
    CHECK_EQ(report->failed, 0u);
    CHECK(report->passed > 100u);
    CHECK_EQ(report->skipped, 0u);
}

/* The one call that a game makes runs two halves. With sanitizers both together fill the budget,
 * so each half runs on the booted game in a test of its own. */
static void test_modules(void) {
    Env env;
    MoTechEngine *e = boot(&env);
    MoTechConformance report;
    motech_conformance_init(&report, report_line, nullptr);
    motech_modules_run_all(&report, e, g_scratch);
    check_half(&report);
    teardown(&env);
}

static void test_netplay(void) {
    Env env;
    MoTechEngine *e = boot(&env);
    MoTechConformance report;
    motech_conformance_init(&report, report_line, nullptr);
    motech_netplay_run_all(&report, e);
    check_half(&report);
    teardown(&env);
}

/* The one call itself. Without an engine it still runs both halves: it reports the missing engine,
 * skips the three plugins and passes every check that needs none. */
static void test_whole_call(void) {
    MoTechConformance halves;
    motech_conformance_init(&halves, nullptr, nullptr);
    motech_modules_run_all(&halves, nullptr, "");
    const uint32_t modules = halves.passed;
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_run_all(&report, nullptr, ""), MOTECH_ERR_CONTRACT);
    CHECK_EQ(report.skipped, 3u);
    CHECK(report.failed >= halves.failed && halves.failed > 0);
    CHECK(report.passed > modules + 100u);
}

/* exec runs a script from the layered pack (written late: scripts are text assets below data) */
static void check_exec(MoTechEngine *e) {
    memfs_text(&g_fs, g_root, "base/data/boot.cfg", "g_gravity -3\necho booted");
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "exec data/boot.cfg"), MOTECH_OK);
    CHECK_EQ(test_cvar(motech_engine_cvars(e), "g_gravity")->integer, -3);
}

/* console open captures input so the game never sees it, closing releases it */
static void check_capture(MoTechEngine *e, Env *env) {
    MoTechConsole *con = motech_engine_console(e);
    MoTechInputEvent fire = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, KEY_FIRE, 1, 0, 0};
    MoTechInputEvent toggle = {
        MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, MOTECH_CONSOLE_TOGGLE_CODE, 1, 0, 0};
    int shots = env->game.shots;
    env->feed = (Feed){{toggle, fire}, 2, 0};
    CHECK_EQ(motech_engine_pump_input(e), 2);
    settle(e);
    CHECK(motech_console_is_open(con));
    CHECK_EQ(env->game.shots, shots);
    env->feed = (Feed){{toggle, fire}, 2, 0};
    CHECK_EQ(motech_engine_pump_input(e), 2);
    settle(e);
    CHECK(!motech_console_is_open(con));
    CHECK_EQ(env->game.shots, shots + 1);
}

/* The console of the booted game, and a conformance run that reports a damaged one. */
static void test_console(void) {
    Env env;
    MoTechEngine *e = boot(&env);
    check_exec(e);
    check_capture(e, &env);
    CHECK_EQ(motech_console_unregister(motech_engine_console(e), "toggle"), MOTECH_OK);
    MoTechConformance broken;
    motech_conformance_init(&broken, nullptr, nullptr);
    CHECK_EQ(motech_conformance_console(&broken, e), MOTECH_ERR_CONTRACT);
    CHECK(broken.failed > 0);
    CHECK(broken.first_failure[0] != 0);
    test_scratch_refused();
    teardown(&env);
}

static void test_parts_alone(void) {
    test_audio_check();
    make_game_files();
    test_odd_rates();
    test_missing_arguments();
}

int main(int argc, char **argv) {
    static const TestPart parts[] = {{"modules", test_modules},
                                     {"netplay", test_netplay},
                                     {"whole_call", test_whole_call},
                                     {"console", test_console},
                                     {"alone", test_parts_alone}};
    test_begin();
    test_run_part(argc, argv, parts, sizeof parts / sizeof parts[0]);
    memfs_free(&g_fs);
    return test_finish();
}
