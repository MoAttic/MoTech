#include "motech/conformance.h"

#include <ftw.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "motech/pack.h"
#include "motech/ui.h"

static void record(MoTechConformance *r, bool ok, const char *expr, int line) {
    char text[sizeof(r->first_failure)];
    if (ok) {
        r->passed++;
        return;
    }
    r->failed++;
    snprintf(text, sizeof(text), "conformance failed (line %d): %s", line, expr);
    if (r->first_failure[0] == 0) {
        snprintf(r->first_failure, sizeof(r->first_failure), "%s", text);
    }
    if (r->log) {
        r->log(r->log_user, text);
    }
}

#define EXPECT(r, cond) record((r), (cond), #cond, __LINE__)

static bool near_eq(double a, double b, double eps) {
    return fabs(a - b) <= eps;
}

static int verdict(const MoTechConformance *r) {
    return r->failed == 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

void motech_conformance_init(MoTechConformance *report, MoTechConformanceLogFn log, void *user) {
    memset(report, 0, sizeof(*report));
    report->log = log;
    report->log_user = user;
}

static const char *last_log(MoTechConsole *con) {
    size_t n = motech_console_log_count(con);
    const char *line = n ? motech_console_log_line(con, n - 1) : nullptr;
    return line ? line : "";
}

static MoTechInputEvent key_event(uint32_t code, float value) {
    return (MoTechInputEvent){MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, code, value, 0, 0};
}

int motech_conformance_console(MoTechConformance *r, MoTechEngine *engine) {
    EXPECT(r, engine != nullptr);
    MoTechConsole *con = engine ? motech_engine_console(engine) : nullptr;
    MoTechCvarRegistry *cvars = engine ? motech_engine_cvars(engine) : nullptr;
    EXPECT(r, con != nullptr);
    EXPECT(r, cvars != nullptr);
    if (!con || !cvars) {
        return verdict(r);
    }

    /* demanded: every built in command exists and explains itself */
    static const char *const builtins[] = {"help",   "cvarlist", "cmdlist", "set",     "get",
                                           "toggle", "echo",     "exec",    "history", "clear"};
    EXPECT(r, motech_console_is_complete(con));
    for (size_t i = 0; i < sizeof(builtins) / sizeof(builtins[0]); i++) {
        const char *help = motech_console_help(con, builtins[i]);
        EXPECT(r, motech_console_has_command(con, builtins[i]));
        EXPECT(r, help != nullptr && help[0] != 0);
    }

    /* cvars through set, get, toggle and the bare name form */
    const MoTechCvar *cv = motech_cvar_register(cvars, "conf_value", "3", MOTECH_CVAR_ARCHIVE);
    EXPECT(r, cv != nullptr && cv->integer == 3);
    EXPECT(r, motech_console_exec(con, "set conf_value 7") == MOTECH_OK);
    EXPECT(r, cv != nullptr && cv->integer == 7);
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

    /* commands, echo, errors */
    EXPECT(r, motech_console_exec(con, "echo conformance // comment") == MOTECH_OK);
    EXPECT(r, strcmp(last_log(con), "conformance") == 0);
    EXPECT(r, motech_console_exec(con, "no_such_command_here") == MOTECH_ERR_NOT_FOUND);
    EXPECT(r, motech_console_exec(con, "cmdlist") == MOTECH_OK);
    EXPECT(r, strstr(last_log(con), "commands") != nullptr);
    EXPECT(r, motech_console_exec(con, "help echo") == MOTECH_OK);
    EXPECT(r, strncmp(last_log(con), "echo:", 5) == 0);

    /* open and close with input capture routing */
    bool was_open = motech_console_is_open(con);
    motech_console_set_open(con, false);
    MoTechInputEvent fire = key_event(42, 1.0f);
    MoTechInputEvent toggle_down = key_event(MOTECH_CONSOLE_TOGGLE_CODE, 1.0f);
    MoTechInputEvent toggle_up = key_event(MOTECH_CONSOLE_TOGGLE_CODE, 0.0f);
    EXPECT(r, !motech_console_handle_input(con, &fire));
    EXPECT(r, motech_console_handle_input(con, &toggle_down));
    EXPECT(r, motech_console_is_open(con));
    EXPECT(r, motech_console_handle_input(con, &toggle_up));
    EXPECT(r, motech_console_is_open(con)); /* release does not toggle again */
    EXPECT(r, motech_console_handle_input(con, &fire));
    MoTechInputEvent motion = {MOTECH_INPUT_MOTION, MOTECH_DEVICE_MOUSE, 0, 0, 3, 4};
    EXPECT(r, motech_console_handle_input(con, &motion));

    /* line editor, submit and history while open */
    motech_console_input_text(con, "echo typed");
    motech_console_input_text(con, "X");
    motech_console_input_backspace(con);
    EXPECT(r, strcmp(motech_console_input_line(con), "echo typed") == 0);
    size_t history = motech_console_history_count(con);
    EXPECT(r, motech_console_submit(con) == MOTECH_OK);
    EXPECT(r, motech_console_input_line(con)[0] == 0);
    EXPECT(r, motech_console_history_count(con) ==
                  (history < MOTECH_CONSOLE_HISTORY_LINES ? history + 1 : history));
    const char *recent = motech_console_history_line(con, motech_console_history_count(con) - 1);
    EXPECT(r, recent != nullptr && strcmp(recent, "echo typed") == 0);
    EXPECT(r, strcmp(last_log(con), "typed") == 0);
    EXPECT(r, motech_console_exec(con, "history") == MOTECH_OK);
    EXPECT(r, strstr(last_log(con), "echo typed") != nullptr);

    EXPECT(r, motech_console_handle_input(con, &toggle_down));
    EXPECT(r, !motech_console_is_open(con));
    EXPECT(r, !motech_console_handle_input(con, &fire));
    motech_console_set_open(con, was_open);

    /* log ring keeps only the newest lines, clear empties it */
    for (size_t i = 0; i < MOTECH_CONSOLE_LOG_LINES + 5; i++) {
        motech_console_print(con, "ring");
    }
    EXPECT(r, motech_console_log_count(con) == MOTECH_CONSOLE_LOG_LINES);
    EXPECT(r, motech_console_exec(con, "clear") == MOTECH_OK);
    EXPECT(r, motech_console_log_count(con) == 0);
    return verdict(r);
}

int motech_conformance_engine(MoTechConformance *r, MoTechEngine *engine) {
    EXPECT(r, engine != nullptr);
    if (!engine) {
        return verdict(r);
    }
    const MoTechHost *host = motech_engine_host(engine);
    EXPECT(r, host != nullptr && host->abi_version == MOTECH_ABI_VERSION);
    EXPECT(r, host->log && host->cvar_register && host->cvar_set && host->cmd_register);
    EXPECT(r, host->cmd_exec && host->clock && host->pack_exists && host->pack_read);
    EXPECT(r, host->pack_free && host->query_plugin);

    const MoTechPluginInfo *info = host->query_plugin(host, MOTECH_PLUGIN_GAMEMOD);
    EXPECT(r, info != nullptr);
    const MoTechGameModApi *mod = info ? (const MoTechGameModApi *)info->api : nullptr;
    EXPECT(r, mod != nullptr);
    if (mod) {
        EXPECT(r, mod->init && mod->shutdown && mod->tick && mod->render && mod->on_input);
    }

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
    EXPECT(r, motech_engine_advance(engine, NAN) == MOTECH_ERR_INVALID);
    EXPECT(r, motech_engine_tick_count(engine) == before + 2);
    EXPECT(r, motech_engine_advance(engine, step * 0.25) >= 0);
    return verdict(r);
}

static int rm_entry(const char *path, const struct stat *sb, int flag, struct FTW *ftw) {
    (void)sb;
    (void)flag;
    (void)ftw;
    return remove(path);
}

static void make_dirs(const char *path) {
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", path);
    for (char *p = buf + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(buf, 0777);
            *p = '/';
        }
    }
    mkdir(buf, 0777);
}

