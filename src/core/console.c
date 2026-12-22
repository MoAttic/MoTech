#include "motech/console.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

constexpr int MAX_ARGS = 32;
constexpr int MAX_EXEC_DEPTH = 8;

static const char *const builtin_names[] = {"help",   "cvarlist", "cmdlist", "set",     "get",
                                            "toggle", "echo",     "exec",    "history", "clear"};

typedef struct Command {
    char *name;
    char *help;
    MoTechCmdFn fn;
    void *user;
} Command;

struct MoTechConsole {
    MoTechCvarRegistry *cvars;
    Command *commands;
    size_t count;
    size_t cap;
    MoTechConsoleOutputFn out;
    void *out_user;
    MoTechConsoleReadFn reader;
    void *reader_user;
    char *log[MOTECH_CONSOLE_LOG_LINES];
    size_t log_head; /* index of the oldest line */
    size_t log_count;
    char *history[MOTECH_CONSOLE_HISTORY_LINES];
    size_t history_head;
    size_t history_count;
    char line[MOTECH_CONSOLE_LINE_MAX];
    size_t line_len;
    bool open;
    int exec_depth;
    MoTechInputSource toggle;
};

static int register_builtins(MoTechConsole *c);

static Command *find_command(const MoTechConsole *c, const char *name) {
    if (!c || !name) {
        return nullptr;
    }
    for (size_t i = 0; i < c->count; i++) {
        if (motech_strcasecmp(c->commands[i].name, name) == 0) {
            return &c->commands[i];
        }
    }
    return nullptr;
}

static void cmd_echo(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)user;
    char line[512];
    size_t n = 0;
    line[0] = 0;
    for (int i = 1; i < argc; i++) {
        int w = snprintf(line + n, sizeof(line) - n, "%s%s", i > 1 ? " " : "", argv[i]);
        if (w < 0 || (size_t)w >= sizeof(line) - n) {
            break;
        }
        n += (size_t)w;
    }
    motech_console_print(con, line);
}

static void cmd_set(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)user;
    if (argc != 3) {
        motech_console_print(con, "usage: set <name> <value>");
        return;
    }
    if (!motech_cvar_find(con->cvars, argv[1]) &&
        !motech_cvar_register(con->cvars, argv[1], argv[2], 0)) {
        motech_console_print(con, "cannot create cvar");
        return;
    }
    int rc = motech_cvar_set(con->cvars, argv[1], argv[2]);
    if (rc != MOTECH_OK) {
        motech_console_print(con, motech_status_name(rc));
    }
}

MoTechConsole *motech_console_create(MoTechCvarRegistry *cvars) {
    if (!cvars) {
        return nullptr;
    }
    MoTechConsole *c = (MoTechConsole *)calloc(1, sizeof(MoTechConsole));
    if (!c) {
        return nullptr;
    }
    c->cvars = cvars;
    c->toggle = (MoTechInputSource){MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON,
                                    MOTECH_CONSOLE_TOGGLE_CODE};
    if (register_builtins(c) != MOTECH_OK) {
        motech_console_destroy(c);
        return nullptr;
    }
    return c;
}

void motech_console_destroy(MoTechConsole *c) {
    if (!c) {
        return;
    }
    for (size_t i = 0; i < c->count; i++) {
        free(c->commands[i].name);
        free(c->commands[i].help);
    }
    for (size_t i = 0; i < MOTECH_CONSOLE_LOG_LINES; i++) {
        free(c->log[i]);
    }
    for (size_t i = 0; i < MOTECH_CONSOLE_HISTORY_LINES; i++) {
        free(c->history[i]);
    }
    free(c->commands);
    free(c);
}

/* Appends to a ring of owned strings. */
static void ring_push(char **ring, size_t cap, size_t *head, size_t *count, const char *text) {
    char *copy = motech_strdup(text);
    if (!copy) {
        return;
    }
    size_t slot;
    if (*count < cap) {
        slot = (*head + *count) % cap;
        (*count)++;
    } else {
        slot = *head;
        free(ring[slot]);
        *head = (*head + 1) % cap;
    }
    ring[slot] = copy;
}

void motech_console_log(MoTechConsole *c, const char *text) {
    if (c && text) {
        ring_push(c->log, MOTECH_CONSOLE_LOG_LINES, &c->log_head, &c->log_count, text);
    }
}

void motech_console_set_output(MoTechConsole *c, MoTechConsoleOutputFn fn, void *user) {
    if (c) {
        c->out = fn;
        c->out_user = user;
    }
}

void motech_console_set_reader(MoTechConsole *c, MoTechConsoleReadFn fn, void *user) {
    if (c) {
        c->reader = fn;
        c->reader_user = user;
    }
}

