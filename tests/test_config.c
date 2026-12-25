#include <math.h>

#include "memfs.h"
#include "motech/config.h"
#include "motech/conformance.h"
#include "motech/engine.h"
#include "stateless.h"

static const char SCRATCH[] = "/mem/config";

typedef struct Rig {
    MemFs fs;
    MoTechCvarRegistry *cvars;
    MoTechConsole *con;
    MoTechConfig *cfg;
} Rig;

static void rig_open(Rig *r, const char *dir) {
    memfs_init(&r->fs);
    r->cvars = motech_cvar_registry_create();
    r->con = motech_console_create(r->cvars);
    r->cfg = motech_config_create(r->con, r->cvars, dir);
    CHECK(r->cfg != nullptr);
    motech_config_set_fs(r->cfg, &r->fs.api);
    if (dir != nullptr) {
        CHECK_EQ(motech_fs_mkdirs(&r->fs.api, dir), MOTECH_OK);
    }
}

static void rig_close(Rig *r) {
    motech_config_destroy(r->cfg);
    motech_console_destroy(r->con);
    motech_cvar_registry_destroy(r->cvars);
    memfs_free(&r->fs);
}

static const char *last(const Rig *r) {
    size_t n = motech_console_log_count(r->con);
    return n ? motech_console_log_line(r->con, n - 1) : "";
}

static void test_keys(void) {
    MoTechInputSource s;
    char name[16];
    /* every key name parses and formats back to itself */
    char single[2] = {0, 0};
    for (int c = '!'; c <= '~'; c++) {
        single[0] = (char)c;
        if (c == ';' || c == '"' || (c >= 'A' && c <= 'Z')) {
            continue;
        }
        CHECK_EQ(motech_config_key_parse(single, &s), MOTECH_OK);
        CHECK_EQ(s.device, (uint32_t)MOTECH_DEVICE_KEYBOARD);
        CHECK_EQ(s.code, (uint32_t)c);
        CHECK(motech_config_key_format(s, name));
        CHECK_STR(name, single);
    }
    static const char *const names[] = {"space",     "enter",  "tab",  "escape", "backspace",
                                        "delete",    "up",     "down", "left",   "right",
                                        "semicolon", "quote",  "f1",   "f2",     "f12",
                                        "mouse1",    "mouse8", "pad0", "pad31"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        CHECK_EQ(motech_config_key_parse(names[i], &s), MOTECH_OK);
        CHECK_EQ(s.type, (uint32_t)MOTECH_INPUT_BUTTON);
        CHECK(motech_config_key_format(s, name));
        CHECK_STR(name, names[i]);
    }
    CHECK_EQ(motech_config_key_parse("SPACE", &s), MOTECH_OK);
    CHECK_EQ(s.code, 0x20u);
    CHECK_EQ(motech_config_key_parse("A", &s), MOTECH_OK);
    CHECK_EQ(s.code, (uint32_t)'a');
    CHECK_EQ(motech_config_key_parse("F5", &s), MOTECH_OK);
    CHECK_EQ(s.code, 0x125u);
    CHECK_EQ(motech_config_key_parse("mouse2", &s), MOTECH_OK);
    CHECK_EQ(s.device, (uint32_t)MOTECH_DEVICE_MOUSE);
    CHECK_EQ(s.code, 2u);
    CHECK_EQ(motech_config_key_parse("pad3", &s), MOTECH_OK);
    CHECK_EQ(s.device, (uint32_t)MOTECH_DEVICE_GAMEPAD);

    static const char *const bad[] = {"",      "f0",       "f13",   "f01", "mouse0", "mouse9",
                                      "pad32", "pad-1",    "ab",    ";",   "\"",     " ",
                                      "esc",   "spacebar", "mouse", "pad", "upp"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_config_key_parse(bad[i], &s), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_config_key_parse(nullptr, &s), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_key_parse("a", nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_key_parse("averyveryverylongkeyname", &s), MOTECH_ERR_INVALID);

    /* formatting refuses what has no name */
    MoTechInputSource axis = {MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, 1};
    MoTechInputSource upper = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 'A'};
    MoTechInputSource odd = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 0x9999};
    MoTechInputSource mouse0 = {MOTECH_DEVICE_MOUSE, MOTECH_INPUT_BUTTON, 0};
    CHECK(!motech_config_key_format(axis, name));
    CHECK(!motech_config_key_format(upper, name));
    CHECK(!motech_config_key_format(odd, name));
    CHECK(!motech_config_key_format(mouse0, name));
    CHECK_EQ(name[0], 0);
}