static void write_text(const char *root, const char *rel, const char *text) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", root, rel);
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        make_dirs(dir);
    }
    FILE *f = fopen(path, "wb");
    if (f) {
        fwrite(text, 1, strlen(text), f);
        fclose(f);
    }
}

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

int motech_conformance_pack(MoTechConformance *r, const char *scratch_dir) {
    EXPECT(r, scratch_dir != nullptr && scratch_dir[0] == '/');
    if (!scratch_dir || scratch_dir[0] != '/') {
        return verdict(r);
    }
    nftw(scratch_dir, rm_entry, 16, FTW_DEPTH | FTW_PHYS);
    make_dirs(scratch_dir);
    write_text(scratch_dir, "base/data/conf.json", "{\"layer\":\"base\"}");
    write_text(scratch_dir, "base/data/only_base.json", "{}");
    write_text(scratch_dir, "mods/conf_mod/data/conf.json", "{\"layer\":\"mod\"}");
    write_text(scratch_dir, "mods/conf_mod/data/only_mod.json", "{}");

    MoTechVfs *plain = motech_vfs_create();
    EXPECT(r, plain != nullptr);
    if (!plain) {
        return verdict(r);
    }
    EXPECT(r, motech_vfs_mount(plain, scratch_dir, nullptr, 0) == MOTECH_OK);
    EXPECT(r, read_equals(plain, "data/conf.json", "{\"layer\":\"base\"}"));
    EXPECT(r, !motech_vfs_exists(plain, "data/only_mod.json"));
    motech_vfs_destroy(plain);

    MoTechVfs *vfs = motech_vfs_create();
    const char *mods[] = {"conf_mod"};
    EXPECT(r, motech_vfs_mount(vfs, scratch_dir, mods, 1) == MOTECH_OK);
    EXPECT(r, motech_vfs_layer_count(vfs) == 2);
    size_t layer = 0;
    EXPECT(r, motech_vfs_resolve(vfs, "data/conf.json", nullptr, 0, &layer) == MOTECH_OK);
    EXPECT(r, layer == 1);
    EXPECT(r, read_equals(vfs, "data/conf.json", "{\"layer\":\"mod\"}"));
    EXPECT(r, motech_vfs_exists(vfs, "data/only_base.json"));
    EXPECT(r, motech_vfs_exists(vfs, "data/only_mod.json"));
    EXPECT(r, !motech_vfs_exists(vfs, "data/missing.json"));
    EXPECT(r, !motech_vfs_exists(vfs, "../escape.json"));
    size_t problems = 99;
    EXPECT(r, motech_vfs_validate(vfs, nullptr, nullptr, &problems) == MOTECH_OK);
    EXPECT(r, problems == 0);

    MoTechPackApi api;
    motech_vfs_pack_api(vfs, &api);
    EXPECT(r, api.exists && api.read && api.release);
    EXPECT(r, api.exists(api.self, "data/only_mod.json") == 1);
    motech_vfs_destroy(vfs);
    nftw(scratch_dir, rm_entry, 16, FTW_DEPTH | FTW_PHYS);
    return verdict(r);
}

