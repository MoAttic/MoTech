#include "motech/conformance.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "conformance_toy.h"
#include "motech/audio.h"
#include "motech/conformance_proof.h"
#include "motech/config.h"
#include "motech/fs.h"
#include "motech/pack.h"
#include "motech/render.h"
#include "motech/scene.h"
#include "motech/ui.h"

#define EXPECT(r, cond) motech_toy_expect((r), (cond), #cond, __LINE__)

/* Float tolerances of values that are exact up to rounding. */
static constexpr float TIGHT_EPS = 1e-6f;
static constexpr float LOOSE_EPS = 1e-5f;

static const char *const ACTION_JUMP = "jump";

/** Tells whether two floats differ by at most eps. */
static bool near_eq(float a, float b, float eps) {
    return fabsf(a - b) <= eps;
}

void motech_conformance_init(MoTechConformance *report, MoTechConformanceLogFn log, void *user) {
    if (!report) {
        return;
    }
    memset(report, 0, sizeof(*report));
    report->log = log;
    report->log_user = user;
}

/** Returns the newest console log line, or an empty string. */
static const char *last_log(MoTechConsole *con) {
    size_t n = motech_console_log_count(con);
    const char *line = n ? motech_console_log_line(con, n - 1) : nullptr;
    return line ? line : "";
}

/** Builds a keyboard button event. */
static MoTechInputEvent key_event(uint32_t code, float value) {
    return (MoTechInputEvent){MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, code, value, 0, 0};
}

/* Console. */

/** The values the check cvar takes, and how far past its size the log ring is filled. */
enum { CVAR_START_VALUE = 3, CVAR_SET_VALUE = 7, RING_OVERFLOW_LINES = 5 };
/* A key code that the console gives no meaning. */
static constexpr uint32_t CONSOLE_PLAIN_CODE = 42;
static const char *const TYPED_LINE = "echo typed";

/** Checks that the console has every command of a list and that each one explains itself. */
static void commands_explained(MoTechConformance *r, const MoTechConsole *con,
                               const char *const *names, size_t count) {
    for (size_t i = 0; i < count; i++) {
        const char *help = motech_console_help(con, names[i]);
        EXPECT(r, motech_console_has_command(con, names[i]));
        EXPECT(r, help != nullptr && help[0] != 0);
    }
}

/** Checks that every built in command exists and explains itself. */
static void console_builtins(MoTechConformance *r, MoTechConsole *con) {
    static const char *const builtins[] = {"help",   "cvarlist", "cmdlist", "set",     "get",
                                           "toggle", "echo",     "exec",    "history", "clear"};
    EXPECT(r, motech_console_is_complete(con));
    commands_explained(r, con, builtins, sizeof(builtins) / sizeof(builtins[0]));
}

/** Checks cvars through set, get, toggle and the bare name form. */
static void console_cvars(MoTechConformance *r, MoTechConsole *con, MoTechCvarRegistry *cvars) {
    const MoTechCvar *cv = motech_cvar_register(cvars, "conf_value", "3", MOTECH_CVAR_ARCHIVE);
    EXPECT(r, cv != nullptr && cv->integer == CVAR_START_VALUE);
    EXPECT(r, motech_console_exec(con, "set conf_value 7") == MOTECH_OK);
    EXPECT(r, cv != nullptr && cv->integer == CVAR_SET_VALUE);
    EXPECT(r, motech_console_exec(con, "conf_value 9") == MOTECH_OK);
    EXPECT(r, motech_console_exec(con, "get conf_value") == MOTECH_OK);
    EXPECT(r, strcmp(last_log(con), "conf_value = 9") == 0);
    EXPECT(r, motech_console_exec(con, "set conf_flag 0; toggle conf_flag") == MOTECH_OK);
    const MoTechCvar *flag = motech_cvar_find(cvars, "conf_flag");
    EXPECT(r, flag != nullptr && flag->integer == 1);
    EXPECT(r, motech_console_exec(con, "toggle conf_flag") == MOTECH_OK);
    EXPECT(r, flag != nullptr && flag->integer == 0);
    const MoTechCvar *ro = motech_cvar_register(cvars, "conf_ro", "1", MOTECH_CVAR_READONLY);
    EXPECT(r, ro != nullptr);
    EXPECT(r, motech_console_exec(con, "conf_ro 2") == MOTECH_ERR_READONLY);
    EXPECT(r, ro != nullptr && ro->integer == 1);
    EXPECT(r, motech_console_exec(con, "cvarlist") == MOTECH_OK);
    EXPECT(r, strstr(last_log(con), "cvars") != nullptr);
}

/** Checks commands, echo and errors. */
static void console_commands(MoTechConformance *r, MoTechConsole *con) {
    static const char echo_help[] = "echo:";
    EXPECT(r, motech_console_exec(con, "echo conformance // comment") == MOTECH_OK);
    EXPECT(r, strcmp(last_log(con), "conformance") == 0);
    EXPECT(r, motech_console_exec(con, "no_such_command_here") == MOTECH_ERR_NOT_FOUND);
    EXPECT(r, motech_console_exec(con, "cmdlist") == MOTECH_OK);
    EXPECT(r, strstr(last_log(con), "commands") != nullptr);
    EXPECT(r, motech_console_exec(con, "help echo") == MOTECH_OK);
    EXPECT(r, strncmp(last_log(con), echo_help, sizeof(echo_help) - 1) == 0);
}

/** Checks open and close with input capture routing. Leaves the console open. */
static void console_capture(MoTechConformance *r, MoTechConsole *con) {
    motech_console_set_open(con, false);
    MoTechInputEvent fire = key_event(CONSOLE_PLAIN_CODE, 1.0f);
    MoTechInputEvent toggle_down = key_event(MOTECH_CONSOLE_TOGGLE_CODE, 1.0f);
    MoTechInputEvent toggle_up = key_event(MOTECH_CONSOLE_TOGGLE_CODE, 0.0f);
    EXPECT(r, !motech_console_handle_input(con, &fire));
    EXPECT(r, motech_console_handle_input(con, &toggle_down));
    EXPECT(r, motech_console_is_open(con));
    EXPECT(r, motech_console_handle_input(con, &toggle_up));
    EXPECT(r, motech_console_is_open(con)); /* release does not toggle again */
    EXPECT(r, motech_console_handle_input(con, &fire));
    const MoTechInputEvent motion = {MOTECH_INPUT_MOTION, MOTECH_DEVICE_MOUSE, 0, 0, 3, 4};
    EXPECT(r, motech_console_handle_input(con, &motion));
}