void motech_console_print(MoTechConsole *c, const char *text) {
    if (!c || !text) {
        return;
    }
    motech_console_log(c, text);
    if (c->out) {
        c->out(c->out_user, text);
    }
}

/* Commands take a cvar name, optionally led by '+' or '-' for Quake style held input actions. */
static bool command_name_valid(const char *name) {
    if (!name || !*name) {
        return false;
    }
    if (name[0] == '+' || name[0] == '-') {
        return motech_cvar_name_valid(name + 1);
    }
    return motech_cvar_name_valid(name);
}

int motech_console_register(MoTechConsole *c, const char *name, MoTechCmdFn fn, void *user,
                            const char *help) {
    if (!c || !fn || !command_name_valid(name)) {
        return MOTECH_ERR_INVALID;
    }
    if (find_command(c, name)) {
        return MOTECH_ERR_EXISTS;
    }
    if (c->count == c->cap) {
        size_t cap = c->cap ? c->cap * 2 : 16;
        Command *items = (Command *)realloc(c->commands, cap * sizeof(Command));
        if (!items) {
            return MOTECH_ERR_NOMEM;
        }
        c->commands = items;
        c->cap = cap;
    }
    Command *cmd = &c->commands[c->count];
    cmd->name = motech_strdup(name);
    cmd->help = motech_strdup(help ? help : "");
    if (!cmd->name || !cmd->help) {
        free(cmd->name);
        free(cmd->help);
        return MOTECH_ERR_NOMEM;
    }
    cmd->fn = fn;
    cmd->user = user;
    c->count++;
    return MOTECH_OK;
}

int motech_console_unregister(MoTechConsole *c, const char *name) {
    Command *cmd = find_command(c, name);
    if (!cmd) {
        return MOTECH_ERR_NOT_FOUND;
    }
    free(cmd->name);
    free(cmd->help);
    size_t index = (size_t)(cmd - c->commands);
    memmove(cmd, cmd + 1, (c->count - index - 1) * sizeof(Command));
    c->count--;
    return MOTECH_OK;
}

bool motech_console_has_command(const MoTechConsole *c, const char *name) {
    return find_command(c, name) != nullptr;
}

const char *motech_console_help(const MoTechConsole *c, const char *name) {
    Command *cmd = find_command(c, name);
    return cmd ? cmd->help : nullptr;
}

size_t motech_console_command_count(const MoTechConsole *c) {
    return c ? c->count : 0;
}

static int run_statement(MoTechConsole *c, int argc, char **argv) {
    Command *cmd = find_command(c, argv[0]);
    if (cmd) {
        cmd->fn(c, cmd->user, argc, (const char *const *)argv);
        return MOTECH_OK;
    }
    const MoTechCvar *cv = motech_cvar_find(c->cvars, argv[0]);
    char text[512];
    if (cv) {
        if (argc == 1) {
            (void)snprintf(text, sizeof(text), "\"%s\" is \"%s\" (default \"%s\")", cv->name,
                           cv->string, cv->reset);
            motech_console_print(c, text);
            return MOTECH_OK;
        }
        int rc = motech_cvar_set(c->cvars, argv[0], argv[1]);
        if (rc != MOTECH_OK) {
            (void)snprintf(text, sizeof(text), "cannot set \"%s\": %s", cv->name,
                           motech_status_name(rc));
            motech_console_print(c, text);
        }
        return rc;
    }
    (void)snprintf(text, sizeof(text), "unknown command \"%s\"", argv[0]);
    motech_console_print(c, text);
    return MOTECH_ERR_NOT_FOUND;
}

int motech_console_exec(MoTechConsole *c, const char *line) {
    if (!c || !line) {
        return MOTECH_ERR_INVALID;
    }
    char *buf = motech_strdup(line);
    if (!buf) {
        return MOTECH_ERR_NOMEM;
    }
    int first_error = MOTECH_OK;
    char *argv[MAX_ARGS];
    char *p = buf;
    while (*p) {
        int argc = 0;
        int end = 0;
        while (!end && *p) {
            if (*p == ' ' || *p == '\t' || *p == '\r') {
                p++;
            } else if (*p == ';' || *p == '\n') {
                p++;
                end = 1;
            } else if (p[0] == '/' && p[1] == '/') {
                while (*p && *p != '\n') {
                    p++;
                }
            } else {
                char *tok;
                if (*p == '"') {
                    tok = ++p;
                    while (*p && *p != '"') {
                        p++;
                    }
                    if (*p) {
                        *p++ = 0;
                    }
                } else {
                    tok = p;
                    while (*p && !isspace((unsigned char)*p) && *p != ';' &&
                           !(p[0] == '/' && p[1] == '/')) {
                        p++;
                    }
                    if (*p && (isspace((unsigned char)*p))) {
                        if (*p == '\n') {
                            end = 1;
                        }
                        *p++ = 0;
                    } else if (*p == ';') {
                        *p++ = 0;
                        end = 1;
                    } else if (*p) {
                        /* comment start: terminate the token and skip the comment */
                        *p = 0;
                        p++;
                        while (*p && *p != '\n') {
                            p++;
                        }
                    }
                }
                if (argc < MAX_ARGS) {
                    argv[argc++] = tok;
                }
            }
        }
        if (argc > 0) {
            int rc = run_statement(c, argc, argv);
            if (rc != MOTECH_OK && first_error == MOTECH_OK) {
                first_error = rc;
            }
        }
    }
    free(buf);
    return first_error;
}

