#include "motech/config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

constexpr size_t MAX_BINDS = 256;
constexpr size_t MAX_COMMAND = 200;
constexpr size_t MAX_PATH = 200;
constexpr size_t MAX_FILE = 1u << 20;
constexpr uint32_t KEY_UP = 0x111;
constexpr uint32_t KEY_F1 = 0x121;
constexpr uint32_t KEY_LSHIFT = 0x130;
constexpr uint32_t KEY_LCTRL = 0x131;
constexpr uint32_t KEY_LALT = 0x132;
constexpr uint32_t KEY_RSHIFT = 0x133;
constexpr uint32_t KEY_RCTRL = 0x134;
constexpr uint32_t KEY_RALT = 0x135;

typedef struct Bind {
    MoTechInputSource source;
    char *command;
} Bind;

struct MoTechConfig {
    MoTechConsole *console;
    MoTechCvarRegistry *cvars;
    char *dir;
    const MoTechFs *fs;
    Bind *binds;
    size_t count;
    size_t registered; /* commands this config put on the console, in table order */
    MoTechConfigWriteFn write;
    void *write_user;
};

static const struct {
    const char *name;
    uint32_t code;
} named_keys[] = {{"space", 0x20},        {"enter", 13},        {"tab", 9},
                  {"escape", 27},         {"backspace", 8},     {"delete", 127},
                  {"semicolon", ';'},     {"quote", '"'},       {"up", KEY_UP},
                  {"down", KEY_UP + 1},   {"left", KEY_UP + 2}, {"right", KEY_UP + 3},
                  {"lshift", KEY_LSHIFT}, {"lctrl", KEY_LCTRL}, {"lalt", KEY_LALT},
                  {"rshift", KEY_RSHIFT}, {"rctrl", KEY_RCTRL}, {"ralt", KEY_RALT}};

static bool parse_index(const char *s, uint32_t max, uint32_t *out) {
    if (!s[0] || strlen(s) > 2) {
        return false;
    }
    uint32_t v = 0;
    for (const char *p = s; *p; p++) {
        if (!isdigit((unsigned char)*p)) {
            return false;
        }
        v = v * 10u + (uint32_t)(*p - '0');
    }
    if (v > max || (s[0] == '0' && s[1])) {
        return false;
    }
    *out = v;
    return true;
}

int motech_config_key_parse(const char *name, MoTechInputSource *source) {
    if (!name || !source || !name[0] || strlen(name) > 15) {
        return MOTECH_ERR_INVALID;
    }
    char key[16] = {0};
    size_t n = strlen(name);
    for (size_t i = 0; i <= n; i++) {
        key[i] = (char)tolower((unsigned char)name[i]);
    }
    MoTechInputSource s = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 0};
    uint32_t v;
    if (n == 1) {
        unsigned char c = (unsigned char)key[0];
        if (c <= 0x20 || c >= 0x7f || c == ';' || c == '"') {
            return MOTECH_ERR_INVALID;
        }
        s.code = c;
    } else if (key[0] == 'f' && parse_index(key + 1, 12, &v) && v >= 1) {
        s.code = KEY_F1 + v - 1u;
    } else if (strncmp(key, "mouse", 5) == 0 && parse_index(key + 5, 8, &v) && v >= 1) {
        s.device = MOTECH_DEVICE_MOUSE;
        s.code = v;
    } else if (strncmp(key, "pad", 3) == 0 && parse_index(key + 3, 31, &v)) {
        s.device = MOTECH_DEVICE_GAMEPAD;
        s.code = v;
    } else {
        bool found = false;
        for (size_t i = 0; i < sizeof(named_keys) / sizeof(named_keys[0]) && !found; i++) {
            if (strcmp(key, named_keys[i].name) == 0) {
                s.code = named_keys[i].code;
                found = true;
            }
        }
        if (!found) {
            return MOTECH_ERR_INVALID;
        }
    }
    *source = s;
    return MOTECH_OK;
}