/** Checks the line editor, submit and history while open, then closes the console. */
static void console_editor(MoTechConformance *r, MoTechConsole *con) {
    motech_console_input_text(con, TYPED_LINE);
    motech_console_input_text(con, "X");
    motech_console_input_backspace(con);
    EXPECT(r, strcmp(motech_console_input_line(con), TYPED_LINE) == 0);
    size_t history = motech_console_history_count(con);
    EXPECT(r, motech_console_submit(con) == MOTECH_OK);
    EXPECT(r, motech_console_input_line(con)[0] == 0);
    EXPECT(r, motech_console_history_count(con) ==
                  (history < MOTECH_CONSOLE_HISTORY_LINES ? history + 1 : history));
    const char *recent = motech_console_history_line(con, motech_console_history_count(con) - 1);
    EXPECT(r, recent != nullptr && strcmp(recent, TYPED_LINE) == 0);
    EXPECT(r, strcmp(last_log(con), "typed") == 0);
    EXPECT(r, motech_console_exec(con, "history") == MOTECH_OK);
    EXPECT(r, strstr(last_log(con), TYPED_LINE) != nullptr);

    MoTechInputEvent toggle_down = key_event(MOTECH_CONSOLE_TOGGLE_CODE, 1.0f);
    MoTechInputEvent fire = key_event(CONSOLE_PLAIN_CODE, 1.0f);
    EXPECT(r, motech_console_handle_input(con, &toggle_down));
    EXPECT(r, !motech_console_is_open(con));
    EXPECT(r, !motech_console_handle_input(con, &fire));
}

/** Checks that the log ring keeps only the newest lines and that clear empties it. */
static void console_ring(MoTechConformance *r, MoTechConsole *con) {
    for (size_t i = 0; i < MOTECH_CONSOLE_LOG_LINES + RING_OVERFLOW_LINES; i++) {
        motech_console_print(con, "ring");
    }
    EXPECT(r, motech_console_log_count(con) == MOTECH_CONSOLE_LOG_LINES);
    EXPECT(r, motech_console_exec(con, "clear") == MOTECH_OK);
    EXPECT(r, motech_console_log_count(con) == 0);
}

int motech_conformance_console(MoTechConformance *r, MoTechEngine *engine) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    EXPECT(r, engine != nullptr);
    MoTechConsole *con = engine ? motech_engine_console(engine) : nullptr;
    MoTechCvarRegistry *cvars = engine ? motech_engine_cvars(engine) : nullptr;
    EXPECT(r, con != nullptr);
    EXPECT(r, cvars != nullptr);
    if (!con || !cvars) {
        return motech_toy_verdict(r);
    }
    console_builtins(r, con);
    console_cvars(r, con, cvars);
    console_commands(r, con);
    bool was_open = motech_console_is_open(con);
    console_capture(r, con);
    console_editor(r, con);
    motech_console_set_open(con, was_open);
    console_ring(r, con);
    return motech_toy_verdict(r);
}

/* Engine. */

/* A part of a step that never completes a tick on its own. */
static constexpr double PARTIAL_STEP = 0.25;

/** Checks that the host table is complete and of this ABI. */
static void engine_host_table(MoTechConformance *r, const MoTechHost *host) {
    EXPECT(r, host->table.abi_version == MOTECH_ABI_VERSION);
    bool cvar_services = host->log && host->cvar_register && host->cvar_set;
    cvar_services = cvar_services && host->cmd_register;
    EXPECT(r, cvar_services);
    bool pack_services = host->cmd_exec && host->clock && host->pack_exists;
    pack_services = pack_services && host->pack_read;
    EXPECT(r, pack_services);
    EXPECT(r, host->pack_free && host->query_plugin && host->tick_rate);
    EXPECT(r, host->cmd_register_simulation && host->tick && host->emit);
}

/** Checks that a GameMod is booted with every mandatory callback. */
static void engine_gamemod(MoTechConformance *r, const MoTechHost *host) {
    const MoTechPluginInfo *info = host->query_plugin(host, MOTECH_PLUGIN_GAMEMOD);
    EXPECT(r, info != nullptr);
    const MoTechGameModApi *mod = info ? (const MoTechGameModApi *)info->api : nullptr;
    EXPECT(r, mod != nullptr);
    if (mod) {
        bool module_callbacks = mod->init && mod->shutdown && mod->tick;
        module_callbacks = module_callbacks && mod->render && mod->on_input;
        EXPECT(r, module_callbacks);
        EXPECT(r, mod->reseed && mod->state && mod->on_event);
    }
}

int motech_conformance_engine(MoTechConformance *r, MoTechEngine *engine) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    EXPECT(r, engine != nullptr);
    if (!engine) {
        return motech_toy_verdict(r);
    }
    const MoTechHost *host = motech_engine_host(engine);
    EXPECT(r, host != nullptr);
    if (!host) {
        return motech_toy_verdict(r);
    }
    engine_host_table(r, host);
    engine_gamemod(r, host);

    /* deterministic fixed timestep: two steps of time give exactly two ticks */
    double step = motech_engine_fixed_dt(engine);
    EXPECT(r, step > 0.0);
    uint64_t before = motech_engine_tick_count(engine);
    EXPECT(r, motech_engine_advance(engine, 0.0) == 0);
    EXPECT(r, motech_engine_advance(engine, step * 2.0) == 2);
    EXPECT(r, motech_engine_tick_count(engine) == before + 2);
    double alpha = motech_engine_alpha(engine);
    EXPECT(r, alpha >= 0.0 && alpha < 1.0);
    EXPECT(r, motech_engine_advance(engine, -1.0) == MOTECH_ERR_INVALID);
    EXPECT(r, motech_engine_advance(engine, (double)NAN) == MOTECH_ERR_INVALID);
    EXPECT(r, motech_engine_tick_count(engine) == before + 2);
    EXPECT(r, motech_engine_advance(engine, step * PARTIAL_STEP) >= 0);
    return motech_toy_verdict(r);
}

/* Pack. */

/* A problem count that no validation of the scratch pack can leave behind. */
static constexpr size_t UNSET_PROBLEMS = 99;
static const char *const CONF_PATH = "data/conf.json";
static const char *const MOD_ONLY_PATH = "data/only_mod.json";

/** Writes one text file below the scratch folder. */
static int write_text(const MoTechFs *fs, const char *root, const char *rel, const char *text) {
    return motech_fs_write_file(fs, root, rel, text, strlen(text));
}