static void test_modifier_keys(void) {
    static const struct {
        const char *name;
        const char *upper;
        uint32_t code;
    } keys[] = {{"lshift", "LSHIFT", 0x130}, {"lctrl", "LCtrl", 0x131}, {"lalt", "LAlt", 0x132},
                {"rshift", "RShift", 0x133}, {"rctrl", "RCTRL", 0x134}, {"ralt", "RAlt", 0x135}};
    MoTechInputSource s;
    char name[16];
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        CHECK_EQ(motech_config_key_parse(keys[i].name, &s), MOTECH_OK);
        CHECK_EQ(s.device, (uint32_t)MOTECH_DEVICE_KEYBOARD);
        CHECK_EQ(s.type, (uint32_t)MOTECH_INPUT_BUTTON);
        CHECK_EQ(s.code, keys[i].code);
        CHECK(motech_config_key_format(s, name));
        CHECK_STR(name, keys[i].name);
        CHECK_EQ(motech_config_key_parse(keys[i].upper, &s), MOTECH_OK);
        CHECK_EQ(s.code, keys[i].code);
    }

    static const char *const bad[] = {"shift",   "ctrl",     "alt",   "lshif",
                                      "lshift1", "lcontrol", "l alt", "ralt "};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_config_key_parse(bad[i], &s), MOTECH_ERR_INVALID);
    }

    MoTechInputSource past = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 0x136};
    MoTechInputSource mouse = {MOTECH_DEVICE_MOUSE, MOTECH_INPUT_BUTTON, 0x130};
    CHECK(!motech_config_key_format(past, name));
    CHECK(!motech_config_key_format(mouse, name));

    /* a modifier bind renders under the name that binds it again */
    Rig r;
    rig_open(&r, nullptr);
    CHECK_EQ(motech_config_bind(r.cfg, "LShift", "+sprint"), MOTECH_OK);
    char *text = nullptr;
    CHECK_EQ(motech_config_render(r.cfg, &text), MOTECH_OK);
    CHECK(text != nullptr && strstr(text, "bind lshift \"+sprint\"") != nullptr);
    free(text);
    rig_close(&r);
}