int motech_conformance_input(MoTechConformance *r) {
    MoTechInputMap *map = motech_input_create();
    EXPECT(r, map != nullptr);
    if (!map) {
        return verdict(r);
    }
    int jump = motech_input_define_action(map, "jump");
    int move = motech_input_define_axis(map, "move", 1);
    EXPECT(r, jump >= 0 && move >= 0);
    EXPECT(r, motech_input_define_action(map, "jump") == jump);
    EXPECT(r, motech_input_find_action(map, "jump") == jump);
    MoTechInputSource key_a = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 10};
    MoTechInputSource key_b = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 11};
    EXPECT(r, motech_input_bind_action(map, jump, key_a) == MOTECH_OK);

    MoTechInputEvent press = key_event(10, 1.0f);
    MoTechInputEvent release = key_event(10, 0.0f);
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
    MoTechInputEvent press_b = key_event(11, 1.0f);
    motech_input_handle_event(map, &press_b);
    EXPECT(r, motech_input_action_down(map, jump));

    /* axis: dead zone, scale and clamp, no smoothing */
    MoTechInputSource stick = {MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, 0};
    EXPECT(r, motech_input_bind_axis(map, move, stick, 2.0f, 0.1f) == MOTECH_OK);
    MoTechInputEvent tilt = {MOTECH_INPUT_AXIS, MOTECH_DEVICE_GAMEPAD, 0, 0.05f, 0, 0};
    motech_input_begin_frame(map);
    motech_input_handle_event(map, &tilt);
    EXPECT(r, near_eq(motech_input_axis_value(map, move), 0.0, 1e-6));
    tilt.value = 0.4f;
    motech_input_handle_event(map, &tilt);
    EXPECT(r, near_eq(motech_input_axis_value(map, move), 0.8, 1e-5));
    tilt.value = 0.9f;
    motech_input_handle_event(map, &tilt);
    EXPECT(r, near_eq(motech_input_axis_value(map, move), 1.0, 1e-6));
    motech_input_destroy(map);
    return verdict(r);
}