/** Tells whether a pack path holds exactly the expected text. */
static bool read_equals(const MoTechVfs *vfs, const char *path, const char *expected) {
    void *data = nullptr;
    size_t size = 0;
    if (motech_vfs_read(vfs, path, &data, &size) != MOTECH_OK) {
        return false;
    }
    bool same = size == strlen(expected) && memcmp(data, expected, size) == 0;
    motech_vfs_free(data);
    return same;
}

/** Tells whether a scratch folder may be removed: absolute, named, without dot components. */
static bool scratch_dir_safe(const char *dir) {
    if (!dir || dir[0] != '/') {
        return false;
    }
    bool named = false;
    for (const char *p = dir + strspn(dir, "/"); *p; p += strspn(p, "/")) {
        size_t len = strcspn(p, "/");
        if (len <= 2 && strspn(p, ".") >= len) {
            return false;
        }
        named = true;
        p += len;
    }
    return named;
}

/** Tells whether a file system table has every call. */
static bool fs_complete(const MoTechFs *fs) {
    bool complete = fs && fs->kind && fs->read;
    complete = complete && fs->write && fs->mkdir;
    return complete && fs->list && fs->remove_all;
}

/** Fills the scratch folder with a base layer and one mod layer. */
static void pack_write_layers(MoTechConformance *r, const MoTechFs *fs, const char *dir) {
    EXPECT(r, fs->remove_all(fs->self, dir) == MOTECH_OK);
    EXPECT(r, motech_fs_mkdirs(fs, dir) == MOTECH_OK);
    EXPECT(r, write_text(fs, dir, "base/data/conf.json", "{\"layer\":\"base\"}") == MOTECH_OK);
    EXPECT(r, write_text(fs, dir, "base/data/only_base.json", "{}") == MOTECH_OK);
    EXPECT(r,
           write_text(fs, dir, "mods/conf_mod/data/conf.json", "{\"layer\":\"mod\"}") == MOTECH_OK);
    EXPECT(r, write_text(fs, dir, "mods/conf_mod/data/only_mod.json", "{}") == MOTECH_OK);
}

/** Checks that the base layer alone hides the mod. False without a pack. */
static bool pack_base_only(MoTechConformance *r, const MoTechFs *fs, const char *dir) {
    MoTechVfs *plain = motech_vfs_create();
    EXPECT(r, plain != nullptr);
    if (!plain) {
        return false;
    }
    motech_vfs_set_fs(plain, fs);
    EXPECT(r, motech_vfs_mount(plain, dir, nullptr, 0) == MOTECH_OK);
    EXPECT(r, read_equals(plain, CONF_PATH, "{\"layer\":\"base\"}"));
    EXPECT(r, !motech_vfs_exists(plain, MOD_ONLY_PATH));
    motech_vfs_destroy(plain);
    return true;
}

/** Checks the lookup order, validation and the plugin table of a mounted mod. */
static void pack_layered(MoTechConformance *r, MoTechVfs *vfs) {
    EXPECT(r, motech_vfs_layer_count(vfs) == 2);
    size_t layer = 0;
    EXPECT(r, motech_vfs_resolve(vfs, CONF_PATH, nullptr, 0, &layer) == MOTECH_OK);
    EXPECT(r, layer == 1);
    EXPECT(r, read_equals(vfs, CONF_PATH, "{\"layer\":\"mod\"}"));
    EXPECT(r, motech_vfs_exists(vfs, "data/only_base.json"));
    EXPECT(r, motech_vfs_exists(vfs, MOD_ONLY_PATH));
    EXPECT(r, !motech_vfs_exists(vfs, "data/missing.json"));
    EXPECT(r, !motech_vfs_exists(vfs, "../escape.json"));
    size_t problems = UNSET_PROBLEMS;
    EXPECT(r, motech_vfs_validate(vfs, nullptr, nullptr, &problems) == MOTECH_OK);
    EXPECT(r, problems == 0);

    MoTechPackApi api;
    motech_vfs_pack_api(vfs, &api);
    EXPECT(r, api.exists && api.read && api.release);
    if (api.exists) {
        EXPECT(r, api.exists(api.self, MOD_ONLY_PATH) == 1);
    }
}

int motech_conformance_pack(MoTechConformance *r, const MoTechFs *fs, const char *scratch_dir) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    EXPECT(r, fs_complete(fs));
    EXPECT(r, scratch_dir_safe(scratch_dir));
    if (!fs_complete(fs) || !scratch_dir_safe(scratch_dir)) {
        return motech_toy_verdict(r);
    }
    pack_write_layers(r, fs, scratch_dir);
    if (!pack_base_only(r, fs, scratch_dir)) {
        return motech_toy_verdict(r);
    }
    MoTechVfs *vfs = motech_vfs_create();
    EXPECT(r, vfs != nullptr);
    if (!vfs) {
        return motech_toy_verdict(r);
    }
    motech_vfs_set_fs(vfs, fs);
    const char *mods[] = {"conf_mod"};
    EXPECT(r, motech_vfs_mount(vfs, scratch_dir, mods, 1) == MOTECH_OK);
    pack_layered(r, vfs);
    motech_vfs_destroy(vfs);
    EXPECT(r, fs->remove_all(fs->self, scratch_dir) == MOTECH_OK);
    return motech_toy_verdict(r);
}

/* Input. */

/* Two key codes, and a stick with its scale, dead zone and tilts inside, between and past them. */
static constexpr uint32_t KEY_A_CODE = 10;
static constexpr uint32_t KEY_B_CODE = 11;
static constexpr float STICK_DEAD_ZONE = 0.1f;
static constexpr float TILT_IN_DEAD_ZONE = 0.05f;
static constexpr float TILT_PART = 0.4f;
static constexpr float TILT_PART_SCALED = 0.8f;
static constexpr float TILT_PAST_CLAMP = 0.9f;