static void test_commands(void) {
    Rig r;
    rig_open(&r, nullptr);
    CHECK(motech_config_is_complete(r.con));
    CHECK(!motech_config_is_complete(nullptr));
    for (const char *const *n =
             (const char *const[]){"writeconfig", "bind", "unbind", "unbindall", "seta", nullptr};
         *n; n++) {
        CHECK(motech_console_has_command(r.con, *n));
        CHECK(motech_console_help(r.con, *n)[0] != 0);
    }

    /* a second config on the same console cannot take the commands */
    CHECK(motech_config_create(r.con, r.cvars, nullptr) == nullptr);
    CHECK(motech_config_create(nullptr, r.cvars, nullptr) == nullptr);
    CHECK(motech_config_is_complete(r.con));

    CHECK_EQ(motech_console_exec(r.con, "bind a say hello world"), MOTECH_OK);
    CHECK_STR(motech_config_binding(r.cfg, "a"), "say hello world");
    CHECK_EQ(motech_console_exec(r.con, "bind a"), MOTECH_OK);
    CHECK_STR(last(&r), "\"a\" = \"say hello world\"");
    CHECK_EQ(motech_console_exec(r.con, "bind b"), MOTECH_OK);
    CHECK_STR(last(&r), "\"b\" is not bound");
    CHECK_EQ(motech_console_exec(r.con, "bind"), MOTECH_OK);
    CHECK_STR(last(&r), "usage: bind <key> [command]");
    CHECK_EQ(motech_console_exec(r.con, "bind nokey x"), MOTECH_OK);
    CHECK(strstr(last(&r), "cannot bind") != nullptr);
    CHECK_EQ(motech_config_bind_count(r.cfg), 1u);

    /* quotes keep a statement list in one command, a rebind replaces */
    CHECK_EQ(motech_console_exec(r.con, "bind F1 \"set x 1; set y 2\""), MOTECH_OK);
    CHECK_STR(motech_config_binding(r.cfg, "f1"), "set x 1; set y 2");
    CHECK_EQ(motech_console_exec(r.con, "bind f1 other"), MOTECH_OK);
    CHECK_STR(motech_config_binding(r.cfg, "f1"), "other");
    CHECK_EQ(motech_config_bind_count(r.cfg), 2u);
    CHECK(motech_config_binding(r.cfg, "zz") == nullptr);
    CHECK(motech_config_binding(nullptr, "a") == nullptr);

    CHECK_EQ(motech_console_exec(r.con, "unbind f1"), MOTECH_OK);
    CHECK(motech_config_binding(r.cfg, "f1") == nullptr);
    CHECK_EQ(motech_console_exec(r.con, "unbind f1"), MOTECH_OK);
    CHECK(strstr(last(&r), "unbind: \"f1\"") != nullptr);
    CHECK_EQ(motech_console_exec(r.con, "unbind"), MOTECH_OK);
    CHECK_STR(last(&r), "usage: unbind <key>");
    CHECK_EQ(motech_config_unbind(r.cfg, "f1"), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_config_unbind(r.cfg, "bogus"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_unbind(nullptr, "a"), MOTECH_ERR_INVALID);

    CHECK_EQ(motech_config_bind(r.cfg, "a", ""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_bind(r.cfg, "a", nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_bind(r.cfg, "a", "say \"x\""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_bind(r.cfg, "a", "line\nbreak"), MOTECH_ERR_INVALID);
    char huge[300];
    memset(huge, 'x', sizeof(huge) - 1);
    huge[sizeof(huge) - 1] = 0;
    CHECK_EQ(motech_config_bind(r.cfg, "a", huge), MOTECH_ERR_INVALID);
    CHECK_STR(motech_config_binding(r.cfg, "a"), "say hello world");

    CHECK_EQ(motech_console_exec(r.con, "bind b x; bind c y"), MOTECH_OK);
    CHECK_EQ(motech_config_bind_count(r.cfg), 3u);
    CHECK_EQ(motech_console_exec(r.con, "unbindall"), MOTECH_OK);
    CHECK_EQ(motech_config_bind_count(r.cfg), 0u);
    CHECK_EQ(motech_config_bind(r.cfg, "b", "x"), MOTECH_OK);
    motech_config_unbind_all(r.cfg);
    CHECK_EQ(motech_config_bind_count(r.cfg), 0u);
    CHECK(motech_config_binding(r.cfg, "b") == nullptr);
    motech_config_unbind_all(nullptr);

    /* the commands leave with the config */
    motech_config_destroy(r.cfg);
    r.cfg = nullptr;
    CHECK(!motech_console_has_command(r.con, "bind"));
    CHECK(!motech_config_is_complete(r.con));
    rig_close(&r);
}

static void test_seta(void) {
    Rig r;
    rig_open(&r, nullptr);
    CHECK_EQ(motech_console_exec(r.con, "seta s_new 3"), MOTECH_OK);
    const MoTechCvar *cv = motech_cvar_find(r.cvars, "s_new");
    CHECK(cv != nullptr && cv->integer == 3 && (cv->flags & MOTECH_CVAR_ARCHIVE));

    /* an existing plain cvar keeps its default and gains the flag */
    motech_cvar_register(r.cvars, "s_plain", "10", 0);
    CHECK_EQ(motech_console_exec(r.con, "seta s_plain 20"), MOTECH_OK);
    cv = motech_cvar_find(r.cvars, "s_plain");
    CHECK_EQ(cv->integer, 20);
    CHECK_STR(cv->reset, "10");
    CHECK(cv->flags & MOTECH_CVAR_ARCHIVE);

    motech_cvar_register(r.cvars, "s_ro", "1", MOTECH_CVAR_READONLY);
    CHECK_EQ(motech_console_exec(r.con, "seta s_ro 2"), MOTECH_OK);
    CHECK(strstr(last(&r), "cannot set") != nullptr);
    CHECK_EQ(motech_cvar_find(r.cvars, "s_ro")->integer, 1);
    CHECK_EQ(motech_console_exec(r.con, "seta onlyname"), MOTECH_OK);
    CHECK_STR(last(&r), "usage: seta <name> <value>");
    rig_close(&r);
}

static void test_render_and_roundtrip(const char *scratch) {
    Rig a;
    rig_open(&a, scratch);
    motech_cvar_register(a.cvars, "s_x", "1", MOTECH_CVAR_ARCHIVE);
    motech_cvar_register(a.cvars, "s_plain", "5", 0);
    motech_cvar_register(a.cvars, "s_ro", "9", MOTECH_CVAR_ARCHIVE | MOTECH_CVAR_READONLY);
    motech_cvar_register(a.cvars, "s_quote", "a\"b", MOTECH_CVAR_ARCHIVE);
    motech_cvar_register(a.cvars, "s_odd", "x;y // z", MOTECH_CVAR_ARCHIVE);
    motech_cvar_register(a.cvars, "s_empty", "", MOTECH_CVAR_ARCHIVE);
    CHECK_EQ(motech_console_exec(a.con, "s_x 1.5; s_plain 6"), MOTECH_OK);
    CHECK_EQ(motech_console_exec(
                 a.con, "bind f1 \"echo a; echo b\"; bind space jump; bind mouse1 +attack"),
             MOTECH_OK);

    char *text = nullptr;
    CHECK_EQ(motech_config_render(a.cfg, &text), MOTECH_OK);
    CHECK_STR(text, "// MoTech config, written by writeconfig\n"
                    "unbindall\n"
                    "seta s_x \"1.5\"\n"
                    "seta s_odd \"x;y // z\"\n"
                    "seta s_empty \"\"\n"
                    "bind f1 \"echo a; echo b\"\n"
                    "bind space \"jump\"\n"
                    "bind mouse1 \"+attack\"\n");
    free(text);

    /* writeconfig stores the same text, with no temp file left behind */
    CHECK_EQ(motech_console_exec(a.con, "writeconfig"), MOTECH_OK);
    CHECK_STR(last(&a), "wrote config.cfg");
    char *saved = nullptr;
    CHECK_EQ(motech_config_read_file(a.cfg, "config.cfg", &saved), MOTECH_OK);
    CHECK_EQ(motech_config_render(a.cfg, &text), MOTECH_OK);
    CHECK_STR(saved, text);
    char path[1024];
    test_format(path, sizeof(path), "%s/config.cfg", scratch);
    CHECK_EQ(memfs_kind(&a.fs, path), MOTECH_FS_FILE);
    test_format(path, sizeof(path), "%s/config.cfg.tmp", scratch);
    CHECK_EQ(memfs_kind(&a.fs, path), MOTECH_FS_MISSING);
    free(text);

    /* a fresh engine side loads it with plain exec */
    Rig b;
    rig_open(&b, nullptr);
    motech_cvar_register(b.cvars, "s_x", "1", 0);
    CHECK_EQ(motech_console_exec(b.con, "bind q stale"), MOTECH_OK);
    CHECK_EQ(motech_config_load_text(b.cfg, saved), MOTECH_OK);
    CHECK_NEAR(motech_cvar_find(b.cvars, "s_x")->value, 1.5, 1e-6);
    CHECK(motech_cvar_find(b.cvars, "s_x")->flags & MOTECH_CVAR_ARCHIVE);
    CHECK_STR(motech_cvar_find(b.cvars, "s_odd")->string, "x;y // z");
    CHECK_STR(motech_cvar_find(b.cvars, "s_empty")->string, "");
    CHECK(motech_cvar_find(b.cvars, "s_ro") == nullptr);
    CHECK(motech_cvar_find(b.cvars, "s_plain") == nullptr);
    CHECK(motech_config_binding(b.cfg, "q") == nullptr); /* unbindall ran first */
    CHECK_STR(motech_config_binding(b.cfg, "f1"), "echo a; echo b");
    CHECK_STR(motech_config_binding(b.cfg, "mouse1"), "+attack");
    CHECK_EQ(motech_config_bind_count(b.cfg), 3u);
    /* saving again reproduces the file */
    char *again = nullptr;
    CHECK_EQ(motech_config_render(b.cfg, &again), MOTECH_OK);
    CHECK(strstr(again, "seta s_x \"1.5\"") != nullptr);
    CHECK(strstr(again, "bind space \"jump\"") != nullptr);
    free(again);
    free(saved);
    rig_close(&b);

    /* paths the command refuses, and a folder that does not exist */
    CHECK_EQ(motech_console_exec(a.con, "writeconfig ../evil.cfg"), MOTECH_OK);
    CHECK_STR(last(&a), "usage: writeconfig [relative path ending in .cfg]");
    CHECK_EQ(motech_console_exec(a.con, "writeconfig /tmp/evil.cfg"), MOTECH_OK);
    CHECK_STR(last(&a), "usage: writeconfig [relative path ending in .cfg]");
    CHECK_EQ(motech_console_exec(a.con, "writeconfig a b"), MOTECH_OK);
    CHECK_STR(last(&a), "usage: writeconfig [relative path ending in .cfg]");
    CHECK_EQ(motech_console_exec(a.con, "writeconfig nodir/x.cfg"), MOTECH_OK);
    CHECK(strstr(last(&a), "cannot write") != nullptr);
    CHECK_EQ(motech_console_exec(a.con, "writeconfig other.cfg"), MOTECH_OK);
    CHECK_STR(last(&a), "wrote other.cfg");

    rig_close(&a);
}

typedef struct Capture {
    char path[64];
    char text[512];
    int calls;
    int rc;
} Capture;

static int capture_write(void *user, const char *path, const char *text, size_t size) {
    Capture *c = (Capture *)user;
    c->calls++;
    test_format(c->path, sizeof(c->path), "%s", path);
    size_t n = size < sizeof(c->text) - 1 ? size : sizeof(c->text) - 1;
    memcpy(c->text, text, n);
    c->text[n] = 0;
    return c->rc;
}

static void test_writer(void) {
    Rig r;
    rig_open(&r, nullptr);
    Capture cap = {"", "", 0, MOTECH_OK};
    motech_config_set_writer(r.cfg, capture_write, &cap);
    motech_cvar_register(r.cvars, "w_val", "2", MOTECH_CVAR_ARCHIVE);
    CHECK_EQ(motech_console_exec(r.con, "writeconfig saves/me.cfg"), MOTECH_OK);
    CHECK_EQ(cap.calls, 1);
    CHECK_STR(cap.path, "saves/me.cfg");
    CHECK(strstr(cap.text, "seta w_val \"2\"") != nullptr);
    CHECK_STR(last(&r), "wrote saves/me.cfg");
    cap.rc = MOTECH_ERR_IO;
    CHECK_EQ(motech_console_exec(r.con, "writeconfig"), MOTECH_OK);
    CHECK_STR(cap.path, "config.cfg");
    CHECK(strstr(last(&r), "cannot write") != nullptr);
    CHECK_EQ(motech_config_save(r.cfg, ""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_save(nullptr, "x"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_render(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_load_text(r.cfg, nullptr), MOTECH_ERR_INVALID);
    rig_close(&r);
}

static void test_save_sandbox(void) {
    Rig r;
    rig_open(&r, SCRATCH);
    CHECK_EQ(motech_fs_mkdirs(&r.fs.api, "/mem/config/saves"), MOTECH_OK);
    motech_cvar_register(r.cvars, "q_val", "1", MOTECH_CVAR_ARCHIVE);

    /* only a valid relative path that ends in .cfg is written */
    CHECK_EQ(motech_config_save(r.cfg, "saves/a.cfg"), MOTECH_OK);
    CHECK_EQ(memfs_kind(&r.fs, "/mem/config/saves/a.cfg"), MOTECH_FS_FILE);
    int writes = r.fs.writes;
    static const char *const refused[] = {"../escape.cfg",
                                          "saves/../../escape.cfg",
                                          "/etc/passwd.cfg",
                                          "saves\\a.cfg",
                                          "a..cfg",
                                          "saves/a.txt",
                                          "saves/a.cfg.bak",
                                          "config",
                                          ".cfg",
                                          "saves/",
                                          "saves/a.CFG",
                                          "bad\nname.cfg",
                                          "",
                                          "saves/a.sh",
                                          "x.json"};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        CHECK_EQ(motech_config_save(r.cfg, refused[i]), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_config_save(r.cfg, nullptr), MOTECH_ERR_INVALID);
    char longpath[300];
    memset(longpath, 'a', sizeof(longpath));
    memcpy(longpath + sizeof(longpath) - 5, ".cfg", 5);
    CHECK_EQ(motech_config_save(r.cfg, longpath), MOTECH_ERR_INVALID);
    CHECK_EQ(r.fs.writes, writes); /* nothing reached the file system */

    /* the console command refuses the same names and writes nothing */
    CHECK_EQ(motech_console_exec(r.con, "writeconfig saves/a.txt"), MOTECH_OK);
    CHECK_STR(last(&r), "usage: writeconfig [relative path ending in .cfg]");
    CHECK_EQ(motech_console_exec(r.con, "writeconfig ../a.cfg"), MOTECH_OK);
    CHECK_STR(last(&r), "usage: writeconfig [relative path ending in .cfg]");
    CHECK_EQ(r.fs.writes, writes);

    /* the read side keeps the traversal rules */
    char *text = nullptr;
    CHECK_EQ(motech_config_read_file(r.cfg, "saves/a.cfg", &text), MOTECH_OK);
    free(text);
    CHECK_EQ(motech_config_read_file(r.cfg, "../a.cfg", &text), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_read_file(r.cfg, "/mem/config/saves/a.cfg", &text), MOTECH_ERR_INVALID);
    rig_close(&r);
}

static void test_input(void) {
    Rig r;
    rig_open(&r, nullptr);
    CHECK_EQ(motech_console_exec(r.con, "bind f1 \"set hit_f1 1\"; bind mouse1 \"set hit_m 1\""),
             MOTECH_OK);
    CHECK_EQ(motech_console_exec(r.con, "bind pad2 \"set hit_p 1\"; bind x \"unbind x\""),
             MOTECH_OK);
    MoTechInputEvent f1 = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, 0x121, 1, 0, 0};
    MoTechInputEvent f1_up = f1;
    f1_up.value = 0;
    CHECK(motech_config_handle_input(r.cfg, &f1));
    CHECK_EQ(motech_cvar_find(r.cvars, "hit_f1")->integer, 1);
    CHECK_EQ(motech_cvar_set(r.cvars, "hit_f1", "0"), MOTECH_OK);
    CHECK(motech_config_handle_input(r.cfg, &f1_up)); /* consumed, but it runs nothing */
    CHECK_EQ(motech_cvar_find(r.cvars, "hit_f1")->integer, 0);

    MoTechInputEvent m1 = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_MOUSE, 1, 1, 0, 0};
    MoTechInputEvent p2 = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_GAMEPAD, 2, 1, 0, 0};
    CHECK(motech_config_handle_input(r.cfg, &m1));
    CHECK(motech_config_handle_input(r.cfg, &p2));
    CHECK_EQ(motech_cvar_find(r.cvars, "hit_m")->integer, 1);
    CHECK_EQ(motech_cvar_find(r.cvars, "hit_p")->integer, 1);

    /* same code on another device is a different key, motion and axes are never bound */
    MoTechInputEvent pad_f1 = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_GAMEPAD, 0x121, 1, 0, 0};
    MoTechInputEvent axis = {MOTECH_INPUT_AXIS, MOTECH_DEVICE_GAMEPAD, 2, 1, 0, 0};
    MoTechInputEvent motion = {MOTECH_INPUT_MOTION, MOTECH_DEVICE_MOUSE, 0, 0, 3, 4};
    CHECK(!motech_config_handle_input(r.cfg, &pad_f1));
    CHECK(!motech_config_handle_input(r.cfg, &axis));
    CHECK(!motech_config_handle_input(r.cfg, &motion));
    CHECK(!motech_config_handle_input(r.cfg, nullptr));
    CHECK(!motech_config_handle_input(nullptr, &f1));

    /* a command may change the binds that hold it */
    MoTechInputEvent x = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, 'x', 1, 0, 0};
    CHECK(motech_config_handle_input(r.cfg, &x));
    CHECK(motech_config_binding(r.cfg, "x") == nullptr);
    CHECK(!motech_config_handle_input(r.cfg, &x));
    rig_close(&r);
}

static void test_files(const char *scratch) {
    CHECK(motech_config_path_valid("config.cfg"));
    CHECK(motech_config_path_valid("saves/one.cfg"));
    CHECK(!motech_config_path_valid(""));
    CHECK(!motech_config_path_valid(nullptr));
    CHECK(!motech_config_path_valid("/abs.cfg"));
    CHECK(!motech_config_path_valid("../up.cfg"));
    CHECK(!motech_config_path_valid("a/../b.cfg"));
    CHECK(!motech_config_path_valid("a\\b.cfg"));
    CHECK(!motech_config_path_valid("tab\there"));
    char long_path[260];
    memset(long_path, 'a', sizeof(long_path) - 1);
    long_path[sizeof(long_path) - 1] = 0;
    CHECK(!motech_config_path_valid(long_path));

    Rig r;
    rig_open(&r, scratch);
    char *text = nullptr;
    CHECK_EQ(motech_config_read_file(r.cfg, "missing.cfg", &text), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_config_read_file(r.cfg, "../x.cfg", &text), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_read_file(nullptr, "x.cfg", &text), MOTECH_ERR_INVALID);
    static char big[(1u << 20) + 16];
    memset(big, '/', sizeof(big) - 1);
    big[sizeof(big) - 1] = 0;
    memfs_bytes(&r.fs, scratch, "big.cfg", big, sizeof(big) - 1);
    CHECK_EQ(motech_config_read_file(r.cfg, "big.cfg", &text), MOTECH_ERR_FORMAT);
    memfs_text(&r.fs, scratch, "small.cfg", "seta from_file \"4\"\n");
    CHECK_EQ(motech_config_read_file(r.cfg, "small.cfg", &text), MOTECH_OK);
    CHECK_STR(text, "seta from_file \"4\"\n");
    free(text);
    rig_close(&r);
}

/* A GameMod that does nothing, to boot an engine. */
/* The path of the last read or write, in a buffer of 64 bytes. */
static MoTechFsKind spy_kind(void *, const char *) {
    return MOTECH_FS_MISSING;
}

static int spy_read(void *self, const char *path, size_t, void **, size_t *) {
    test_format((char *)self, 64, "%s", path);
    return MOTECH_ERR_NOT_FOUND;
}

static int spy_write(void *self, const char *path, const void *, size_t) {
    test_format((char *)self, 64, "%s", path);
    return MOTECH_OK;
}

/* A config folder that ends in a slash gets no second one, which Windows reads as a server name. */
static void test_slash_dirs(void) {
    static const struct {
        const char *dir;
        const char *full;
    } cases[] = {{"/", "/a.cfg"}, {"r/", "r/a.cfg"}, {"r", "r/a.cfg"}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char asked[64] = "";
        const MoTechFs spy = {
            .self = asked, .kind = spy_kind, .read = spy_read, .write = spy_write};
        MoTechCvarRegistry *cvars = motech_cvar_registry_create();
        MoTechConsole *con = motech_console_create(cvars);
        MoTechConfig *cfg = motech_config_create(con, cvars, cases[i].dir);
        motech_config_set_fs(cfg, &spy);
        CHECK_EQ(motech_config_save(cfg, "a.cfg"), MOTECH_OK);
        CHECK_STR(asked, cases[i].full);
        asked[0] = 0;
        char *text = nullptr;
        CHECK_EQ(motech_config_read_file(cfg, "a.cfg", &text), MOTECH_ERR_NOT_FOUND);
        CHECK_STR(asked, cases[i].full);
        CHECK_EQ(motech_config_save(cfg, "/a.cfg"), MOTECH_ERR_INVALID);
        motech_config_destroy(cfg);
        motech_console_destroy(con);
        motech_cvar_registry_destroy(cvars);
    }
}

static int noop_init(void *, const MoTechHost *) {
    return MOTECH_OK;
}
static void noop_shutdown(void *) {
}
static void noop_tick(void *, double) {
}
static void noop_render(void *, double) {
}
static void noop_input(void *, const MoTechInputEvent *) {
}
static void noop_reseed(void *, uint64_t) {
}
static void quiet(void *, int, const char *) {
}

static void test_engine(const char *scratch) {
    MemFs fs;
    memfs_init(&fs);
    memfs_text(&fs, scratch, "config.cfg",
               "unbindall\nseta g_saved \"7\"\nbind f2 \"echo saved\"\n");
    MoTechEngineConfig ec;
    memset(&ec, 0, sizeof(ec));
    ec.table = (MoTechTableHeader)MOTECH_TABLE_HEADER(MoTechEngineConfig);
    ec.log = quiet;
    ec.config_dir = scratch;
    ec.fs = &fs.api;
    MoTechEngine *e = motech_engine_create(&ec);
    CHECK(e != nullptr);
    MoTechGameModApi mod = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                            .init = noop_init,
                            .shutdown = noop_shutdown,
                            .tick = noop_tick,
                            .render = noop_render,
                            .on_input = noop_input,
                            .reseed = noop_reseed,
                            .state = no_state,
                            .on_event = no_event};
    MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                             .kind = MOTECH_PLUGIN_GAMEMOD,
                             .api_size = sizeof(mod),
                             .name = "noop",
                             .api = &mod};
    CHECK_EQ(motech_engine_register_plugin(e, &info), MOTECH_OK);
    CHECK(motech_engine_config(e) != nullptr);
    CHECK(motech_config_is_complete(motech_engine_console(e)));

    /* boot refuses a missing config command, and says which contract broke */
    CHECK_EQ(motech_console_unregister(motech_engine_console(e), "bind"), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_CONSOLE);
    CHECK(strstr(motech_engine_contract_error(e), "config") != nullptr);
    motech_engine_destroy(e);

    e = motech_engine_create(&ec);
    CHECK_EQ(motech_engine_register_plugin(e, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    /* boot ran config.cfg from the config folder before the GameMod */
    const MoTechCvar *saved = motech_cvar_find(motech_engine_cvars(e), "g_saved");
    CHECK(saved != nullptr && saved->integer == 7);
    CHECK_STR(motech_config_binding(motech_engine_config(e), "f2"), "echo saved");

    /* exec finds a file under the config folder when the pack has none */
    memfs_text(&fs, scratch, "extra.cfg", "seta g_extra \"3\"\n");
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "exec extra.cfg"), MOTECH_OK);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "g_extra")->integer, 3);
    CHECK_EQ(motech_console_exec(motech_engine_console(e), "exec ../escape.cfg"), MOTECH_OK);
    CHECK(strstr(motech_console_log_line(motech_engine_console(e),
                                         motech_console_log_count(motech_engine_console(e)) - 1),
                 "cannot read") != nullptr);

    /* writeconfig then a new engine: the state comes back */
    CHECK_EQ(motech_console_exec(motech_engine_console(e),
                                 "g_saved 8; bind f3 \"echo three\"; writeconfig"),
             MOTECH_OK);
    motech_engine_destroy(e);
    e = motech_engine_create(&ec);
    CHECK_EQ(motech_engine_register_plugin(e, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_EQ(motech_cvar_find(motech_engine_cvars(e), "g_saved")->integer, 8);
    CHECK_STR(motech_config_binding(motech_engine_config(e), "f3"), "echo three");
    CHECK_STR(motech_config_binding(motech_engine_config(e), "f2"), "echo saved");

    /* conformance of the config on a booted engine leaves the state alone */
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_config(&report, e), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 30u);
    CHECK_STR(motech_config_binding(motech_engine_config(e), "f3"), "echo three");
    CHECK(motech_config_binding(motech_engine_config(e), "mouse1") == nullptr);
    motech_engine_destroy(e);

    /* an engine without a config folder still has the commands */
    ec.config_dir = nullptr;
    e = motech_engine_create(&ec);
    CHECK_EQ(motech_engine_register_plugin(e, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK(motech_cvar_find(motech_engine_cvars(e), "g_saved") == nullptr);
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_config(&report, e), MOTECH_OK);
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_config(&report, nullptr), MOTECH_ERR_CONTRACT);
    motech_engine_destroy(e);
    memfs_free(&fs);
}

