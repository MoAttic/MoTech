#include "fake_game.h"
#include "stateless.h"

/* The full conformance suite on the booted fake game with a mod layer. It renders hundreds of
 * frames, so the game draws the small one. test_e2e checks the pixels of the full one. */

static const char g_scratch[] = "/mem/e2e_conformance";

int main(void) {
    test_begin();
    make_game_files();
    const char *mods[] = {"override"};
    const Setup setup = {
        .fixed_hz = 64.0, .side = SMALL_SIDE, .physics = true, .mods = mods, .mod_count = 1};
    Env env;
    MoTechEngine *e = build(&env, &setup);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    MoTechConformance report;
    motech_conformance_init(&report, report_line, nullptr);
    CHECK_EQ(motech_conformance_run_all(&report, e, g_scratch), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 100u);
    CHECK_EQ(report.skipped, 0u);

    /* exec runs a script from the layered pack (written late: scripts are text assets below data)
     */
    memfs_text(&g_fs, g_root, "base/data/boot.cfg", "g_gravity -3\necho booted");
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "exec data/boot.cfg"), MOTECH_OK);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "g_gravity")->integer, -3);

    /* console open captures input so the game never sees it, closing releases it */
    MoTechConsole *con = motech_engine_console(e);
    MoTechInputEvent fire = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, KEY_FIRE, 1, 0, 0};
    MoTechInputEvent toggle = {
        MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, MOTECH_CONSOLE_TOGGLE_CODE, 1, 0, 0};
    int shots = env.game.shots;
    env.feed = (Feed){{toggle, fire}, 2, 0};
    CHECK_EQ(motech_engine_pump_input(e), 2);
    settle(e);
    CHECK(motech_console_is_open(con));
    CHECK_EQ(env.game.shots, shots);
    env.feed = (Feed){{toggle, fire}, 2, 0};
    CHECK_EQ(motech_engine_pump_input(e), 2);
    settle(e);
    CHECK(!motech_console_is_open(con));
    CHECK_EQ(env.game.shots, shots + 1);

    /* a conformance run reports a damaged console */
    CHECK_EQ(motech_console_unregister(con, "toggle"), MOTECH_OK);
    MoTechConformance broken;
    motech_conformance_init(&broken, nullptr, nullptr);
    CHECK_EQ(motech_conformance_console(&broken, e), MOTECH_ERR_CONTRACT);
    CHECK(broken.failed > 0);
    CHECK(broken.first_failure[0] != 0);
    teardown(&env);
    memfs_free(&g_fs);
    return test_finish();
}