static bool rect_is(MoTechRect a, float x, float y, float w, float h) {
    return near_eq(a.x, x, 1e-3) && near_eq(a.y, y, 1e-3) && near_eq(a.w, w, 1e-3) &&
           near_eq(a.h, h, 1e-3);
}

int motech_conformance_ui(MoTechConformance *r) {
    MoTechRect cells[9];
    motech_ui_nine_slice((MoTechRect){0, 0, 100, 100}, (MoTechInsets){10, 10, 10, 10}, cells);
    EXPECT(r, rect_is(cells[0], 0, 0, 10, 10));
    EXPECT(r, rect_is(cells[4], 10, 10, 80, 80));
    EXPECT(r, rect_is(cells[8], 90, 90, 10, 10));

    EXPECT(r, rect_is(motech_ui_safe_rect(1920, 1080, 5), 96, 54, 1728, 972));
    EXPECT(r, rect_is(motech_ui_safe_rect(100, 100, 50), 15, 15, 70, 70)); /* clamped to 15 */

    MoTechUiLayout layout;
    motech_ui_layout_compute(&layout, 1920, 1080, 5, 0);
    MoTechRect tl = motech_ui_anchor_rect(&layout, MOTECH_ANCHOR_TOP_LEFT, 100, 20, 0, 0);
    EXPECT(r, rect_is(tl, layout.safe.x, layout.safe.y, 100, 20));
    MoTechRect br = motech_ui_anchor_rect(&layout, MOTECH_ANCHOR_BOTTOM_RIGHT, 100, 20, 0, 0);
    EXPECT(r, near_eq(br.x + br.w, layout.safe.x + layout.safe.w, 1e-3));
    EXPECT(r, near_eq(br.y + br.h, layout.safe.y + layout.safe.h, 1e-3));
    motech_ui_layout_compute(&layout, 3440, 1080, 5, 16.0f / 9.0f);
    EXPECT(r, layout.center.w <= 1080.0f * 16.0f / 9.0f + 1e-2f);

    /* transitions do not depend on the refresh rate */
    float one = motech_ui_approach(0.0f, 1.0f, 4.0f, 0.5);
    float split = motech_ui_approach(0.0f, 1.0f, 4.0f, 0.25);
    split = motech_ui_approach(split, 1.0f, 4.0f, 0.25);
    EXPECT(r, near_eq(one, split, 1e-5));
    EXPECT(r, motech_ui_approach(0.25f, 1.0f, 4.0f, 0.0) == 0.25f);
    EXPECT(r, motech_ui_approach(0.25f, 1.0f, 4.0f, INFINITY) == 1.0f);
    MoTechUiTransition t;
    motech_ui_transition_start(&t, 0.0f, 1.0f, 1.0f);
    EXPECT(r, !motech_ui_transition_done(&t));
    motech_ui_transition_advance(&t, 0.5);
    EXPECT(r, near_eq(motech_ui_transition_value(&t), 0.5, 1e-5));
    motech_ui_transition_advance(&t, 0.5);
    EXPECT(r, motech_ui_transition_done(&t));
    EXPECT(r, near_eq(motech_ui_transition_value(&t), 1.0, 1e-6));
    return verdict(r);
}