/** Checks press, hold, release and rebind of one action. */
static void input_buttons(MoTechConformance *r, MoTechInputMap *map, int jump) {
    const MoTechInputSource key_a = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_A_CODE};
    const MoTechInputSource key_b = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_B_CODE};
    EXPECT(r, motech_input_bind_action(map, jump, key_a) == MOTECH_OK);

    MoTechInputEvent press = key_event(KEY_A_CODE, 1.0f);
    MoTechInputEvent release = key_event(KEY_A_CODE, 0.0f);
    motech_input_begin_frame(map);
    motech_input_handle_event(map, &press);
    EXPECT(r, motech_input_action_down(map, jump));
    EXPECT(r, motech_input_action_pressed(map, jump));
    motech_input_begin_frame(map);
    EXPECT(r, motech_input_action_down(map, jump));
    EXPECT(r, !motech_input_action_pressed(map, jump));
    motech_input_handle_event(map, &release);
    EXPECT(r, !motech_input_action_down(map, jump));
    EXPECT(r, motech_input_action_released(map, jump));

    /* rebind: the old key stops working, the new one works */
    EXPECT(r, motech_input_rebind_action(map, jump, key_b) == MOTECH_OK);
    motech_input_begin_frame(map);
    motech_input_handle_event(map, &press);
    EXPECT(r, !motech_input_action_down(map, jump));
    MoTechInputEvent press_b = key_event(KEY_B_CODE, 1.0f);
    motech_input_handle_event(map, &press_b);
    EXPECT(r, motech_input_action_down(map, jump));
}

/** Checks an axis: dead zone, scale and clamp, no smoothing. */
static void input_axis(MoTechConformance *r, MoTechInputMap *map, int move) {
    const MoTechInputSource stick = {MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, 0};
    EXPECT(r, motech_input_bind_axis(map, move, stick, 2.0f, STICK_DEAD_ZONE) == MOTECH_OK);
    MoTechInputEvent tilt = {MOTECH_INPUT_AXIS, MOTECH_DEVICE_GAMEPAD, 0, TILT_IN_DEAD_ZONE, 0, 0};
    motech_input_begin_frame(map);
    motech_input_handle_event(map, &tilt);
    EXPECT(r, near_eq(motech_input_axis_value(map, move), 0.0f, TIGHT_EPS));
    tilt.value = TILT_PART;
    motech_input_handle_event(map, &tilt);
    EXPECT(r, near_eq(motech_input_axis_value(map, move), TILT_PART_SCALED, LOOSE_EPS));
    tilt.value = TILT_PAST_CLAMP;
    motech_input_handle_event(map, &tilt);
    EXPECT(r, near_eq(motech_input_axis_value(map, move), 1.0f, TIGHT_EPS));
}

int motech_conformance_input(MoTechConformance *r) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    MoTechInputMap *map = motech_input_create();
    EXPECT(r, map != nullptr);
    if (!map) {
        return motech_toy_verdict(r);
    }
    int jump = motech_input_define_action(map, ACTION_JUMP);
    int move = motech_input_define_axis(map, "move", 1);
    EXPECT(r, jump >= 0 && move >= 0);
    EXPECT(r, motech_input_define_action(map, ACTION_JUMP) == jump);
    EXPECT(r, motech_input_find_action(map, ACTION_JUMP) == jump);
    input_buttons(r, map, jump);
    input_axis(r, map, move);
    motech_input_destroy(map);
    return motech_toy_verdict(r);
}

/* UI layout. */

/** The cells of a 9 slice and the reference screen, safe zone and anchored box sizes. */
enum {
    CELL_COUNT = 9,
    CELL_MIDDLE = 4,
    CELL_LAST = 8,
    UI_WIDTH = 2000,
    UI_ULTRAWIDE_WIDTH = 3400,
    UI_HEIGHT = 1000,
    UI_SMALL_SIDE = 100,
    UI_SAFE_PERCENT = 5,
    UI_OVERSIZED_SAFE_PERCENT = 50,
    ANCHOR_WIDTH = 100,
    ANCHOR_HEIGHT = 20
};
static constexpr float CENTER_ASPECT_ACROSS = 16.0f;
static constexpr float CENTER_ASPECT_DOWN = 9.0f;
static constexpr float PIXEL_EPS = 1e-3f;
static constexpr float CENTER_SLACK_PIXELS = 1e-2f;
static constexpr float APPROACH_RATE = 4.0f;
static constexpr float APPROACH_START = 0.25f;
static constexpr double QUARTER_SECOND = 0.25;

/** Tells whether a UI rectangle equals the expected one to a fraction of a pixel. */
static bool rect_is(MoTechRect a, MoTechRect want) {
    bool placed = near_eq(a.x, want.x, PIXEL_EPS) && near_eq(a.y, want.y, PIXEL_EPS);
    return placed && near_eq(a.w, want.w, PIXEL_EPS) && near_eq(a.h, want.h, PIXEL_EPS);
}

/** Checks the 9 slice cells and the safe rectangle with its clamp. */
static void ui_slices_and_safe(MoTechConformance *r) {
    static const MoTechRect full = {0, 0, 100, 100};
    static const MoTechInsets border = {10, 10, 10, 10};
    static const MoTechRect top_left = {0, 0, 10, 10};
    static const MoTechRect middle = {10, 10, 80, 80};
    static const MoTechRect bottom_right = {90, 90, 10, 10};
    static const MoTechRect safe_wide = {100, 50, 1800, 900};
    static const MoTechRect safe_clamped = {15, 15, 70, 70};
    MoTechRect cells[CELL_COUNT];
    motech_ui_nine_slice(full, border, cells);
    EXPECT(r, rect_is(cells[0], top_left));
    EXPECT(r, rect_is(cells[CELL_MIDDLE], middle));
    EXPECT(r, rect_is(cells[CELL_LAST], bottom_right));

    EXPECT(r, rect_is(motech_ui_safe_rect(UI_WIDTH, UI_HEIGHT, UI_SAFE_PERCENT), safe_wide));
    EXPECT(r, rect_is(motech_ui_safe_rect(UI_SMALL_SIDE, UI_SMALL_SIDE, UI_OVERSIZED_SAFE_PERCENT),
                      safe_clamped)); /* clamped to 15 */
}

/** Checks anchoring inside the safe zone and the centered area of an ultrawide screen. */
static void ui_anchors(MoTechConformance *r) {
    MoTechUiLayout layout;
    motech_ui_layout_compute(&layout, UI_WIDTH, UI_HEIGHT, UI_SAFE_PERCENT, 0);
    const MoTechUiBox box = {ANCHOR_WIDTH, ANCHOR_HEIGHT, 0, 0};
    MoTechRect tl = motech_ui_anchor_rect(&layout, MOTECH_ANCHOR_TOP_LEFT, box);
    const MoTechRect want = {layout.safe.x, layout.safe.y, ANCHOR_WIDTH, ANCHOR_HEIGHT};
    EXPECT(r, rect_is(tl, want));
    MoTechRect br = motech_ui_anchor_rect(&layout, MOTECH_ANCHOR_BOTTOM_RIGHT, box);
    EXPECT(r, near_eq(br.x + br.w, layout.safe.x + layout.safe.w, PIXEL_EPS));
    EXPECT(r, near_eq(br.y + br.h, layout.safe.y + layout.safe.h, PIXEL_EPS));
    motech_ui_layout_compute(&layout, UI_ULTRAWIDE_WIDTH, UI_HEIGHT, UI_SAFE_PERCENT,
                             CENTER_ASPECT_ACROSS / CENTER_ASPECT_DOWN);
    EXPECT(r, layout.center.w <= (float)UI_HEIGHT * CENTER_ASPECT_ACROSS / CENTER_ASPECT_DOWN +
                                     CENTER_SLACK_PIXELS);
}