/* Built in commands. */

static void list_cvar(void *user, const MoTechCvar *cv) {
    char text[512];
    (void)snprintf(text, sizeof(text), "%s \"%s\" (default \"%s\")%s", cv->name, cv->string,
                   cv->reset, (cv->flags & MOTECH_CVAR_READONLY) ? " readonly" : "");
    motech_console_print((MoTechConsole *)user, text);
}

static void cmd_cvarlist(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc,
                         [[maybe_unused]] const char *const *argv) {
    motech_cvar_each(con->cvars, list_cvar, con);
    char text[64];
    (void)snprintf(text, sizeof(text), "%zu cvars", motech_cvar_count(con->cvars));
    motech_console_print(con, text);
}

static void cmd_cmdlist(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc,
                        [[maybe_unused]] const char *const *argv) {
    for (size_t i = 0; i < con->count; i++) {
        char text[512];
        (void)snprintf(text, sizeof(text), "%s  %s", con->commands[i].name, con->commands[i].help);
        motech_console_print(con, text);
    }
    char text[64];
    (void)snprintf(text, sizeof(text), "%zu commands", con->count);
    motech_console_print(con, text);
}

static void cmd_help(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    if (argc < 2) {
        cmd_cmdlist(con, user, argc, argv);
        return;
    }
    const char *help = motech_console_help(con, argv[1]);
    char text[512];
    if (help) {
        (void)snprintf(text, sizeof(text), "%s: %s", argv[1], help);
    } else {
        (void)snprintf(text, sizeof(text), "no help for \"%s\"", argv[1]);
    }
    motech_console_print(con, text);
}

static void cmd_get(MoTechConsole *con, [[maybe_unused]] void *user, int argc,
                    const char *const *argv) {
    if (argc != 2) {
        motech_console_print(con, "usage: get <name>");
        return;
    }
    const MoTechCvar *cv = motech_cvar_find(con->cvars, argv[1]);
    char text[512];
    if (cv) {
        (void)snprintf(text, sizeof(text), "%s = %s", cv->name, cv->string);
    } else {
        (void)snprintf(text, sizeof(text), "unknown cvar \"%s\"", argv[1]);
    }
    motech_console_print(con, text);
}

static void cmd_toggle(MoTechConsole *con, [[maybe_unused]] void *user, int argc,
                       const char *const *argv) {
    if (argc != 2) {
        motech_console_print(con, "usage: toggle <name>");
        return;
    }
    const MoTechCvar *cv = motech_cvar_find(con->cvars, argv[1]);
    if (!cv) {
        motech_console_print(con, "unknown cvar");
        return;
    }
    int rc = motech_cvar_set(con->cvars, argv[1], cv->integer != 0 ? "0" : "1");
    if (rc != MOTECH_OK) {
        motech_console_print(con, motech_status_name(rc));
    }
}

static void cmd_exec(MoTechConsole *con, [[maybe_unused]] void *user, int argc,
                     const char *const *argv) {
    if (argc != 2) {
        motech_console_print(con, "usage: exec <path>");
        return;
    }
    if (!con->reader) {
        motech_console_print(con, "exec: no script reader");
        return;
    }
    if (con->exec_depth >= MAX_EXEC_DEPTH) {
        motech_console_print(con, "exec: nested too deep");
        return;
    }
    char *text = nullptr;
    int rc = con->reader(con->reader_user, argv[1], &text);
    if (rc != MOTECH_OK || !text) {
        char msg[512];
        (void)snprintf(msg, sizeof(msg), "exec: cannot read \"%s\": %s", argv[1],
                       motech_status_name(rc));
        motech_console_print(con, msg);
        free(text);
        return;
    }
    con->exec_depth++;
    (void)motech_console_exec(con, text);
    con->exec_depth--;
    free(text);
}

static void cmd_history(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc,
                        [[maybe_unused]] const char *const *argv) {
    for (size_t i = 0; i < con->history_count; i++) {
        char text[MOTECH_CONSOLE_LINE_MAX + 16];
        (void)snprintf(text, sizeof(text), "%zu  %s", i + 1, motech_console_history_line(con, i));
        motech_console_print(con, text);
    }
}

