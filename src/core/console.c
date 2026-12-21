#include "motech/console.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#include "internal.h"

#define MAX_ARGS 32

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
};

static Command *find_command(const MoTechConsole *c, const char *name) {
    if (!c || !name) {
        return NULL;
    }
    for (size_t i = 0; i < c->count; i++) {
        if (strcasecmp(c->commands[i].name, name) == 0) {
            return &c->commands[i];
        }
    }
    return NULL;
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
        return NULL;
    }
    MoTechConsole *c = (MoTechConsole *)calloc(1, sizeof(MoTechConsole));
    if (!c) {
        return NULL;
    }
    c->cvars = cvars;
    if (motech_console_register(c, "set", cmd_set, NULL, "set <name> <value>") != MOTECH_OK ||
        motech_console_register(c, "echo", cmd_echo, NULL, "echo <text>") != MOTECH_OK) {
        motech_console_destroy(c);
        return NULL;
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
    free(c->commands);
    free(c);
}

void motech_console_set_output(MoTechConsole *c, MoTechConsoleOutputFn fn, void *user) {
    if (c) {
        c->out = fn;
        c->out_user = user;
    }
}

void motech_console_print(MoTechConsole *c, const char *text) {
    if (c && c->out && text) {
        c->out(c->out_user, text);
    }
}

int motech_console_register(MoTechConsole *c, const char *name, MoTechCmdFn fn, void *user,
                            const char *help) {
    if (!c || !fn || !motech_cvar_name_valid(name)) {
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

int motech_console_has_command(const MoTechConsole *c, const char *name) {
    return find_command(c, name) != NULL;
}

const char *motech_console_help(const MoTechConsole *c, const char *name) {
    Command *cmd = find_command(c, name);
    return cmd ? cmd->help : NULL;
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
            snprintf(text, sizeof(text), "\"%s\" is \"%s\" (default \"%s\")", cv->name, cv->string,
                     cv->reset);
            motech_console_print(c, text);
            return MOTECH_OK;
        }
        int rc = motech_cvar_set(c->cvars, argv[0], argv[1]);
        if (rc != MOTECH_OK) {
            snprintf(text, sizeof(text), "cannot set \"%s\": %s", cv->name, motech_status_name(rc));
            motech_console_print(c, text);
        }
        return rc;
    }
    snprintf(text, sizeof(text), "unknown command \"%s\"", argv[0]);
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