/** Checks that approaches and transitions do not depend on the refresh rate. */
static void ui_transitions(MoTechConformance *r) {
    float one = motech_ui_approach(0.0f, 1.0f, APPROACH_RATE, 0.5);
    float split = motech_ui_approach(0.0f, 1.0f, APPROACH_RATE, QUARTER_SECOND);
    split = motech_ui_approach(split, 1.0f, APPROACH_RATE, QUARTER_SECOND);
    EXPECT(r, near_eq(one, split, LOOSE_EPS));
    EXPECT(r, motech_ui_approach(APPROACH_START, 1.0f, APPROACH_RATE, 0.0) == APPROACH_START);
    EXPECT(r, motech_ui_approach(APPROACH_START, 1.0f, APPROACH_RATE, (double)INFINITY) == 1.0f);
    MoTechUiTransition t;
    motech_ui_transition_start(&t, 0.0f, 1.0f, 1.0f);
    EXPECT(r, !motech_ui_transition_done(&t));
    motech_ui_transition_advance(&t, 0.5);
    EXPECT(r, near_eq(motech_ui_transition_value(&t), 0.5f, LOOSE_EPS));
    motech_ui_transition_advance(&t, 0.5);
    EXPECT(r, motech_ui_transition_done(&t));
    EXPECT(r, near_eq(motech_ui_transition_value(&t), 1.0f, TIGHT_EPS));
}

int motech_conformance_ui(MoTechConformance *r) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    ui_slices_and_safe(r);
    ui_anchors(r);
    ui_transitions(r);
    return motech_toy_verdict(r);
}

/* Audio. */

/** Lengths in frames, the sample level and rate of the test sounds, and how long to mix. */
enum {
    TONE_FRAMES = 2048,
    BLIP_FRAMES = 16,
    SAMPLE_LEVEL = 8000,
    SOUND_RATE_HZ = 44100,
    MIX_FRAMES_MAX = 256,
    PROBE_FRAMES = 64,
    PAN_FRAMES = 32,
    ONE_SHOT_FRAMES = 8,
    ONE_SHOT_DRAIN_BLOCKS = 40,
    LOOP_WRAP_BLOCKS = 64,
    RELEASE_BLOCKS = 4 /* 5 ms at 192000 Hz are 960 frames */
};
static constexpr float SOME_GAIN = 0.5f;

/** Tells whether every sample is zero. */
static bool silent(const int16_t *buf, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (buf[i] != 0) {
            return false;
        }
    }
    return true;
}

/** Mixes `frames` frames and tells whether any sample is nonzero. */
static bool audible(const MoTechAudioApi *api, size_t frames) {
    int16_t buf[MIX_FRAMES_MAX * 2];
    size_t n = frames > MIX_FRAMES_MAX ? MIX_FRAMES_MAX : frames;
    if (api->mix_frames(api->self, buf, n) != (int)n) {
        return false;
    }
    return !silent(buf, n * 2);
}

/** Mixes blocks of the longest size and discards them. */
static void mix_away(const MoTechAudioApi *api, int blocks) {
    int16_t buf[MIX_FRAMES_MAX * 2];
    for (int i = 0; i < blocks; i++) {
        (void)api->mix_frames(api->self, buf, MIX_FRAMES_MAX);
    }
}

/** Stops a voice that names no release and mixes until its default one is over. */
static int stop_and_settle(const MoTechAudioApi *api, int voice) {
    int rc = api->stop_voice(api->self, voice);
    mix_away(api, RELEASE_BLOCKS);
    return rc;
}

/** Checks a looping voice, its gain, stop and stale ids. Returns the stopped voice id. */
static int audio_loop_voice(MoTechConformance *r, const MoTechAudioApi *api,
                            const MoTechPlayDesc *loop_sfx) {
    int16_t buf[MIX_FRAMES_MAX * 2];
    /* a looping voice plays, centered sound is equal on both sides */
    int voice = api->play_pcm(api->self, loop_sfx);
    EXPECT(r, voice > 0);
    EXPECT(r, api->mix_frames(api->self, buf, PROBE_FRAMES) == PROBE_FRAMES);
    EXPECT(r, buf[0] != 0 && buf[0] == buf[1]);
    mix_away(api, LOOP_WRAP_BLOCKS);
    EXPECT(r, audible(api, MIX_FRAMES_MAX)); /* still playing past the end of the sound: it loops */

    EXPECT(r, api->set_gain(api->self, voice, 0.0f) == MOTECH_OK);
    EXPECT(r, !audible(api, PROBE_FRAMES));
    EXPECT(r, api->set_gain(api->self, voice, 1.0f) == MOTECH_OK);
    EXPECT(r, audible(api, PROBE_FRAMES));
    EXPECT(r, stop_and_settle(api, voice) == MOTECH_OK);
    EXPECT(r, !audible(api, PROBE_FRAMES));
    EXPECT(r, api->stop_voice(api->self, voice) == MOTECH_ERR_NOT_FOUND);
    EXPECT(r, api->set_gain(api->self, voice, SOME_GAIN) == MOTECH_ERR_NOT_FOUND);
    EXPECT(r, api->stop_voice(api->self, 0) != MOTECH_OK);
    return voice;
}

/** Checks that a one shot ends by itself and its id is not reused. */
static void audio_one_shot(MoTechConformance *r, const MoTechAudioApi *api, const MoTechPcm *blip,
                           int earlier_voice) {
    MoTechPlayDesc once = {.pcm = blip, .audio_class = MOTECH_AUDIO_SFX, .gain = 1.0f};
    int shot = api->play_pcm(api->self, &once);
    EXPECT(r, shot > 0 && shot != earlier_voice);
    EXPECT(r, audible(api, ONE_SHOT_FRAMES));
    mix_away(api, ONE_SHOT_DRAIN_BLOCKS);
    EXPECT(r, !audible(api, MIX_FRAMES_MAX));
    EXPECT(r, api->stop_voice(api->self, shot) == MOTECH_ERR_NOT_FOUND);
}