int motech_conformance_physics(MoTechConformance *r, const MoTechPhysicsApi *api) {
    EXPECT(r, api != nullptr);
    if (!api) {
        return verdict(r);
    }
    EXPECT(r, api->set_gravity && api->step && api->body_create && api->body_destroy);
    EXPECT(r, api->body_state && api->body_impulse && api->raycast);
    EXPECT(r, api->ragdoll_create && api->ragdoll_destroy && api->ragdoll_bone);
    if (!(api->set_gravity && api->step && api->body_create && api->body_destroy &&
          api->body_state && api->body_impulse && api->raycast)) {
        return verdict(r);
    }
    api->set_gravity(api->self, motech_vec3(0, 0, 0));
    MoTechBodyDesc desc = {MOTECH_SHAPE_SPHERE, {0.5f, 0, 0}, {0, 0, 0}, 2.0f};
    MoTechBodyId a = api->body_create(api->self, &desc);
    MoTechBodyId b = api->body_create(api->self, &desc);
    EXPECT(r, a != 0 && b != 0 && a != b);

    MoTechRayHit hit;
    EXPECT(r, api->raycast(api->self, motech_vec3(-10, 0, 0), motech_vec3(1, 0, 0), 50, &hit) == 1);
    EXPECT(r, api->raycast(api->self, motech_vec3(-10, 5, 0), motech_vec3(1, 0, 0), 50, &hit) == 0);

    /* impulse changes velocity by impulse over mass, identical bodies stay identical */
    EXPECT(r, api->body_impulse(api->self, a, motech_vec3(4, 0, 0)) == MOTECH_OK);
    EXPECT(r, api->body_impulse(api->self, b, motech_vec3(4, 0, 0)) == MOTECH_OK);
    MoTechBodyState sa, sb;
    EXPECT(r, api->body_state(api->self, a, &sa) == MOTECH_OK);
    EXPECT(r, near_eq(sa.velocity.x, 2.0, 1e-5));
    for (int i = 0; i < 8; i++) {
        api->step(api->self, 1.0 / 64.0);
    }
    EXPECT(r, api->body_state(api->self, a, &sa) == MOTECH_OK);
    EXPECT(r, api->body_state(api->self, b, &sb) == MOTECH_OK);
    EXPECT(r, sa.position.x == sb.position.x && sa.velocity.x == sb.velocity.x);
    EXPECT(r, near_eq(sa.position.x, 2.0 * 8.0 / 64.0, 1e-5));
    EXPECT(r, api->body_destroy(api->self, a) == MOTECH_OK);
    EXPECT(r, api->body_destroy(api->self, b) == MOTECH_OK);
    EXPECT(r, api->body_state(api->self, a, &sa) != MOTECH_OK);
    return verdict(r);
}

int motech_conformance_run_all(MoTechConformance *r, MoTechEngine *engine,
                               const char *scratch_dir) {
    (void)motech_conformance_console(r, engine);
    (void)motech_conformance_engine(r, engine);
    (void)motech_conformance_pack(r, scratch_dir);
    (void)motech_conformance_input(r);
    (void)motech_conformance_ui(r);
    const MoTechPluginInfo *phys =
        engine ? motech_plugin_find(motech_engine_plugins(engine), MOTECH_PLUGIN_PHYSICS) : nullptr;
    if (phys) {
        (void)motech_conformance_physics(r, (const MoTechPhysicsApi *)phys->api);
    } else {
        r->skipped++;
    }
    return verdict(r);
}