/* Keeps the worst level and the last line of the log. */
typedef struct LogTail {
    int level;
    char text[160];
} LogTail;

static void keep_tail(void *user, int level, const char *text) {
    LogTail *tail = (LogTail *)user;
    tail->level = level > tail->level ? level : tail->level;
    test_format(tail->text, sizeof(tail->text), "%s", text);
}

static int counted_init(void *self, const MoTechHost *) {
    (*(int *)self)++;
    return MOTECH_OK;
}

/* Boots a fresh engine over the file system and returns the status. */
static int boot_over(MemFs *fs, const char *scratch, LogTail *tail, int *inits) {
    MoTechEngineConfig ec = {.table = MOTECH_TABLE_HEADER(MoTechEngineConfig),
                             .log = keep_tail,
                             .log_user = tail,
                             .config_dir = scratch,
                             .fs = &fs->api};
    MoTechGameModApi mod = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                            .self = inits,
                            .init = counted_init,
                            .shutdown = noop_shutdown,
                            .tick = noop_tick,
                            .render = noop_render,
                            .on_input = noop_input,
                            .reseed = noop_reseed,
                            .state = no_state,
                            .on_event = no_event};
    MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                             .kind = MOTECH_PLUGIN_GAMEMOD,
                             .api_size = sizeof(mod),
                             .name = "counted",
                             .api = &mod};
    *tail = (LogTail){0};
    *inits = 0;
    MoTechEngine *e = motech_engine_create(&ec);
    CHECK_EQ(motech_engine_register_plugin(e, &info), MOTECH_OK);
    int rc = motech_engine_boot(e);
    CHECK_EQ(strstr(motech_engine_contract_error(e), "config.cfg") != nullptr, rc != MOTECH_OK);
    motech_engine_destroy(e);
    return rc;
}