static void cmd_clear(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc,
                      [[maybe_unused]] const char *const *argv) {
    motech_console_log_clear(con);
}

static int register_builtins(MoTechConsole *c) {
    static const struct {
        const char *name;
        MoTechCmdFn fn;
        const char *help;
    } table[] = {
        {"help", cmd_help, "help [command] shows a command or lists them all"},
        {"cvarlist", cmd_cvarlist, "cvarlist lists every cvar"},
        {"cmdlist", cmd_cmdlist, "cmdlist lists every command"},
        {"set", cmd_set, "set <name> <value> creates or sets a cvar"},
        {"get", cmd_get, "get <name> prints a cvar value"},
        {"toggle", cmd_toggle, "toggle <name> flips a cvar between 0 and 1"},
        {"echo", cmd_echo, "echo <text> prints text"},
        {"exec", cmd_exec, "exec <path> runs a script from the pack"},
        {"history", cmd_history, "history lists submitted lines"},
        {"clear", cmd_clear, "clear empties the log"},
    };
    static_assert(sizeof(table) / sizeof(table[0]) ==
                      sizeof(builtin_names) / sizeof(builtin_names[0]),
                  "builtin table and name list must agree");
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        int rc = motech_console_register(c, table[i].name, table[i].fn, nullptr, table[i].help);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

bool motech_console_is_complete(const MoTechConsole *c) {
    if (!c) {
        return false;
    }
    for (size_t i = 0; i < sizeof(builtin_names) / sizeof(builtin_names[0]); i++) {
        if (!motech_console_has_command(c, builtin_names[i])) {
            return false;
        }
    }
    return true;
}

size_t motech_console_log_count(const MoTechConsole *c) {
    return c ? c->log_count : 0;
}

const char *motech_console_log_line(const MoTechConsole *c, size_t index) {
    if (!c || index >= c->log_count) {
        return nullptr;
    }
    return c->log[(c->log_head + index) % MOTECH_CONSOLE_LOG_LINES];
}

void motech_console_log_clear(MoTechConsole *c) {
    if (!c) {
        return;
    }
    for (size_t i = 0; i < MOTECH_CONSOLE_LOG_LINES; i++) {
        free(c->log[i]);
        c->log[i] = nullptr;
    }
    c->log_head = 0;
    c->log_count = 0;
}

size_t motech_console_history_count(const MoTechConsole *c) {
    return c ? c->history_count : 0;
}

const char *motech_console_history_line(const MoTechConsole *c, size_t index) {
    if (!c || index >= c->history_count) {
        return nullptr;
    }
    return c->history[(c->history_head + index) % MOTECH_CONSOLE_HISTORY_LINES];
}

bool motech_console_is_open(const MoTechConsole *c) {
    return c && c->open;
}

void motech_console_set_open(MoTechConsole *c, bool open) {
    if (c) {
        c->open = open;
        if (!open) {
            c->line_len = 0;
            c->line[0] = 0;
        }
    }
}

void motech_console_toggle(MoTechConsole *c) {
    if (c) {
        motech_console_set_open(c, !c->open);
    }
}

void motech_console_set_toggle_source(MoTechConsole *c, MoTechInputSource source) {
    if (c) {
        c->toggle = source;
    }
}

bool motech_console_handle_input(MoTechConsole *c, const MoTechInputEvent *ev) {
    if (!c || !ev) {
        return false;
    }
    bool is_toggle =
        ev->type == c->toggle.type && ev->device == c->toggle.device && ev->code == c->toggle.code;
    if (is_toggle) {
        if (ev->value != 0.0f) {
            motech_console_toggle(c);
        }
        return true;
    }
    return c->open;
}

void motech_console_input_text(MoTechConsole *c, const char *text) {
    if (!c || !text) {
        return;
    }
    for (; *text && c->line_len + 1 < sizeof(c->line); text++) {
        c->line[c->line_len++] = *text;
    }
    c->line[c->line_len] = 0;
}

void motech_console_input_backspace(MoTechConsole *c) {
    if (c && c->line_len > 0) {
        c->line[--c->line_len] = 0;
    }
}

const char *motech_console_input_line(const MoTechConsole *c) {
    return c ? c->line : "";
}

int motech_console_submit(MoTechConsole *c) {
    if (!c) {
        return MOTECH_ERR_INVALID;
    }
    char line[MOTECH_CONSOLE_LINE_MAX];
    memcpy(line, c->line, c->line_len + 1);
    c->line_len = 0;
    c->line[0] = 0;
    if (line[0] == 0) {
        return MOTECH_OK;
    }
    ring_push(c->history, MOTECH_CONSOLE_HISTORY_LINES, &c->history_head, &c->history_count, line);
    return motech_console_exec(c, line);
}