/** Checks that panning moves sound between the sides, then that bad input is refused. */
static void audio_pan_and_input(MoTechConformance *r, const MoTechAudioApi *api,
                                const MoTechPcm *tone) {
    int16_t buf[MIX_FRAMES_MAX * 2];
    MoTechPlayDesc left = {
        .pcm = tone, .audio_class = MOTECH_AUDIO_SFX, .gain = 1.0f, .pan = -1.0f, .loop = true};
    int pan = api->play_pcm(api->self, &left);
    EXPECT(r, pan > 0);
    EXPECT(r, api->mix_frames(api->self, buf, PAN_FRAMES) == PAN_FRAMES);
    EXPECT(r, buf[0] != 0 && buf[1] == 0);
    EXPECT(r, stop_and_settle(api, pan) == MOTECH_OK);

    MoTechPlayDesc none = {.pcm = nullptr, .audio_class = MOTECH_AUDIO_SFX, .gain = 1.0f};
    EXPECT(r, api->play_pcm(api->self, &none) < 0);
    EXPECT(r, api->play_pcm(api->self, nullptr) < 0);
    EXPECT(r, api->mix_frames(api->self, nullptr, BLIP_FRAMES) < 0);
}

/** Sets a cvar whose refusal the following mix check would reveal. */
static void set_cvar_value(MoTechCvarRegistry *cvars, const char *name, const char *value) {
    (void)motech_cvar_set(cvars, name, value);
}

/** Checks that one class volume silences a voice of its class and that 1 brings it back. */
static void audio_class_volume(MoTechConformance *r, const MoTechAudioApi *api,
                               MoTechCvarRegistry *cvars, const MoTechPlayDesc *voice) {
    const char *name = voice->audio_class == MOTECH_AUDIO_SFX ? MOTECH_CVAR_S_SFXVOLUME
                                                              : MOTECH_CVAR_S_VOICEVOLUME;
    int id = api->play_pcm(api->self, voice);
    set_cvar_value(cvars, name, "0");
    EXPECT(r, !audible(api, PROBE_FRAMES));
    set_cvar_value(cvars, name, "1");
    EXPECT(r, audible(api, PROBE_FRAMES));
    (void)stop_and_settle(api, id);
}

/** Checks that the volume cvars scale the voices of their classes. */
static void audio_volume_mix(MoTechConformance *r, const MoTechAudioApi *api,
                             MoTechCvarRegistry *cvars, const MoTechPlayDesc *loop_sfx) {
    set_cvar_value(cvars, MOTECH_CVAR_S_VOLUME, "1");
    audio_class_volume(r, api, cvars, loop_sfx);
    MoTechPlayDesc speech = *loop_sfx;
    speech.audio_class = MOTECH_AUDIO_VOICE;
    audio_class_volume(r, api, cvars, &speech);
    MoTechPlayDesc song = *loop_sfx;
    song.audio_class = MOTECH_AUDIO_MUSIC;
    int sfx_id = api->play_pcm(api->self, loop_sfx);
    int song_id = api->play_pcm(api->self, &song);
    set_cvar_value(cvars, MOTECH_CVAR_S_VOLUME, "1");
    set_cvar_value(cvars, MOTECH_CVAR_S_MUSICVOLUME, "1");
    EXPECT(r, audible(api, PROBE_FRAMES));
    (void)stop_and_settle(api, sfx_id);
    set_cvar_value(cvars, MOTECH_CVAR_S_MUSICVOLUME, "0");
    EXPECT(r, !audible(api, PROBE_FRAMES)); /* music only, music volume 0 */
    set_cvar_value(cvars, MOTECH_CVAR_S_MUSICVOLUME, "1");
    EXPECT(r, audible(api, PROBE_FRAMES));
    set_cvar_value(cvars, MOTECH_CVAR_S_VOLUME, "0");
    EXPECT(r, !audible(api, PROBE_FRAMES)); /* master 0 silences music too */
    (void)stop_and_settle(api, song_id);
}

/** Copies a whole string to the heap, or returns nullptr. */
static char *copy_text(const char *text) {
    size_t size = strlen(text) + 1;
    char *copy = malloc(size);
    if (copy) {
        memcpy(copy, text, size);
    }
    return copy;
}

/** Checks that the volume cvars are archived and scale the output, then restores them. */
static void audio_volume(MoTechConformance *r, const MoTechAudioApi *api, MoTechCvarRegistry *cvars,
                         const MoTechPlayDesc *loop_sfx) {
    static const char *const names[] = {MOTECH_CVAR_S_VOLUME, MOTECH_CVAR_S_SFXVOLUME,
                                        MOTECH_CVAR_S_MUSICVOLUME, MOTECH_CVAR_S_VOICEVOLUME};
    constexpr size_t count = sizeof(names) / sizeof(names[0]);
    char *saved[count] = {nullptr};
    bool ready = true;
    for (size_t i = 0; i < count; i++) {
        const MoTechCvar *cvar = motech_cvar_find(cvars, names[i]);
        EXPECT(r, cvar != nullptr && (cvar->flags & MOTECH_CVAR_ARCHIVE) != 0);
        saved[i] = cvar ? copy_text(cvar->string) : nullptr;
        ready = ready && saved[i] != nullptr;
    }
    EXPECT(r, ready);
    if (ready) {
        audio_volume_mix(r, api, cvars, loop_sfx);
    }
    for (size_t i = 0; i < count; i++) {
        if (ready) {
            set_cvar_value(cvars, names[i], saved[i]);
        }
        free(saved[i]);
    }
}

/** A gameplay hold silences the looping effect, keeps a UI cue live and releases again. */
static void audio_hold(MoTechConformance *r, const MoTechAudioApi *api,
                       const MoTechPlayDesc *loop_sfx) {
    MoTechPlayDesc cue = *loop_sfx;
    cue.audio_class = MOTECH_AUDIO_UI;
    int effect = api->play_pcm(api->self, loop_sfx);
    EXPECT(r, api->set_gameplay_hold(api->self, true) == MOTECH_OK);
    EXPECT(r, !audible(api, PROBE_FRAMES));
    int menu = api->play_pcm(api->self, &cue);
    EXPECT(r, audible(api, PROBE_FRAMES));
    EXPECT(r, stop_and_settle(api, menu) == MOTECH_OK);
    EXPECT(r, api->set_gameplay_hold(api->self, false) == MOTECH_OK);
    EXPECT(r, audible(api, PROBE_FRAMES));
    EXPECT(r, stop_and_settle(api, effect) == MOTECH_OK);
}