/* A first start has no file. A file that cannot be read stops the boot before the GameMod. */
static void test_engine_config_failures(const char *scratch) {
    MemFs fs;
    memfs_init(&fs);
    LogTail tail;
    int inits = 0;
    CHECK_EQ(boot_over(&fs, scratch, &tail, &inits), MOTECH_OK);
    CHECK_EQ(inits, 1);
    CHECK_EQ(tail.level, MOTECH_LOG_INFO);

    /* one bad statement is a warning, the others run */
    memfs_text(&fs, scratch, "config.cfg", "no_such_command 1\nbind f2 \"echo x\"\n");
    CHECK_EQ(boot_over(&fs, scratch, &tail, &inits), MOTECH_OK);
    CHECK_EQ(inits, 1);
    CHECK_EQ(tail.level, MOTECH_LOG_WARN);

    static char big[(1u << 20) + 16];
    memset(big, '/', sizeof(big) - 1);
    memfs_bytes(&fs, scratch, "config.cfg", big, sizeof(big) - 1);
    CHECK_EQ(boot_over(&fs, scratch, &tail, &inits), MOTECH_ERR_FORMAT);
    CHECK_EQ(inits, 0);
    CHECK_EQ(tail.level, MOTECH_LOG_ERROR);
    memfs_free(&fs);
}