bool motech_config_key_format(MoTechInputSource s, char out[16]) {
    out[0] = 0;
    if (s.type != MOTECH_INPUT_BUTTON) {
        return false;
    }
    if (s.device == MOTECH_DEVICE_MOUSE && s.code >= 1 && s.code <= 8) {
        (void)snprintf(out, 16, "mouse%u", s.code);
        return true;
    }
    if (s.device == MOTECH_DEVICE_GAMEPAD && s.code <= 31) {
        (void)snprintf(out, 16, "pad%u", s.code);
        return true;
    }
    if (s.device != MOTECH_DEVICE_KEYBOARD) {
        return false;
    }
    for (size_t i = 0; i < sizeof(named_keys) / sizeof(named_keys[0]); i++) {
        if (named_keys[i].code == s.code) {
            (void)snprintf(out, 16, "%s", named_keys[i].name);
            return true;
        }
    }
    if (s.code >= KEY_F1 && s.code < KEY_F1 + 12u) {
        (void)snprintf(out, 16, "f%u", s.code - KEY_F1 + 1u);
        return true;
    }
    if (s.code > 0x20 && s.code < 0x7f && !isupper((int)s.code)) {
        out[0] = (char)s.code;
        out[1] = 0;
        return true;
    }
    return false;
}

bool motech_config_path_valid(const char *path) {
    if (!path || !path[0] || strlen(path) > MAX_PATH || path[0] == '/' || strchr(path, '\\') ||
        strstr(path, "..")) {
        return false;
    }
    for (const char *p = path; *p; p++) {
        if ((unsigned char)*p < 0x20) {
            return false;
        }
    }
    return true;
}

static bool command_valid(const char *cmd) {
    size_t n = cmd ? strlen(cmd) : 0;
    if (n == 0 || n > MAX_COMMAND) {
        return false;
    }
    return !strchr(cmd, '"') && !strchr(cmd, '\n') && !strchr(cmd, '\r');
}

static Bind *find_bind(const MoTechConfig *c, MoTechInputSource s) {
    for (size_t i = 0; i < c->count; i++) {
        if (c->binds[i].source.device == s.device && c->binds[i].source.code == s.code) {
            return &c->binds[i];
        }
    }
    return nullptr;
}

int motech_config_bind(MoTechConfig *c, const char *key, const char *command) {
    MoTechInputSource s;
    if (!c || motech_config_key_parse(key, &s) != MOTECH_OK || !command_valid(command)) {
        return MOTECH_ERR_INVALID;
    }
    char *copy = motech_strdup(command);
    if (!copy) {
        return MOTECH_ERR_NOMEM;
    }
    Bind *b = find_bind(c, s);
    if (b) {
        free(b->command);
        b->command = copy;
        return MOTECH_OK;
    }
    if (c->count >= MAX_BINDS) {
        free(copy);
        return MOTECH_ERR_FULL;
    }
    Bind *items = (Bind *)realloc(c->binds, (c->count + 1) * sizeof(Bind));
    if (!items) {
        free(copy);
        return MOTECH_ERR_NOMEM;
    }
    c->binds = items;
    c->binds[c->count++] = (Bind){s, copy};
    return MOTECH_OK;
}