int motech_conformance_audio(MoTechConformance *r, const MoTechAudioApi *api,
                             MoTechCvarRegistry *cvars) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    EXPECT(r, api != nullptr);
    EXPECT(r, motech_audio_api_complete(api));
    if (!api || !motech_audio_api_complete(api)) {
        return motech_toy_verdict(r);
    }
    static int16_t tone[TONE_FRAMES];
    for (size_t i = 0; i < TONE_FRAMES; i++) {
        tone[i] = SAMPLE_LEVEL;
    }
    static int16_t blip[BLIP_FRAMES];
    for (size_t i = 0; i < BLIP_FRAMES; i++) {
        blip[i] = SAMPLE_LEVEL;
    }
    MoTechPcm loop_pcm = {tone, TONE_FRAMES, 1, SOUND_RATE_HZ};
    MoTechPcm blip_pcm = {blip, BLIP_FRAMES, 1, SOUND_RATE_HZ};
    MoTechPlayDesc loop_sfx = {
        .pcm = &loop_pcm, .audio_class = MOTECH_AUDIO_SFX, .gain = 1.0f, .loop = true};
    int16_t buf[MIX_FRAMES_MAX * 2];

    /* silence without voices, and the frame count comes back */
    EXPECT(r, api->mix_frames(api->self, buf, PROBE_FRAMES) == PROBE_FRAMES);
    EXPECT(r, silent(buf, (size_t)PROBE_FRAMES * 2));

    int voice = audio_loop_voice(r, api, &loop_sfx);
    audio_one_shot(r, api, &blip_pcm, voice);
    audio_pan_and_input(r, api, &loop_pcm);
    audio_hold(r, api, &loop_sfx);
    if (cvars) {
        audio_volume(r, api, cvars, &loop_sfx);
    }
    return motech_toy_verdict(r);
}

/* Config persistence. */

/* Key codes of f5 and of a key nothing binds, and the least binds the check leaves. */
static constexpr uint32_t F5_CODE = 0x125;
static constexpr uint32_t UNBOUND_KEY_CODE = 0x7a;
static constexpr size_t MIN_BINDS = 3;
static constexpr int KEPT_VALUE = 5;

/** Counts the places where a needle starts in a text. */
static int count_lines_with(const char *text, const char *needle) {
    int n = 0;
    for (const char *p = strstr(text, needle); p; p = strstr(p + 1, needle)) {
        n++;
    }
    return n;
}

/** Checks that the config commands are there and explain themselves. */
static void config_commands(MoTechConformance *r, MoTechConsole *con) {
    static const char *const names[] = {"writeconfig", "bind", "unbind",
                                        "unbindall",   "seta", "exec"};
    commands_explained(r, con, names, sizeof(names) / sizeof(names[0]));
    EXPECT(r, motech_config_is_complete(con));
}

/** Checks the saved text, and that loading it restores what changed after saving. */
static void config_round_trip(MoTechConformance *r, MoTechConfig *cfg, MoTechConsole *con,
                              const MoTechCvar *keep) {
    char *text = nullptr;
    EXPECT(r, motech_config_render(cfg, &text) == MOTECH_OK);
    if (text) {
        EXPECT(r, strstr(text, "seta conf_cfg_keep \"5\"") != nullptr);
        EXPECT(r, strstr(text, "conf_cfg_plain") == nullptr);
        EXPECT(r, strstr(text, "bind f5 \"set conf_cfg_hit 1; echo hit\"") != nullptr);
        EXPECT(r, strstr(text, "bind mouse1 \"+attack\"") != nullptr);
        EXPECT(r, strstr(text, "bind space \"jump\"") != nullptr);
        EXPECT(r, count_lines_with(text, "unbindall") == 1);

        EXPECT(r,
               motech_console_exec(con, "conf_cfg_keep 9; unbind f5; bind x other") == MOTECH_OK);
        EXPECT(r, motech_config_load_text(cfg, text) == MOTECH_OK);
        EXPECT(r, keep != nullptr && keep->integer == KEPT_VALUE);
        EXPECT(r, motech_config_binding(cfg, "f5") != nullptr);
        EXPECT(r, motech_config_binding(cfg, "x") == nullptr);
        EXPECT(r, motech_config_binding(cfg, "mouse1") != nullptr);
    }
    free(text);
}

/** Checks that archived cvars and binds reach the text and plain cvars do not. */
static void config_persistence(MoTechConformance *r, MoTechConfig *cfg, MoTechConsole *con,
                               MoTechCvarRegistry *cvars) {
    const MoTechCvar *keep = motech_cvar_register(cvars, "conf_cfg_keep", "1", MOTECH_CVAR_ARCHIVE);
    const MoTechCvar *plain = motech_cvar_register(cvars, "conf_cfg_plain", "1", 0);
    EXPECT(r, keep != nullptr && plain != nullptr);
    EXPECT(r, motech_console_exec(con, "conf_cfg_keep 5; conf_cfg_plain 6") == MOTECH_OK);
    EXPECT(r, motech_console_exec(con, "bind f5 \"set conf_cfg_hit 1; echo hit\"") == MOTECH_OK);
    EXPECT(r, motech_console_exec(con, "bind mouse1 +attack") == MOTECH_OK);
    EXPECT(r, motech_console_exec(con, "bind SPACE jump") == MOTECH_OK);
    EXPECT(r, motech_console_exec(con, "bind space") == MOTECH_OK);
    EXPECT(r, strstr(last_log(con), ACTION_JUMP) != nullptr);
    EXPECT(r, motech_config_bind_count(cfg) >= MIN_BINDS);
    config_round_trip(r, cfg, con, keep);
}

/** Checks that a bound key runs its command, press and release are both consumed. */
static void config_dispatch(MoTechConformance *r, MoTechConfig *cfg, MoTechConsole *con,
                            MoTechCvarRegistry *cvars) {
    MoTechInputEvent f5_down = key_event(F5_CODE, 1.0f);
    MoTechInputEvent f5_up = key_event(F5_CODE, 0.0f);
    MoTechInputEvent other = key_event(UNBOUND_KEY_CODE, 1.0f);
    EXPECT(r, motech_config_handle_input(cfg, &f5_down));
    const MoTechCvar *hit = motech_cvar_find(cvars, "conf_cfg_hit");
    EXPECT(r, hit != nullptr && hit->integer == 1);
    EXPECT(r, motech_config_handle_input(cfg, &f5_up));
    EXPECT(r, !motech_config_handle_input(cfg, &other));
    EXPECT(r, motech_console_exec(con, "unbind f5") == MOTECH_OK);
    EXPECT(r, !motech_config_handle_input(cfg, &f5_down));
}