/* A drive letter path, a NaN press, a refused seta and a file too large to load again. */
static void test_hostile_edges(void) {
    CHECK(!motech_config_path_valid("C:/evil.cfg"));
    CHECK(!motech_config_path_valid("c:evil.cfg"));

    /* DEL is a control byte too, and bytes above it are parts of UTF-8 names */
    CHECK(!motech_config_path_valid("del\x7f.cfg"));
    CHECK(!motech_config_path_valid("\x7f"));
    CHECK(motech_config_path_valid("gr\xc3\xbc\xc3\x9f.cfg"));

    Rig r;
    rig_open(&r, nullptr);
    CHECK_EQ(motech_config_save(r.cfg, "a\x7f.cfg"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_console_exec(r.con, "writeconfig a\x7f.cfg"), MOTECH_OK);
    CHECK_EQ(r.fs.writes, 0);
    CHECK_EQ(motech_config_bind(r.cfg, "f1", "set hit 1"), MOTECH_OK);
    MoTechInputEvent press = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, 0x121, NAN, 0, 0};
    CHECK(motech_config_handle_input(r.cfg, &press)); /* consumed, but it runs nothing */
    CHECK(motech_cvar_find(r.cvars, "hit") == nullptr);

    motech_cvar_register(r.cvars, "s_ro", "1", MOTECH_CVAR_READONLY);
    CHECK_EQ(motech_console_exec(r.con, "seta s_ro 2"), MOTECH_OK);
    CHECK_EQ(motech_cvar_find(r.cvars, "s_ro")->flags, (uint32_t)MOTECH_CVAR_READONLY);

    static char big[(1u << 20) + 1];
    memset(big, 'v', sizeof(big) - 1);
    motech_cvar_register(r.cvars, "s_big", big, MOTECH_CVAR_ARCHIVE);
    CHECK_EQ(motech_config_save(r.cfg, "big.cfg"), MOTECH_ERR_FULL);
    CHECK_EQ(r.fs.writes, 0);
    rig_close(&r);
}

int main(void) {
    test_begin();
    test_hostile_edges();
    test_keys();
    test_modifier_keys();
    test_commands();
    test_seta();
    test_render_and_roundtrip(SCRATCH);
    test_writer();
    test_save_sandbox();
    test_slash_dirs();
    test_input();
    test_files(SCRATCH);
    test_engine(SCRATCH);
    test_engine_config_failures(SCRATCH);
    return test_finish();
}