int motech_config_unbind(MoTechConfig *c, const char *key) {
    MoTechInputSource s;
    if (!c || motech_config_key_parse(key, &s) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    Bind *b = find_bind(c, s);
    if (!b) {
        return MOTECH_ERR_NOT_FOUND;
    }
    free(b->command);
    size_t index = (size_t)(b - c->binds);
    memmove(b, b + 1, (c->count - index - 1) * sizeof(Bind));
    c->count--;
    return MOTECH_OK;
}

void motech_config_unbind_all(MoTechConfig *c) {
    for (size_t i = 0; c && i < c->count; i++) {
        free(c->binds[i].command);
    }
    if (c) {
        c->count = 0;
    }
}

const char *motech_config_binding(const MoTechConfig *c, const char *key) {
    MoTechInputSource s;
    if (!c || motech_config_key_parse(key, &s) != MOTECH_OK) {
        return nullptr;
    }
    const Bind *b = find_bind(c, s);
    return b ? b->command : nullptr;
}

size_t motech_config_bind_count(const MoTechConfig *c) {
    return c ? c->count : 0;
}

bool motech_config_handle_input(MoTechConfig *c, const MoTechInputEvent *event) {
    if (!c || !event || event->type != MOTECH_INPUT_BUTTON) {
        return false;
    }
    MoTechInputSource s = {event->device, MOTECH_INPUT_BUTTON, event->code};
    const Bind *b = find_bind(c, s);
    if (!b) {
        return false;
    }
    if (event->value != 0.0f) {
        char *copy = motech_strdup(b->command); /* the command may change the binds */
        if (copy) {
            (void)motech_console_exec(c->console, copy);
            free(copy);
        } else {
            motech_console_print(c->console, "bind: out of memory");
        }
    }
    return true;
}

/* Text builder. */
typedef struct Text {
    char *data;
    size_t size, cap;
    bool failed;
} Text;

static void text_add(Text *t, const char *s) {
    size_t n = strlen(s);
    if (t->failed) {
        return;
    }
    if (t->size + n + 1 > t->cap) {
        size_t cap = t->cap ? t->cap : 256;
        while (cap < t->size + n + 1) {
            cap *= 2;
        }
        char *p = (char *)realloc(t->data, cap);
        if (!p) {
            t->failed = true;
            return;
        }
        t->data = p;
        t->cap = cap;
    }
    memcpy(t->data + t->size, s, n + 1);
    t->size += n;
}

static bool value_quotable(const char *v) {
    return !strchr(v, '"') && !strchr(v, '\n') && !strchr(v, '\r');
}

static void render_cvar(void *user, const MoTechCvar *cv) {
    Text *t = (Text *)user;
    if (!(cv->flags & MOTECH_CVAR_ARCHIVE) || (cv->flags & MOTECH_CVAR_READONLY) ||
        !value_quotable(cv->string)) {
        return;
    }
    text_add(t, "seta ");
    text_add(t, cv->name);
    text_add(t, " \"");
    text_add(t, cv->string);
    text_add(t, "\"\n");
}

int motech_config_render(const MoTechConfig *c, char **text) {
    if (!c || !text) {
        return MOTECH_ERR_INVALID;
    }
    Text t = {nullptr, 0, 0, false};
    text_add(&t, "// MoTech config, written by writeconfig\nunbindall\n");
    motech_cvar_each(c->cvars, render_cvar, &t);
    for (size_t i = 0; i < c->count; i++) {
        char key[16];
        if (!motech_config_key_format(c->binds[i].source, key)) {
            continue;
        }
        text_add(&t, "bind ");
        text_add(&t, key);
        text_add(&t, " \"");
        text_add(&t, c->binds[i].command);
        text_add(&t, "\"\n");
    }
    if (t.failed) {
        free(t.data);
        return MOTECH_ERR_NOMEM;
    }
    *text = t.data;
    return MOTECH_OK;
}

static int join_path(const MoTechConfig *c, const char *path, char *out, size_t cap) {
    int n = c->dir ? snprintf(out, cap, "%s/%s", c->dir, path) : snprintf(out, cap, "%s", path);
    return n > 0 && (size_t)n < cap ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/* A link anywhere below the config folder would let a path leave it. */
static bool contained(const MoTechConfig *c, const char *path) {
    return motech_fs_contained(c->fs, c->dir ? c->dir : ".", path);
}

static bool cfg_extension(const char *path) {
    size_t n = strlen(path);
    return n > 4 && strcmp(path + n - 4, ".cfg") == 0;
}

static int file_write(void *user, const char *path, const char *text, size_t size) {
    const MoTechConfig *c = (const MoTechConfig *)user;
    char full[1024];
    if (join_path(c, path, full, sizeof(full)) != MOTECH_OK || !contained(c, path)) {
        return MOTECH_ERR_INVALID;
    }
    return c->fs->write(c->fs->self, full, text, size);
}

void motech_config_set_fs(MoTechConfig *c, const MoTechFs *fs) {
    if (c) {
        c->fs = fs ? fs : motech_fs_host();
    }
}

int motech_config_save(MoTechConfig *c, const char *path) {
    if (!c || !motech_config_path_valid(path) || !cfg_extension(path)) {
        return MOTECH_ERR_INVALID;
    }
    char *text = nullptr;
    int rc = motech_config_render(c, &text);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = c->write(c->write_user, path, text, strlen(text));
    free(text);
    return rc;
}

int motech_config_load_text(MoTechConfig *c, const char *text) {
    if (!c || !text) {
        return MOTECH_ERR_INVALID;
    }
    return motech_console_exec(c->console, text);
}

int motech_config_read_file(const MoTechConfig *c, const char *path, char **text) {
    char full[1024];
    if (!c || !text || !motech_config_path_valid(path) ||
        join_path(c, path, full, sizeof(full)) != MOTECH_OK || !contained(c, path)) {
        return MOTECH_ERR_INVALID;
    }
    void *data = nullptr;
    size_t size = 0;
    int rc = c->fs->read(c->fs->self, full, MAX_FILE, &data, &size);
    if (rc != MOTECH_OK) {
        return rc;
    }
    *text = (char *)data;
    return MOTECH_OK;
}

/* Commands. */

static void cmd_writeconfig(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    MoTechConfig *c = (MoTechConfig *)user;
    const char *path = argc >= 2 ? argv[1] : "config.cfg";
    char msg[300];
    if (argc > 2 || !motech_config_path_valid(path) || !cfg_extension(path)) {
        motech_console_print(con, "usage: writeconfig [relative path ending in .cfg]");
        return;
    }
    int rc = motech_config_save(c, path);
    if (rc == MOTECH_OK) {
        (void)snprintf(msg, sizeof(msg), "wrote %s", path);
    } else {
        (void)snprintf(msg, sizeof(msg), "writeconfig: cannot write \"%s\": %s", path,
                       motech_status_name(rc));
    }
    motech_console_print(con, msg);
}

/* Appends an optional space and `word` at offset `n`, cutting what does not fit. */
static size_t append_word(char *buf, size_t cap, size_t n, bool space, const char *word) {
    if (space && n + 1 < cap) {
        buf[n++] = ' ';
    }
    size_t len = strlen(word);
    size_t room = cap - 1 - n;
    len = len < room ? len : room;
    memcpy(buf + n, word, len);
    buf[n + len] = 0;
    return n + len;
}

static void cmd_bind(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    MoTechConfig *c = (MoTechConfig *)user;
    char msg[512];
    if (argc < 2) {
        motech_console_print(con, "usage: bind <key> [command]");
        return;
    }
    if (argc == 2) {
        const char *cmd = motech_config_binding(c, argv[1]);
        if (cmd) {
            (void)snprintf(msg, sizeof(msg), "\"%s\" = \"%s\"", argv[1], cmd);
        } else {
            (void)snprintf(msg, sizeof(msg), "\"%s\" is not bound", argv[1]);
        }
        motech_console_print(con, msg);
        return;
    }
    char command[MAX_COMMAND + 2];
    size_t n = 0;
    command[0] = 0;
    for (int i = 2; i < argc && n <= MAX_COMMAND; i++) {
        n = append_word(command, sizeof(command), n, i > 2, argv[i]);
    }
    int rc = motech_config_bind(c, argv[1], command);
    if (rc != MOTECH_OK) {
        (void)snprintf(msg, sizeof(msg), "bind: cannot bind \"%s\": %s", argv[1],
                       motech_status_name(rc));
        motech_console_print(con, msg);
    }
}

static void cmd_unbind(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    char msg[512];
    if (argc != 2) {
        motech_console_print(con, "usage: unbind <key>");
        return;
    }
    int rc = motech_config_unbind((MoTechConfig *)user, argv[1]);
    if (rc != MOTECH_OK) {
        (void)snprintf(msg, sizeof(msg), "unbind: \"%s\": %s", argv[1], motech_status_name(rc));
        motech_console_print(con, msg);
    }
}

static void cmd_unbindall(MoTechConsole *con, void *user, [[maybe_unused]] int argc,
                          [[maybe_unused]] const char *const *argv) {
    (void)con;
    motech_config_unbind_all((MoTechConfig *)user);
}

static void cmd_seta(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    MoTechConfig *c = (MoTechConfig *)user;
    if (argc != 3) {
        motech_console_print(con, "usage: seta <name> <value>");
        return;
    }
    const MoTechCvar *cv = motech_cvar_find(c->cvars, argv[1]);
    if (!cv) {
        if (!motech_cvar_register(c->cvars, argv[1], argv[2], MOTECH_CVAR_ARCHIVE)) {
            motech_console_print(con, "cannot create cvar");
        }
        return;
    }
    if (!(cv->flags & MOTECH_CVAR_ARCHIVE)) {
        /* Registering again keeps the value and the default, and adds the flag. */
        char *reset = motech_strdup(cv->reset);
        bool archived = reset && motech_cvar_register(c->cvars, argv[1], reset,
                                                      cv->flags | MOTECH_CVAR_ARCHIVE);
        free(reset);
        if (!archived) {
            motech_console_print(con, "seta: out of memory");
            return;
        }
    }
    int rc = motech_cvar_set(c->cvars, argv[1], argv[2]);
    if (rc != MOTECH_OK) {
        char msg[300];
        (void)snprintf(msg, sizeof(msg), "cannot set \"%s\": %s", argv[1], motech_status_name(rc));
        motech_console_print(con, msg);
    }
}

/** The commands of a config, in the order it registers them. */
static const struct {
    const char *name;
    MoTechCmdFn fn;
    const char *help;
} config_commands[] = {
    {"writeconfig", cmd_writeconfig, "writeconfig [path] saves archived cvars and binds"},
    {"bind", cmd_bind, "bind <key> [command] binds a key or prints its bind"},
    {"unbind", cmd_unbind, "unbind <key> drops a bind"},
    {"unbindall", cmd_unbindall, "unbindall drops every bind"},
    {"seta", cmd_seta, "seta <name> <value> sets an archived cvar"},
};

static constexpr size_t CONFIG_COMMANDS = sizeof(config_commands) / sizeof(config_commands[0]);

bool motech_config_is_complete(const MoTechConsole *console) {
    for (size_t i = 0; i < CONFIG_COMMANDS; i++) {
        if (!motech_console_has_command(console, config_commands[i].name)) {
            return false;
        }
    }
    return console != nullptr;
}

void motech_config_set_writer(MoTechConfig *c, MoTechConfigWriteFn fn, void *user) {
    if (c) {
        c->write = fn ? fn : file_write;
        c->write_user = fn ? user : c;
    }
}

MoTechConfig *motech_config_create(MoTechConsole *console, MoTechCvarRegistry *cvars,
                                   const char *dir) {
    if (!console || !cvars) {
        return nullptr;
    }
    MoTechConfig *c = (MoTechConfig *)calloc(1, sizeof(MoTechConfig));
    if (!c) {
        return nullptr;
    }
    c->console = console;
    c->cvars = cvars;
    c->fs = motech_fs_host();
    c->dir = dir && dir[0] ? motech_strdup(dir) : nullptr;
    motech_config_set_writer(c, nullptr, nullptr);
    bool ok = !dir || !dir[0] || c->dir;
    for (size_t i = 0; ok && i < CONFIG_COMMANDS; i++) {
        ok = motech_console_register(console, config_commands[i].name, config_commands[i].fn, c,
                                     config_commands[i].help) == MOTECH_OK;
        c->registered += ok ? 1u : 0u;
    }
    if (!ok) {
        motech_config_destroy(c);
        return nullptr;
    }
    return c;
}

void motech_config_destroy(MoTechConfig *c) {
    if (!c) {
        return;
    }
    /* Only the commands this config registered: a failed create must not strip another's. */
    for (size_t i = 0; i < c->registered; i++) {
        (void)motech_console_unregister(c->console, config_commands[i].name);
    }
    motech_config_unbind_all(c);
    free(c->binds);
    free(c->dir);
    free(c);
}