/** Checks that bad keys, bad commands and unsafe paths are refused. */
static void config_refusals(MoTechConformance *r, MoTechConfig *cfg) {
    EXPECT(r, motech_config_bind(cfg, "nokey", "x") == MOTECH_ERR_INVALID);
    EXPECT(r, motech_config_bind(cfg, "f5", "say \"quoted\"") == MOTECH_ERR_INVALID);
    EXPECT(r, motech_config_unbind(cfg, "f12") == MOTECH_ERR_NOT_FOUND);
    EXPECT(r, !motech_config_path_valid("../config.cfg"));
    EXPECT(r, !motech_config_path_valid("/etc/passwd"));
    EXPECT(r, motech_config_path_valid("config.cfg"));
}

int motech_conformance_config(MoTechConformance *r, MoTechEngine *engine) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    EXPECT(r, engine != nullptr);
    MoTechConfig *cfg = engine ? motech_engine_config(engine) : nullptr;
    MoTechConsole *con = engine ? motech_engine_console(engine) : nullptr;
    MoTechCvarRegistry *cvars = engine ? motech_engine_cvars(engine) : nullptr;
    EXPECT(r, cfg != nullptr && con != nullptr && cvars != nullptr);
    if (!cfg || !con || !cvars) {
        return motech_toy_verdict(r);
    }
    config_commands(r, con);

    /* keep the state to put back */
    char *before = nullptr;
    EXPECT(r, motech_config_render(cfg, &before) == MOTECH_OK);
    if (!before) {
        return motech_toy_verdict(r);
    }
    config_persistence(r, cfg, con, cvars);
    config_dispatch(r, cfg, con, cvars);
    config_refusals(r, cfg);

    /* the original state comes back */
    EXPECT(r, motech_config_load_text(cfg, before) == MOTECH_OK);
    EXPECT(r, motech_config_binding(cfg, "f5") == nullptr);
    free(before);
    return motech_toy_verdict(r);
}

/* The whole suite. */

/* The output rate of the software mixer that stands in for a missing Audio plugin. */
static constexpr int SOFT_MIXER_RATE_HZ = 48000;

/** Returns the registered plugin of a kind, or nullptr without an engine or a plugin. */
static const MoTechPluginInfo *registered_plugin(MoTechEngine *engine, MoTechPluginKind kind) {
    return engine ? motech_plugin_find(motech_engine_plugins(engine), kind) : nullptr;
}

/** Runs the checks of the plugins that have no software reference, or counts them skipped. */
static void run_optional_plugins(MoTechConformance *r, MoTechEngine *engine) {
    const MoTechPluginInfo *phys = registered_plugin(engine, MOTECH_PLUGIN_PHYSICS);
    if (phys) {
        (void)motech_conformance_physics(r, (const MoTechPhysicsApi *)phys->api);
    } else {
        r->skipped++;
    }
    const MoTechPluginInfo *anim = registered_plugin(engine, MOTECH_PLUGIN_ANIMATION);
    if (anim) {
        (void)motech_conformance_animation(r, (const MoTechAnimationApi *)anim->api);
    } else {
        r->skipped++;
    }
    const MoTechPluginInfo *net = registered_plugin(engine, MOTECH_PLUGIN_NET);
    if (net) {
        (void)motech_conformance_net(r, (const MoTechNetApi *)net->api);
    } else {
        r->skipped++;
    }
}

/** Checks the registered Renderer, else the software reference. */
static void run_renderer(MoTechConformance *r, MoTechEngine *engine) {
    const MoTechPluginInfo *rend = registered_plugin(engine, MOTECH_PLUGIN_RENDERER);
    if (rend) {
        (void)motech_conformance_render(r, (const MoTechRendererApi *)rend->api);
        return;
    }
    MoTechSoftRenderer *soft = motech_soft_renderer_create();
    EXPECT(r, soft != nullptr);
    if (soft) {
        (void)motech_conformance_render(r, motech_soft_renderer_api(soft));
        motech_soft_renderer_destroy(soft);
    }
}

/** Checks the registered Audio, else the software reference. */
static void run_audio(MoTechConformance *r, MoTechEngine *engine) {
    const MoTechPluginInfo *aud = registered_plugin(engine, MOTECH_PLUGIN_AUDIO);
    if (aud) {
        (void)motech_conformance_audio(r, (const MoTechAudioApi *)aud->api,
                                       motech_engine_cvars(engine));
        return;
    }
    MoTechCvarRegistry *own = motech_cvar_registry_create();
    MoTechSoftMixer *soft =
        own ? motech_soft_mixer_create(SOFT_MIXER_RATE_HZ, own, MOTECH_AUDIO_CEILING) : nullptr;
    EXPECT(r, soft != nullptr);
    if (soft) {
        (void)motech_conformance_audio(r, motech_soft_mixer_api(soft), own);
    }
    motech_soft_mixer_destroy(soft);
    motech_cvar_registry_destroy(own);
}

/** Checks the software Scene reference, there is no scene plugin kind yet. */
static void run_scene(MoTechConformance *r) {
    MoTechSoftScene *scene = motech_soft_scene_create();
    EXPECT(r, scene != nullptr);
    if (scene) {
        (void)motech_conformance_scene(r, motech_soft_scene_api(scene));
        motech_soft_scene_destroy(scene);
    }
}

void motech_modules_run_all(MoTechConformance *r, MoTechEngine *engine, const char *scratch_dir) {
    (void)motech_conformance_console(r, engine);
    (void)motech_conformance_engine(r, engine);
    (void)motech_conformance_determinism(r, engine);
    (void)motech_conformance_rng(r, engine);
    (void)motech_conformance_pack(r, engine ? motech_engine_fs(engine) : motech_fs_host(),
                                  scratch_dir);
    (void)motech_conformance_input(r);
    (void)motech_conformance_ui(r);
    run_optional_plugins(r, engine);
    run_renderer(r, engine);
    run_audio(r, engine);
    run_scene(r);
    (void)motech_conformance_config(r, engine);
    (void)motech_conformance_timing(r, engine);
    (void)motech_conformance_viewport(r);
}

int motech_conformance_run_all(MoTechConformance *r, MoTechEngine *engine,
                               const char *scratch_dir) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    motech_modules_run_all(r, engine, scratch_dir);
    motech_netplay_run_all(r, engine);
    return motech_toy_verdict(r);
}
