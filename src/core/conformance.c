#include "motech/conformance.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "conformance_toy.h"
#include "motech/audio.h"
#include "motech/config.h"
#include "motech/fs.h"
#include "motech/pack.h"
#include "motech/render.h"
#include "motech/scene.h"
#include "motech/ui.h"

static void record(MoTechConformance *r, bool ok, const char *expr, int line) {
    char text[sizeof(r->first_failure)];
    if (ok) {
        r->passed++;
        return;
    }
    r->failed++;
    (void)snprintf(text, sizeof(text), "conformance failed (line %d): %s", line, expr);
    if (r->first_failure[0] == 0) {
        (void)snprintf(r->first_failure, sizeof(r->first_failure), "%s", text);
    }
    if (r->log) {
        r->log(r->log_user, text);
    }
}

#define EXPECT(r, cond) record((r), (cond), #cond, __LINE__)

static bool near_eq(float a, float b, float eps) {
    return fabsf(a - b) <= eps;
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
    EXPECT(r, host != nullptr);
    if (!host) {
        return verdict(r);
    }
    EXPECT(r, host->table.abi_version == MOTECH_ABI_VERSION);
    EXPECT(r, host->log && host->cvar_register && host->cvar_set && host->cmd_register);
    EXPECT(r, host->cmd_exec && host->clock && host->pack_exists && host->pack_read);
    EXPECT(r, host->pack_free && host->query_plugin && host->tick_rate);

    const MoTechPluginInfo *info = host->query_plugin(host, MOTECH_PLUGIN_GAMEMOD);
    EXPECT(r, info != nullptr);
    const MoTechGameModApi *mod = info ? (const MoTechGameModApi *)info->api : nullptr;
    EXPECT(r, mod != nullptr);
    if (mod) {
        EXPECT(r, mod->init && mod->shutdown && mod->tick && mod->render && mod->on_input);
        EXPECT(r, mod->reseed != nullptr);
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
    EXPECT(r, motech_engine_advance(engine, (double)NAN) == MOTECH_ERR_INVALID);
    EXPECT(r, motech_engine_tick_count(engine) == before + 2);
    EXPECT(r, motech_engine_advance(engine, step * 0.25) >= 0);
    return verdict(r);
}

static int write_text(const MoTechFs *fs, const char *root, const char *rel, const char *text) {
    return motech_fs_write_file(fs, root, rel, text, strlen(text));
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

int motech_conformance_pack(MoTechConformance *r, const MoTechFs *fs, const char *scratch_dir) {
    EXPECT(r, fs != nullptr);
    EXPECT(r, scratch_dir != nullptr && scratch_dir[0] == '/');
    if (!fs || !scratch_dir || scratch_dir[0] != '/') {
        return verdict(r);
    }
    EXPECT(r, fs->remove_all(fs->self, scratch_dir) == MOTECH_OK);
    EXPECT(r, motech_fs_mkdirs(fs, scratch_dir) == MOTECH_OK);
    EXPECT(r,
           write_text(fs, scratch_dir, "base/data/conf.json", "{\"layer\":\"base\"}") == MOTECH_OK);
    EXPECT(r, write_text(fs, scratch_dir, "base/data/only_base.json", "{}") == MOTECH_OK);
    EXPECT(r, write_text(fs, scratch_dir, "mods/conf_mod/data/conf.json", "{\"layer\":\"mod\"}") ==
                  MOTECH_OK);
    EXPECT(r, write_text(fs, scratch_dir, "mods/conf_mod/data/only_mod.json", "{}") == MOTECH_OK);

    MoTechVfs *plain = motech_vfs_create();
    EXPECT(r, plain != nullptr);
    if (!plain) {
        return verdict(r);
    }
    motech_vfs_set_fs(plain, fs);
    EXPECT(r, motech_vfs_mount(plain, scratch_dir, nullptr, 0) == MOTECH_OK);
    EXPECT(r, read_equals(plain, "data/conf.json", "{\"layer\":\"base\"}"));
    EXPECT(r, !motech_vfs_exists(plain, "data/only_mod.json"));
    motech_vfs_destroy(plain);

    MoTechVfs *vfs = motech_vfs_create();
    EXPECT(r, vfs != nullptr);
    if (!vfs) {
        return verdict(r);
    }
    motech_vfs_set_fs(vfs, fs);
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
    if (api.exists) {
        EXPECT(r, api.exists(api.self, "data/only_mod.json") == 1);
    }
    motech_vfs_destroy(vfs);
    EXPECT(r, fs->remove_all(fs->self, scratch_dir) == MOTECH_OK);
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
    EXPECT(r, near_eq(motech_input_axis_value(map, move), 0.0f, 1e-6f));
    tilt.value = 0.4f;
    motech_input_handle_event(map, &tilt);
    EXPECT(r, near_eq(motech_input_axis_value(map, move), 0.8f, 1e-5f));
    tilt.value = 0.9f;
    motech_input_handle_event(map, &tilt);
    EXPECT(r, near_eq(motech_input_axis_value(map, move), 1.0f, 1e-6f));
    motech_input_destroy(map);
    return verdict(r);
}

static bool rect_is(MoTechRect a, float x, float y, float w, float h) {
    return near_eq(a.x, x, 1e-3f) && near_eq(a.y, y, 1e-3f) && near_eq(a.w, w, 1e-3f) &&
           near_eq(a.h, h, 1e-3f);
}

int motech_conformance_ui(MoTechConformance *r) {
    MoTechRect cells[9];
    motech_ui_nine_slice((MoTechRect){0, 0, 100, 100}, (MoTechInsets){10, 10, 10, 10}, cells);
    EXPECT(r, rect_is(cells[0], 0, 0, 10, 10));
    EXPECT(r, rect_is(cells[4], 10, 10, 80, 80));
    EXPECT(r, rect_is(cells[8], 90, 90, 10, 10));

    EXPECT(r, rect_is(motech_ui_safe_rect(2000, 1000, 5), 100, 50, 1800, 900));
    EXPECT(r, rect_is(motech_ui_safe_rect(100, 100, 50), 15, 15, 70, 70)); /* clamped to 15 */

    MoTechUiLayout layout;
    motech_ui_layout_compute(&layout, 2000, 1000, 5, 0);
    MoTechRect tl = motech_ui_anchor_rect(&layout, MOTECH_ANCHOR_TOP_LEFT, 100, 20, 0, 0);
    EXPECT(r, rect_is(tl, layout.safe.x, layout.safe.y, 100, 20));
    MoTechRect br = motech_ui_anchor_rect(&layout, MOTECH_ANCHOR_BOTTOM_RIGHT, 100, 20, 0, 0);
    EXPECT(r, near_eq(br.x + br.w, layout.safe.x + layout.safe.w, 1e-3f));
    EXPECT(r, near_eq(br.y + br.h, layout.safe.y + layout.safe.h, 1e-3f));
    motech_ui_layout_compute(&layout, 3400, 1000, 5, 16.0f / 9.0f);
    EXPECT(r, layout.center.w <= 1000.0f * 16.0f / 9.0f + 1e-2f);

    /* transitions do not depend on the refresh rate */
    float one = motech_ui_approach(0.0f, 1.0f, 4.0f, 0.5);
    float split = motech_ui_approach(0.0f, 1.0f, 4.0f, 0.25);
    split = motech_ui_approach(split, 1.0f, 4.0f, 0.25);
    EXPECT(r, near_eq(one, split, 1e-5f));
    EXPECT(r, motech_ui_approach(0.25f, 1.0f, 4.0f, 0.0) == 0.25f);
    EXPECT(r, motech_ui_approach(0.25f, 1.0f, 4.0f, (double)INFINITY) == 1.0f);
    MoTechUiTransition t;
    motech_ui_transition_start(&t, 0.0f, 1.0f, 1.0f);
    EXPECT(r, !motech_ui_transition_done(&t));
    motech_ui_transition_advance(&t, 0.5);
    EXPECT(r, near_eq(motech_ui_transition_value(&t), 0.5f, 1e-5f));
    motech_ui_transition_advance(&t, 0.5);
    EXPECT(r, motech_ui_transition_done(&t));
    EXPECT(r, near_eq(motech_ui_transition_value(&t), 1.0f, 1e-6f));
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
    EXPECT(r, near_eq(sa.velocity.x, 2.0f, 1e-5f));
    for (int i = 0; i < 8; i++) {
        api->step(api->self, 1.0 / 64.0);
    }
    EXPECT(r, api->body_state(api->self, a, &sa) == MOTECH_OK);
    EXPECT(r, api->body_state(api->self, b, &sb) == MOTECH_OK);
    EXPECT(r, sa.position.x == sb.position.x && sa.velocity.x == sb.velocity.x);
    EXPECT(r, near_eq(sa.position.x, 2.0f * 8.0f / 64.0f, 1e-5f));
    EXPECT(r, api->body_destroy(api->self, a) == MOTECH_OK);
    EXPECT(r, api->body_destroy(api->self, b) == MOTECH_OK);
    EXPECT(r, api->body_state(api->self, a, &sa) != MOTECH_OK);
    return verdict(r);
}

/* Renderer. */

constexpr uint32_t RENDER_SIZE = 32;

static bool pixel_is(const uint8_t *buf, uint32_t x, uint32_t y, MoTechColor c, int tol) {
    const uint8_t *p = buf + ((size_t)y * RENDER_SIZE + x) * 4u;
    return abs(p[0] - c.r) <= tol && abs(p[1] - c.g) <= tol && abs(p[2] - c.b) <= tol &&
           abs(p[3] - c.a) <= tol;
}

static int failed(int status) {
    return status != MOTECH_OK ? 1 : 0;
}

/* Draws the conformance scene. Returns the number of failed calls, 0 when every call passed. */
static int render_scene(const MoTechRendererApi *api, uint8_t *out) {
    static const MoTechColor corner = {255, 255, 0, 255};
    static const MoTechColor edge = {0, 255, 255, 255};
    static const MoTechColor center = {255, 0, 255, 255};
    uint8_t tex[3 * 3 * 4];
    for (size_t i = 0; i < 9; i++) {
        bool is_corner = (i % 3 != 1) && (i / 3 != 1);
        MoTechColor c = i == 4 ? center : (is_corner ? corner : edge);
        tex[i * 4] = c.r;
        tex[i * 4 + 1] = c.g;
        tex[i * 4 + 2] = c.b;
        tex[i * 4 + 3] = c.a;
    }
    MoTechImage image = {3, 3, tex};
    int bad = 0;
    bad += failed(api->begin_frame(api->self, RENDER_SIZE, RENDER_SIZE));
    bad += failed(api->clear(api->self, (MoTechColor){10, 20, 30, 255}));
    MoTechQuad red = {{2, 2, 4, 4}, {0, 0, 0, 0}, nullptr, {255, 0, 0, 255}};
    bad += failed(api->draw_quad(api->self, &red));
    bad += failed(api->set_viewport(api->self, (MoTechViewport){16, 0, 16, 16}));
    MoTechQuad blue = {{0, 0, 100, 100}, {0, 0, 0, 0}, nullptr, {0, 0, 255, 255}};
    bad += failed(api->draw_quad(api->self, &blue));
    /* world units count from the viewport corner, so this lands on 18..30 by 2..12 */
    static const MoTechVertex tri[3] = {
        {2, 2, {255, 0, 255, 255}}, {14, 2, {255, 0, 255, 255}}, {2, 12, {255, 0, 255, 255}}};
    static const uint32_t order[3] = {0, 2, 1};
    MoTechMesh flipped = {tri, 3, order, 3};
    bad += failed(api->draw_mesh(api->self, &flipped));
    bad += failed(api->set_viewport(api->self, (MoTechViewport){0, 0, 0, 0}));
    MoTechCamera zoom = {0, 0, 2};
    bad += failed(api->set_camera(api->self, &zoom));
    MoTechQuad green = {{1, 9, 2, 2}, {0, 0, 0, 0}, nullptr, {0, 255, 0, 255}};
    bad += failed(api->draw_quad(api->self, &green));
    MoTechCamera plain = {0, 0, 1};
    bad += failed(api->set_camera(api->self, &plain));
    MoTech9Slice panel = {
        {8, 16, 16, 16}, {4, 4, 4, 4}, &image, {1, 1, 1, 1}, {255, 255, 255, 255}};
    bad += failed(api->draw_9slice(api->self, &panel));
    static const MoTechVertex flat[3] = {
        {2, 10, {255, 255, 0, 255}}, {14, 10, {0, 0, 0, 255}}, {2, 14, {0, 0, 0, 255}}};
    MoTechMesh yellow = {flat, 3, nullptr, 0};
    bad += failed(api->draw_mesh(api->self, &yellow));
    MoTechQuad glass = {{26, 20, 4, 4}, {0, 0, 0, 0}, nullptr, {255, 255, 255, 128}};
    bad += failed(api->draw_quad(api->self, &glass));
    bad += failed(api->end_frame(api->self));
    uint32_t w = 0, h = 0;
    bad +=
        failed(api->readback_rgba(api->self, out, (size_t)RENDER_SIZE * RENDER_SIZE * 4u, &w, &h));
    return bad + (w != RENDER_SIZE || h != RENDER_SIZE ? 1 : 0);
}

int motech_conformance_render(MoTechConformance *r, const MoTechRendererApi *api) {
    EXPECT(r, api != nullptr);
    EXPECT(r, motech_renderer_api_complete(api));
    if (!api || !motech_renderer_api_complete(api)) {
        return verdict(r);
    }

    /* frame rules: state and draw calls need a frame, readback needs a finished one */
    MoTechQuad dot = {{0, 0, 1, 1}, {0, 0, 0, 0}, nullptr, {1, 2, 3, 255}};
    EXPECT(r, api->draw_quad(api->self, &dot) != MOTECH_OK);
    EXPECT(r, api->clear(api->self, (MoTechColor){0, 0, 0, 255}) != MOTECH_OK);
    EXPECT(r, api->end_frame(api->self) != MOTECH_OK);
    EXPECT(r, api->begin_frame(api->self, 0, 8) != MOTECH_OK);

    uint8_t first[RENDER_SIZE * RENDER_SIZE * 4];
    uint8_t second[RENDER_SIZE * RENDER_SIZE * 4];
    EXPECT(r, render_scene(api, first) == 0);
    const uint8_t *f = first;
    EXPECT(r, pixel_is(f, 0, 0, (MoTechColor){10, 20, 30, 255}, 2));      /* clear */
    EXPECT(r, pixel_is(f, 3, 3, (MoTechColor){255, 0, 0, 255}, 2));       /* quad */
    EXPECT(r, pixel_is(f, 8, 3, (MoTechColor){10, 20, 30, 255}, 2));      /* outside the quad */
    EXPECT(r, pixel_is(f, 30, 14, (MoTechColor){0, 0, 255, 255}, 2));     /* viewport quad */
    EXPECT(r, pixel_is(f, 10, 5, (MoTechColor){10, 20, 30, 255}, 2));     /* clipped to viewport */
    EXPECT(r, pixel_is(f, 20, 4, (MoTechColor){255, 0, 255, 255}, 2));    /* either winding */
    EXPECT(r, pixel_is(f, 29, 11, (MoTechColor){0, 0, 255, 255}, 2));     /* outside the triangle */
    EXPECT(r, pixel_is(f, 4, 20, (MoTechColor){0, 255, 0, 255}, 2));      /* camera zoom */
    EXPECT(r, pixel_is(f, 7, 20, (MoTechColor){10, 20, 30, 255}, 2));     /* zoomed size */
    EXPECT(r, pixel_is(f, 9, 17, (MoTechColor){255, 255, 0, 255}, 2));    /* 9 slice corner */
    EXPECT(r, pixel_is(f, 16, 17, (MoTechColor){0, 255, 255, 255}, 2));   /* 9 slice edge */
    EXPECT(r, pixel_is(f, 16, 24, (MoTechColor){255, 0, 255, 255}, 2));   /* 9 slice center */
    EXPECT(r, pixel_is(f, 22, 30, (MoTechColor){255, 255, 0, 255}, 2));   /* 9 slice corner */
    EXPECT(r, pixel_is(f, 4, 11, (MoTechColor){255, 255, 0, 255}, 2));    /* flat triangle */
    EXPECT(r, pixel_is(f, 13, 13, (MoTechColor){10, 20, 30, 255}, 2));    /* outside it */
    EXPECT(r, pixel_is(f, 27, 21, (MoTechColor){132, 137, 142, 255}, 4)); /* alpha blend */

    /* the same calls give the same frame */
    EXPECT(r, render_scene(api, second) == 0);
    EXPECT(r,
           motech_render_hash(first, sizeof(first)) == motech_render_hash(second, sizeof(second)));

    /* readback reports the size first, and refuses a small buffer */
    uint32_t w = 0, h = 0;
    uint8_t tiny[4];
    EXPECT(r, api->readback_rgba(api->self, nullptr, 0, &w, &h) == MOTECH_ERR_FULL);
    EXPECT(r, w == RENDER_SIZE && h == RENDER_SIZE);
    EXPECT(r, api->readback_rgba(api->self, tiny, sizeof(tiny), &w, &h) == MOTECH_ERR_FULL);

    /* bad input is refused inside a frame, and the next frame still works */
    EXPECT(r, api->begin_frame(api->self, 8, 8) == MOTECH_OK);
    EXPECT(r, api->begin_frame(api->self, 8, 8) != MOTECH_OK);
    MoTech9Slice no_image = {
        {0, 0, 8, 8}, {1, 1, 1, 1}, nullptr, {1, 1, 1, 1}, {255, 255, 255, 255}};
    EXPECT(r, api->draw_9slice(api->self, &no_image) != MOTECH_OK);
    MoTechCamera bad_zoom = {0, 0, 0};
    EXPECT(r, api->set_camera(api->self, &bad_zoom) != MOTECH_OK);
    static const MoTechVertex pair[2] = {{0, 0, {1, 1, 1, 255}}, {1, 0, {1, 1, 1, 255}}};
    MoTechMesh odd = {pair, 2, nullptr, 0};
    EXPECT(r, api->draw_mesh(api->self, &odd) != MOTECH_OK);
    EXPECT(r, api->end_frame(api->self) == MOTECH_OK);
    EXPECT(r, api->readback_rgba(api->self, nullptr, 0, &w, &h) == MOTECH_ERR_FULL);
    EXPECT(r, w == 8 && h == 8);
    return verdict(r);
}

/* Scene. */

/* A floor from -4 to 4 at y = 0, seen from above at height 6 with a 90 degree field of view. */
static const MoTechSceneVertex scene_floor[4] = {{{-4, 0, -4}, {0, 1, 0}},
                                                 {{-4, 0, 4}, {0, 1, 0}},
                                                 {{4, 0, 4}, {0, 1, 0}},
                                                 {{4, 0, -4}, {0, 1, 0}}};
/* A thin shadow caster at y = 2 over the middle. */
static const MoTechSceneVertex scene_blocker[4] = {{{-0.5f, 2, -1}, {0, 1, 0}},
                                                   {{-0.5f, 2, 1}, {0, 1, 0}},
                                                   {{0.5f, 2, 1}, {0, 1, 0}},
                                                   {{0.5f, 2, -1}, {0, 1, 0}}};
/* An emissive patch over the upper left corner of the floor. */
static const MoTechSceneVertex scene_patch[4] = {{{-3.5f, 0.5f, -3.5f}, {0, 1, 0}},
                                                 {{-3.5f, 0.5f, -2.5f}, {0, 1, 0}},
                                                 {{-2.5f, 0.5f, -2.5f}, {0, 1, 0}},
                                                 {{-2.5f, 0.5f, -3.5f}, {0, 1, 0}}};
static const uint32_t scene_quad[6] = {0, 1, 2, 0, 2, 3};

typedef struct SceneCase {
    float ambient;
    const MoTechLight *light; /* may be nullptr */
    bool blocker;
    bool patch;
} SceneCase;

static int scene_render(const MoTechSceneApi *api, const SceneCase *c, uint8_t *out) {
    MoTechSceneMesh floor = {scene_floor, scene_quad, 4, 6, motech_material_default()};
    MoTechSceneMesh blocker = {scene_blocker, scene_quad, 4, 6, motech_material_default()};
    MoTechSceneMesh patch = {scene_patch, scene_quad, 4, 6, motech_material_default()};
    patch.material.base_color = (MoTechVec3){0.0f, 0.0f, 0.0f};
    patch.material.emissive = (MoTechVec3){1.0f, 0.0f, 0.0f};
    MoTechSceneGeometry geometry = {&floor, 1};
    MoTechSceneCamera camera = {{0, 6, 0}, {0, -1, 0}, {0, 0, -1}, 1.5707964f, 0.1f, 100.0f};
    MoTechSceneEnvironment env = {{c->ambient, c->ambient, c->ambient}, {0.25f, 0.25f, 0.25f}};
    int bad = 0;
    bad += failed(api->set_geometry(api->self, &geometry));
    bad += failed(api->begin_scene(api->self, RENDER_SIZE, RENDER_SIZE));
    bad += failed(api->set_camera(api->self, &camera));
    bad += failed(api->set_environment(api->self, &env));
    if (c->light) {
        bad += failed(api->submit_light(api->self, c->light));
    }
    MoTechSceneInstance inst = {&blocker, motech_mat4_identity(), nullptr};
    if (c->blocker) {
        bad += failed(api->submit_instance(api->self, &inst));
    }
    if (c->patch) {
        inst.mesh = &patch;
        bad += failed(api->submit_instance(api->self, &inst));
    }
    bad += failed(api->end_scene(api->self));
    uint32_t w = 0, h = 0;
    bad +=
        failed(api->readback_rgba(api->self, out, (size_t)RENDER_SIZE * RENDER_SIZE * 4u, &w, &h));
    /* the meshes above live on this stack, so the borrowed map must not outlive them */
    bad += failed(api->set_geometry(api->self, nullptr));
    return bad + (w != RENDER_SIZE || h != RENDER_SIZE ? 1 : 0);
}

/* The green channel stands for the brightness, every probed surface is white or gray. */
static int shade_at(const uint8_t *buf, uint32_t x, uint32_t y) {
    return buf[((size_t)y * RENDER_SIZE + x) * 4u + 1u];
}

int motech_conformance_scene(MoTechConformance *r, const MoTechSceneApi *api) {
    EXPECT(r, api != nullptr);
    EXPECT(r, motech_scene_api_complete(api));
    if (!api || !motech_scene_api_complete(api)) {
        return verdict(r);
    }

    /* the evaluator: every light type, attenuation and cones */
    MoTechLight sun = {MOTECH_LIGHT_DIRECTIONAL,
                       0,
                       {0, 0, 0},
                       {0, -1, 0},
                       {1, 1, 1},
                       3.0f,
                       {0, 0, 0, 0},
                       0,
                       0,
                       {0, 0, 0},
                       0,
                       0};
    MoTechLight bulb = sun;
    bulb.type = MOTECH_LIGHT_POINT;
    bulb.position = (MoTechVec3){0, 2, 0};
    bulb.intensity = 4.0f;
    bulb.attenuation = motech_attenuation_inverse_square(0.0f);
    MoTechLight spot = bulb;
    spot.type = MOTECH_LIGHT_SPOT;
    spot.inner_cone = 0.2f;
    spot.outer_cone = 0.5f;
    MoTechLight panel = bulb;
    panel.type = MOTECH_LIGHT_AREA;
    panel.right = (MoTechVec3){1, 0, 0};
    panel.half_width = 0.5f;
    panel.half_height = 0.5f;
    MoTechLightSample s;
    EXPECT(r, motech_light_valid(&sun) && motech_light_valid(&bulb) && motech_light_valid(&spot) &&
                  motech_light_valid(&panel));
    EXPECT(r, motech_light_sample(&sun, (MoTechVec3){5, 0, 5}, &s));
    EXPECT(r, near_eq(s.to_light.y, 1.0f, 1.0e-6f) && near_eq(s.radiance.x, 3.0f, 1.0e-6f));
    EXPECT(r, motech_light_sample(&bulb, (MoTechVec3){0, 0, 0}, &s));
    EXPECT(r, near_eq(s.distance, 2.0f, 1.0e-5f) && near_eq(s.radiance.x, 1.0f, 1.0e-5f));
    EXPECT(r, motech_light_sample(&bulb, (MoTechVec3){0, -2, 0}, &s));
    EXPECT(r, near_eq(s.radiance.x, 0.25f, 1.0e-5f));
    EXPECT(r, motech_light_sample(&spot, (MoTechVec3){0, 0, 0}, &s));
    EXPECT(r, near_eq(s.radiance.x, 1.0f, 1.0e-5f));
    EXPECT(r, !motech_light_sample(&spot, (MoTechVec3){3, 0, 0}, &s));
    EXPECT(r, motech_light_sample(&panel, (MoTechVec3){0, 0, 0}, &s));
    EXPECT(r, !motech_light_sample(&panel, (MoTechVec3){0, 4, 0}, &s));
    bulb.flags = MOTECH_LIGHT_DISABLED;
    EXPECT(r, !motech_light_sample(&bulb, (MoTechVec3){0, 0, 0}, &s));
    bulb.flags = 0;
    bulb.intensity = -1.0f;
    EXPECT(r, !motech_light_valid(&bulb));
    bulb.intensity = 4.0f;
    MoTechMaterial m = motech_material_default();
    MoTechLightSample overhead = {{0, 1, 0}, 1.0f, {1, 1, 1}};
    MoTechVec3 lit = motech_pbr_shade(&m, (MoTechVec3){0, 1, 0}, (MoTechVec3){0, 1, 0}, &overhead);
    EXPECT(r, lit.x > 0.3f && near_eq(lit.x, lit.z, 1.0e-6f));
    m.metallic = 1.0f;
    m.base_color = (MoTechVec3){1, 0, 0};
    lit = motech_pbr_shade(&m, (MoTechVec3){0, 1, 0}, (MoTechVec3){0, 1, 0}, &overhead);
    EXPECT(r, lit.x > lit.y * 4.0f);

    /* scene rules: submissions need a scene, a scene needs a camera */
    EXPECT(r, api->submit_light(api->self, &bulb) != MOTECH_OK);
    EXPECT(r, api->end_scene(api->self) != MOTECH_OK);
    EXPECT(r, api->begin_scene(api->self, 0, 8) != MOTECH_OK);
    EXPECT(r, api->readback_rgba(api->self, nullptr, 0, nullptr, nullptr) != MOTECH_OK);

    uint8_t base[RENDER_SIZE * RENDER_SIZE * 4];
    uint8_t point[RENDER_SIZE * RENDER_SIZE * 4];
    uint8_t shadow_on[RENDER_SIZE * RENDER_SIZE * 4];
    uint8_t shadow_off[RENDER_SIZE * RENDER_SIZE * 4];
    uint8_t emit[RENDER_SIZE * RENDER_SIZE * 4];
    uint8_t again[RENDER_SIZE * RENDER_SIZE * 4];
    MoTechLight sun_shadow = sun;
    sun_shadow.direction = (MoTechVec3){1, -1, 0};
    MoTechLight sun_open = sun_shadow;
    sun_shadow.flags = MOTECH_LIGHT_CAST_SHADOW;
    SceneCase c_base = {0.1f, nullptr, false, false};
    SceneCase c_point = {0.1f, &bulb, false, false};
    SceneCase c_on = {0.1f, &sun_shadow, true, false};
    SceneCase c_off = {0.1f, &sun_open, true, false};
    SceneCase c_emit = {0.0f, nullptr, false, true};
    EXPECT(r, scene_render(api, &c_base, base) == 0);
    EXPECT(r, scene_render(api, &c_point, point) == 0);
    EXPECT(r, scene_render(api, &c_on, shadow_on) == 0);
    EXPECT(r, scene_render(api, &c_off, shadow_off) == 0);
    EXPECT(r, scene_render(api, &c_emit, emit) == 0);

    /* the background, ambient only and emission without any light */
    EXPECT(r, pixel_is(base, 0, 0, (MoTechColor){128, 128, 128, 255}, 3));
    EXPECT(r, shade_at(base, 16, 16) > shade_at(emit, 16, 16) + 20);
    EXPECT(r, pixel_is(emit, 16, 16, (MoTechColor){0, 0, 0, 255}, 2));
    EXPECT(r, pixel_is(emit, 7, 7, (MoTechColor){255, 0, 0, 255}, 2));
    /* a point light falls off with distance and never darkens the ambient */
    EXPECT(r, shade_at(point, 16, 16) > shade_at(base, 16, 16) + 40);
    EXPECT(r, shade_at(point, 16, 16) > shade_at(point, 7, 16) + 30);
    EXPECT(r, shade_at(point, 7, 16) >= shade_at(base, 7, 16));
    /* a shadow flag darkens what the blocker hides and nothing else */
    EXPECT(r, shade_at(shadow_off, 21, 16) > shade_at(base, 21, 16) + 20);
    EXPECT(r, abs(shade_at(shadow_on, 21, 16) - shade_at(base, 21, 16)) <= 2);
    EXPECT(r, abs(shade_at(shadow_on, 10, 16) - shade_at(shadow_off, 10, 16)) <= 1);
    EXPECT(r, shade_at(shadow_on, 10, 16) > shade_at(base, 10, 16) + 20);
    /* the same submission gives the same pixels */
    EXPECT(r, scene_render(api, &c_point, again) == 0);
    EXPECT(r, motech_render_hash(point, sizeof(point)) == motech_render_hash(again, sizeof(again)));

    /* bad input is refused, the scene stays open and can still finish */
    EXPECT(r, api->begin_scene(api->self, 8, 8) == MOTECH_OK);
    EXPECT(r, api->begin_scene(api->self, 8, 8) != MOTECH_OK);
    EXPECT(r, api->end_scene(api->self) != MOTECH_OK);
    MoTechLight negative = bulb;
    negative.intensity = -1.0f;
    EXPECT(r, api->submit_light(api->self, &negative) != MOTECH_OK);
    EXPECT(r, api->submit_instance(api->self, nullptr) != MOTECH_OK);
    MoTechSceneInstance no_mesh = {nullptr, motech_mat4_identity(), nullptr};
    EXPECT(r, api->submit_instance(api->self, &no_mesh) != MOTECH_OK);
    MoTechSceneCamera flat = {{0, 1, 0}, {0, 0, 0}, {0, 1, 0}, 1.0f, 0.1f, 10.0f};
    EXPECT(r, api->set_camera(api->self, &flat) != MOTECH_OK);
    MoTechSceneCamera good = {{0, 1, 0}, {0, 0, 1}, {0, 1, 0}, 1.0f, 0.1f, 10.0f};
    EXPECT(r, api->set_camera(api->self, &good) == MOTECH_OK);
    /* no environment was set in this scene, and nothing is defaulted */
    EXPECT(r, api->end_scene(api->self) == MOTECH_ERR_INVALID);
    MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    EXPECT(r, api->set_environment(api->self, &dark) == MOTECH_OK);
    EXPECT(r, api->end_scene(api->self) == MOTECH_OK);
    /* the environment of the last scene does not carry over */
    EXPECT(r, api->begin_scene(api->self, 8, 8) == MOTECH_OK);
    EXPECT(r, api->set_camera(api->self, &good) == MOTECH_OK);
    EXPECT(r, api->end_scene(api->self) == MOTECH_ERR_INVALID);
    EXPECT(r, api->set_environment(api->self, &dark) == MOTECH_OK);
    EXPECT(r, api->end_scene(api->self) == MOTECH_OK);
    uint32_t w = 0, h = 0;
    EXPECT(r, api->readback_rgba(api->self, nullptr, 0, &w, &h) == MOTECH_ERR_FULL);
    EXPECT(r, w == 8 && h == 8);
    return verdict(r);
}

/* Audio. */

static bool silent(const int16_t *buf, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (buf[i] != 0) {
            return false;
        }
    }
    return true;
}

/* Mixes `frames` frames and tells whether any sample is nonzero. */
static bool audible(const MoTechAudioApi *api, size_t frames) {
    int16_t buf[512];
    size_t n = frames > 256 ? 256 : frames;
    if (api->mix_frames(api->self, buf, n) != (int)n) {
        return false;
    }
    return !silent(buf, n * 2);
}

static void set_cvar_value(MoTechCvarRegistry *cvars, const char *name, const char *value) {
    (void)motech_cvar_set(cvars, name, value);
}

int motech_conformance_audio(MoTechConformance *r, const MoTechAudioApi *api,
                             MoTechCvarRegistry *cvars) {
    EXPECT(r, api != nullptr);
    EXPECT(r, motech_audio_api_complete(api));
    if (!api || !motech_audio_api_complete(api)) {
        return verdict(r);
    }
    static int16_t tone[2048];
    for (size_t i = 0; i < 2048; i++) {
        tone[i] = 8000;
    }
    static int16_t blip[16];
    for (size_t i = 0; i < 16; i++) {
        blip[i] = 8000;
    }
    MoTechPcm loop_pcm = {tone, 2048, 1, 44100};
    MoTechPcm blip_pcm = {blip, 16, 1, 44100};
    MoTechPlayDesc loop_sfx = {&loop_pcm, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true};
    int16_t buf[512];

    /* silence without voices, and the frame count comes back */
    EXPECT(r, api->mix_frames(api->self, buf, 64) == 64);
    EXPECT(r, silent(buf, 128));

    /* a looping voice plays, centered sound is equal on both sides */
    int voice = api->play_pcm(api->self, &loop_sfx);
    EXPECT(r, voice > 0);
    EXPECT(r, api->mix_frames(api->self, buf, 64) == 64);
    EXPECT(r, buf[0] != 0 && buf[0] == buf[1]);
    EXPECT(r, audible(api, 4096)); /* still playing after a long mix: it loops */

    /* gain, stop and stale ids */
    EXPECT(r, api->set_gain(api->self, voice, 0.0f) == MOTECH_OK);
    EXPECT(r, !audible(api, 64));
    EXPECT(r, api->set_gain(api->self, voice, 1.0f) == MOTECH_OK);
    EXPECT(r, audible(api, 64));
    EXPECT(r, api->stop_voice(api->self, voice) == MOTECH_OK);
    EXPECT(r, !audible(api, 64));
    EXPECT(r, api->stop_voice(api->self, voice) == MOTECH_ERR_NOT_FOUND);
    EXPECT(r, api->set_gain(api->self, voice, 0.5f) == MOTECH_ERR_NOT_FOUND);
    EXPECT(r, api->stop_voice(api->self, 0) != MOTECH_OK);

    /* a one shot ends by itself and its id is not reused */
    MoTechPlayDesc once = {&blip_pcm, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false};
    int shot = api->play_pcm(api->self, &once);
    EXPECT(r, shot > 0 && shot != voice);
    EXPECT(r, audible(api, 8));
    for (int i = 0; i < 40; i++) {
        (void)api->mix_frames(api->self, buf, 256);
    }
    EXPECT(r, !audible(api, 256));
    EXPECT(r, api->stop_voice(api->self, shot) == MOTECH_ERR_NOT_FOUND);

    /* panning moves sound between the sides */
    MoTechPlayDesc left = {&loop_pcm, MOTECH_AUDIO_SFX, 1.0f, -1.0f, true};
    int pan = api->play_pcm(api->self, &left);
    EXPECT(r, pan > 0);
    EXPECT(r, api->mix_frames(api->self, buf, 32) == 32);
    EXPECT(r, buf[0] != 0 && buf[1] == 0);
    EXPECT(r, api->stop_voice(api->self, pan) == MOTECH_OK);

    /* bad input */
    MoTechPlayDesc none = {nullptr, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false};
    EXPECT(r, api->play_pcm(api->self, &none) < 0);
    EXPECT(r, api->play_pcm(api->self, nullptr) < 0);
    EXPECT(r, api->mix_frames(api->self, nullptr, 16) < 0);

    /* volume cvars: archived, and they scale the output */
    if (cvars) {
        const MoTechCvar *vol = motech_cvar_find(cvars, MOTECH_CVAR_S_VOLUME);
        const MoTechCvar *mus = motech_cvar_find(cvars, MOTECH_CVAR_S_MUSICVOLUME);
        EXPECT(r, vol != nullptr && (vol->flags & MOTECH_CVAR_ARCHIVE) != 0);
        EXPECT(r, mus != nullptr && (mus->flags & MOTECH_CVAR_ARCHIVE) != 0);
        if (vol && mus) {
            char vol_saved[64], mus_saved[64];
            (void)snprintf(vol_saved, sizeof(vol_saved), "%s", vol->string);
            (void)snprintf(mus_saved, sizeof(mus_saved), "%s", mus->string);
            MoTechPlayDesc song = loop_sfx;
            song.audio_class = MOTECH_AUDIO_MUSIC;
            int sfx_id = api->play_pcm(api->self, &loop_sfx);
            int song_id = api->play_pcm(api->self, &song);
            set_cvar_value(cvars, MOTECH_CVAR_S_VOLUME, "1");
            set_cvar_value(cvars, MOTECH_CVAR_S_MUSICVOLUME, "1");
            EXPECT(r, audible(api, 64));
            api->stop_voice(api->self, sfx_id);
            set_cvar_value(cvars, MOTECH_CVAR_S_MUSICVOLUME, "0");
            EXPECT(r, !audible(api, 64)); /* music only, music volume 0 */
            set_cvar_value(cvars, MOTECH_CVAR_S_MUSICVOLUME, "1");
            EXPECT(r, audible(api, 64));
            set_cvar_value(cvars, MOTECH_CVAR_S_VOLUME, "0");
            EXPECT(r, !audible(api, 64)); /* master 0 silences music too */
            api->stop_voice(api->self, song_id);
            set_cvar_value(cvars, MOTECH_CVAR_S_VOLUME, vol_saved);
            set_cvar_value(cvars, MOTECH_CVAR_S_MUSICVOLUME, mus_saved);
        }
    }
    return verdict(r);
}

/* Config persistence. */

static int count_lines_with(const char *text, const char *needle) {
    int n = 0;
    for (const char *p = strstr(text, needle); p; p = strstr(p + 1, needle)) {
        n++;
    }
    return n;
}

int motech_conformance_config(MoTechConformance *r, MoTechEngine *engine) {
    EXPECT(r, engine != nullptr);
    MoTechConfig *cfg = engine ? motech_engine_config(engine) : nullptr;
    MoTechConsole *con = engine ? motech_engine_console(engine) : nullptr;
    MoTechCvarRegistry *cvars = engine ? motech_engine_cvars(engine) : nullptr;
    EXPECT(r, cfg != nullptr && con != nullptr && cvars != nullptr);
    if (!cfg || !con || !cvars) {
        return verdict(r);
    }

    /* the commands are there and explain themselves */
    static const char *const names[] = {"writeconfig", "bind", "unbind",
                                        "unbindall",   "seta", "exec"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const char *help = motech_console_help(con, names[i]);
        EXPECT(r, motech_console_has_command(con, names[i]));
        EXPECT(r, help != nullptr && help[0] != 0);
    }
    EXPECT(r, motech_config_is_complete(con));

    /* keep the state to put back */
    char *before = nullptr;
    EXPECT(r, motech_config_render(cfg, &before) == MOTECH_OK);
    if (!before) {
        return verdict(r);
    }

    /* archived cvars and binds reach the text, plain cvars do not */
    const MoTechCvar *keep = motech_cvar_register(cvars, "conf_cfg_keep", "1", MOTECH_CVAR_ARCHIVE);
    const MoTechCvar *plain = motech_cvar_register(cvars, "conf_cfg_plain", "1", 0);
    EXPECT(r, keep != nullptr && plain != nullptr);
    EXPECT(r, motech_console_exec(con, "conf_cfg_keep 5; conf_cfg_plain 6") == MOTECH_OK);
    EXPECT(r, motech_console_exec(con, "bind f5 \"set conf_cfg_hit 1; echo hit\"") == MOTECH_OK);
    EXPECT(r, motech_console_exec(con, "bind mouse1 +attack") == MOTECH_OK);
    EXPECT(r, motech_console_exec(con, "bind SPACE jump") == MOTECH_OK);
    EXPECT(r, motech_console_exec(con, "bind space") == MOTECH_OK);
    EXPECT(r, strstr(last_log(con), "jump") != nullptr);
    EXPECT(r, motech_config_bind_count(cfg) >= 3);
    char *text = nullptr;
    EXPECT(r, motech_config_render(cfg, &text) == MOTECH_OK);
    if (text) {
        EXPECT(r, strstr(text, "seta conf_cfg_keep \"5\"") != nullptr);
        EXPECT(r, strstr(text, "conf_cfg_plain") == nullptr);
        EXPECT(r, strstr(text, "bind f5 \"set conf_cfg_hit 1; echo hit\"") != nullptr);
        EXPECT(r, strstr(text, "bind mouse1 \"+attack\"") != nullptr);
        EXPECT(r, strstr(text, "bind space \"jump\"") != nullptr);
        EXPECT(r, count_lines_with(text, "unbindall") == 1);

        /* loading the text restores everything the game changed after saving */
        EXPECT(r,
               motech_console_exec(con, "conf_cfg_keep 9; unbind f5; bind x other") == MOTECH_OK);
        EXPECT(r, motech_config_load_text(cfg, text) == MOTECH_OK);
        EXPECT(r, keep != nullptr && keep->integer == 5);
        EXPECT(r, motech_config_binding(cfg, "f5") != nullptr);
        EXPECT(r, motech_config_binding(cfg, "x") == nullptr);
        EXPECT(r, motech_config_binding(cfg, "mouse1") != nullptr);
    }
    free(text);

    /* a bound key runs its command, press and release are both consumed */
    MoTechInputEvent f5_down = key_event(0x125, 1.0f);
    MoTechInputEvent f5_up = key_event(0x125, 0.0f);
    MoTechInputEvent other = key_event(0x7a, 1.0f);
    EXPECT(r, motech_config_handle_input(cfg, &f5_down));
    const MoTechCvar *hit = motech_cvar_find(cvars, "conf_cfg_hit");
    EXPECT(r, hit != nullptr && hit->integer == 1);
    EXPECT(r, motech_config_handle_input(cfg, &f5_up));
    EXPECT(r, !motech_config_handle_input(cfg, &other));
    EXPECT(r, motech_console_exec(con, "unbind f5") == MOTECH_OK);
    EXPECT(r, !motech_config_handle_input(cfg, &f5_down));

    /* bad keys, bad commands and unsafe paths are refused */
    EXPECT(r, motech_config_bind(cfg, "nokey", "x") == MOTECH_ERR_INVALID);
    EXPECT(r, motech_config_bind(cfg, "f5", "say \"quoted\"") == MOTECH_ERR_INVALID);
    EXPECT(r, motech_config_unbind(cfg, "f12") == MOTECH_ERR_NOT_FOUND);
    EXPECT(r, !motech_config_path_valid("../config.cfg"));
    EXPECT(r, !motech_config_path_valid("/etc/passwd"));
    EXPECT(r, motech_config_path_valid("config.cfg"));

    /* the original state comes back */
    EXPECT(r, motech_config_load_text(cfg, before) == MOTECH_OK);
    EXPECT(r, motech_config_binding(cfg, "f5") == nullptr);
    free(before);
    return verdict(r);
}

int motech_conformance_run_all(MoTechConformance *r, MoTechEngine *engine,
                               const char *scratch_dir) {
    (void)motech_conformance_console(r, engine);
    (void)motech_conformance_engine(r, engine);
    (void)motech_conformance_rng(r, engine);
    (void)motech_conformance_pack(r, engine ? motech_engine_fs(engine) : motech_fs_posix(),
                                  scratch_dir);
    (void)motech_conformance_input(r);
    (void)motech_conformance_ui(r);
    const MoTechPluginInfo *phys =
        engine ? motech_plugin_find(motech_engine_plugins(engine), MOTECH_PLUGIN_PHYSICS) : nullptr;
    if (phys) {
        (void)motech_conformance_physics(r, (const MoTechPhysicsApi *)phys->api);
    } else {
        r->skipped++;
    }
    const MoTechPluginInfo *net =
        engine ? motech_plugin_find(motech_engine_plugins(engine), MOTECH_PLUGIN_NET) : nullptr;
    if (net) {
        (void)motech_conformance_net(r, (const MoTechNetApi *)net->api);
    } else {
        r->skipped++;
    }

    /* Renderer and Audio: the registered plugin, else the software reference */
    const MoTechPluginInfo *rend =
        engine ? motech_plugin_find(motech_engine_plugins(engine), MOTECH_PLUGIN_RENDERER)
               : nullptr;
    if (rend) {
        (void)motech_conformance_render(r, (const MoTechRendererApi *)rend->api);
    } else {
        MoTechSoftRenderer *soft = motech_soft_renderer_create();
        EXPECT(r, soft != nullptr);
        if (soft) {
            (void)motech_conformance_render(r, motech_soft_renderer_api(soft));
            motech_soft_renderer_destroy(soft);
        }
    }
    const MoTechPluginInfo *aud =
        engine ? motech_plugin_find(motech_engine_plugins(engine), MOTECH_PLUGIN_AUDIO) : nullptr;
    if (aud) {
        (void)motech_conformance_audio(r, (const MoTechAudioApi *)aud->api,
                                       motech_engine_cvars(engine));
    } else {
        MoTechCvarRegistry *own = motech_cvar_registry_create();
        MoTechSoftMixer *soft = own ? motech_soft_mixer_create(48000, own) : nullptr;
        EXPECT(r, soft != nullptr);
        if (soft) {
            (void)motech_conformance_audio(r, motech_soft_mixer_api(soft), own);
        }
        motech_soft_mixer_destroy(soft);
        motech_cvar_registry_destroy(own);
    }
    /* Scene: the software reference, there is no scene plugin kind yet */
    MoTechSoftScene *scene = motech_soft_scene_create();
    EXPECT(r, scene != nullptr);
    if (scene) {
        (void)motech_conformance_scene(r, motech_soft_scene_api(scene));
        motech_soft_scene_destroy(scene);
    }
    (void)motech_conformance_config(r, engine);
    (void)motech_conformance_timing(r, engine);
    (void)motech_conformance_viewport(r);
    motech_netplay_run_all(r, engine);
    return verdict(r);
}
