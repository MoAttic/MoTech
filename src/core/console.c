#include "motech/console.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "motech/text.h"

constexpr int MAX_ARGS = 32;
constexpr int MAX_EXEC_DEPTH = 8;
constexpr size_t REFUSAL_BYTES = 512;
constexpr size_t REPLY_BYTES = 512;
constexpr size_t COUNT_BYTES = 64;
constexpr size_t NUMBER_BYTES = 16; /* the number before a history line */
constexpr size_t COMMANDS_FIRST_CAP = 16;
constexpr int SET_ARGS = 3; /* the command, the cvar name and the value */
/* A UTF-8 continuation byte has 10 in its top two bits, and every byte of 0x80 up is not ASCII. */
constexpr unsigned UTF8_TOP_BITS = 0xC0u;
constexpr unsigned UTF8_CONTINUATION_BITS = 0x80u;
constexpr unsigned UTF8_FIRST_NON_ASCII_BYTE = 0x80u;

/** A registered command with its help text and handler. */
typedef struct Command {
    char *name;
    char *help;
    MoTechCmdFn fn;
    void *user;
    bool simulation; /* changes the simulation, so the deferral decides when it runs */
} Command;

/** The commands, log, history and input line of one console. */
struct MoTechConsole {
    MoTechCvarRegistry *cvars;
    Command *commands;
    size_t count;
    size_t cap;
    MoTechConsoleOutputFn out;
    void *out_user;
    MoTechConsoleReadFn reader;
    void *reader_user;
    MoTechConsoleDeferFn defer;
    void *defer_user;
    char *log[MOTECH_CONSOLE_LOG_LINES];
    bool log_command[MOTECH_CONSOLE_LOG_LINES]; /* the line of the slot is a submitted command */
    size_t log_head;                            /* index of the oldest line */
    size_t log_count;
    size_t scroll;    /* log lines below the view, 0 at the newest */
    size_t view_page; /* log lines the view shows */
    size_t view_top;  /* oldest log lines that fill the view */
    char *history[MOTECH_CONSOLE_HISTORY_LINES];
    size_t history_head;
    size_t history_count;
    size_t recalled; /* the history line in the editor, 1 the newest, 0 for the draft */
    char draft[MOTECH_CONSOLE_LINE_MAX];
    char line[MOTECH_CONSOLE_LINE_MAX];
    size_t line_len;
    size_t cursor; /* byte of the line, at the start of a character or at the end */
    bool open;
    int exec_depth;
    size_t run_depth;  /* nested calls of motech_console_exec */
    size_t exec_count; /* scripts read since the outermost of those calls began */
    MoTechInputSource toggle;
};

static int register_builtins(MoTechConsole *c);

/** Returns the command of a name, ignoring case, or nullptr. */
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

/** Prints its words joined by spaces, as many as fit one reply. */
static void cmd_echo(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)user;
    char line[REPLY_BYTES];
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

/** Sets a cvar, creating it first when it is new. */
static void cmd_set(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)user;
    if (argc != SET_ARGS) {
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
    c->view_page = 1;
    c->view_top = 1;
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

/**
 * Appends a copy to a ring of owned strings, dropping the oldest when it is full. Returns the slot
 * of the copy, or the capacity when there is no memory for it.
 */
static size_t ring_push(char **ring, size_t cap, size_t *head, size_t *count, const char *text) {
    char *copy = motech_strdup(text);
    if (!copy) {
        return cap;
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
    return slot;
}

/** Holds the scrollback between the newest line and the page of the oldest ones. */
static void clamp_scroll(MoTechConsole *c) {
    size_t limit = c->log_count > c->view_top ? c->log_count - c->view_top : 0;
    if (c->scroll > limit) {
        c->scroll = limit;
    }
}

/** Keeps a line in the log. A view that is scrolled back stays on the lines it shows. */
static void log_push(MoTechConsole *c, const char *text, bool command) {
    size_t slot = ring_push(c->log, MOTECH_CONSOLE_LOG_LINES, &c->log_head, &c->log_count, text);
    if (slot == MOTECH_CONSOLE_LOG_LINES) {
        return;
    }
    c->log_command[slot] = command;
    if (c->scroll > 0) {
        c->scroll++;
        clamp_scroll(c);
    }
}

void motech_console_log(MoTechConsole *c, const char *text) {
    if (c && text) {
        log_push(c, text, false);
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

/** Logs a line and hands it to the output sink. */
static void print_line(MoTechConsole *c, const char *text, bool command) {
    /* the text may be a log line, which the push below can drop */
    char *copy = motech_strdup(text);
    const char *line = copy ? copy : text;
    log_push(c, line, command);
    if (c->out) {
        c->out(c->out_user, line);
    }
    free(copy);
}

void motech_console_print(MoTechConsole *c, const char *text) {
    if (c && text) {
        print_line(c, text, false);
    }
}

/** Accepts a cvar name, optionally led by '+' or '-' for held input actions. */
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
        size_t cap = c->cap ? c->cap * 2 : COMMANDS_FIRST_CAP;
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
    cmd->simulation = false;
    c->count++;
    return MOTECH_OK;
}

int motech_console_mark_simulation(MoTechConsole *c, const char *name) {
    Command *cmd = find_command(c, name);
    if (!cmd) {
        return MOTECH_ERR_NOT_FOUND;
    }
    cmd->simulation = true;
    return MOTECH_OK;
}

void motech_console_set_deferral(MoTechConsole *c, MoTechConsoleDeferFn fn, void *user) {
    if (c) {
        c->defer = fn;
        c->defer_user = user;
    }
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

/** The words of one statement. A word past MAX_ARGS only sets `overflow`. */
typedef struct Statement {
    int argc;
    bool overflow;
    char *argv[MAX_ARGS];
} Statement;

/** Asks the deferral about a simulation command. Returns 1 when the command runs now. */
static int ask_deferral(const MoTechConsole *c, const Statement *words) {
    char text[MOTECH_CONSOLE_LINE_MAX];
    size_t used = 0;
    for (int i = 0; i < words->argc; i++) {
        /* only a bare word holds a quote, and a bare word reads back without quotes around it */
        const char *quote = strchr(words->argv[i], '"') != nullptr ? "" : "\"";
        int n = snprintf(text + used, sizeof(text) - used, "%s%s%s%s", i > 0 ? " " : "", quote,
                         words->argv[i], quote);
        if (n < 0 || (size_t)n >= sizeof(text) - used) {
            return MOTECH_ERR_FULL;
        }
        used += (size_t)n;
    }
    return c->defer(c->defer_user, text);
}

/** Runs a command, or hands it to the deferral when it changes the simulation. */
static int run_command(MoTechConsole *c, const Command *cmd, const Statement *words) {
    int rc = cmd->simulation && c->defer ? ask_deferral(c, words) : 1;
    if (rc == 1) {
        cmd->fn(c, cmd->user, words->argc, (const char *const *)words->argv);
        return MOTECH_OK;
    }
    if (rc != MOTECH_OK) {
        motech_console_print(c, motech_status_name(rc));
    }
    return rc;
}

/** Runs one statement: a command, or a cvar to print or set. */
static int run_statement(MoTechConsole *c, Statement *words) {
    char **argv = words->argv;
    int argc = words->argc;
    if (words->overflow) {
        char refusal[REFUSAL_BYTES];
        motech_text_message(refusal, sizeof(refusal),
                            "\"%s\" takes at most %d words, quote the text", argv[0], MAX_ARGS);
        motech_console_print(c, refusal);
        return MOTECH_ERR_INVALID;
    }
    Command *cmd = find_command(c, argv[0]);
    if (cmd) {
        return run_command(c, cmd, words);
    }
    const MoTechCvar *cv = motech_cvar_find(c->cvars, argv[0]);
    char text[REPLY_BYTES];
    if (cv) {
        if (argc == 1) {
            motech_text_message(text, sizeof(text), "\"%s\" is \"%s\" (default \"%s\")", cv->name,
                                cv->string, cv->reset);
            motech_console_print(c, text);
            return MOTECH_OK;
        }
        int rc = motech_cvar_set(c->cvars, argv[0], argv[1]);
        if (rc != MOTECH_OK) {
            motech_text_message(text, sizeof(text), "cannot set \"%s\": %s", cv->name,
                                motech_status_name(rc));
            motech_console_print(c, text);
        }
        return rc;
    }
    motech_text_message(text, sizeof(text), "unknown command \"%s\"", argv[0]);
    motech_console_print(c, text);
    return MOTECH_ERR_NOT_FOUND;
}

/** Adds a word, or notes that there is no room for it. */
static void add_word(Statement *out, char *word) {
    if (out->argc < MAX_ARGS) {
        out->argv[out->argc++] = word;
    } else {
        out->overflow = true;
    }
}

/** Tells whether the text starts a comment. */
static bool is_comment(const char *p) {
    return p[0] == '/' && p[1] == '/';
}

/** Moves to the end of the line. */
static char *skip_line(char *p) {
    while (*p && *p != '\n') {
        p++;
    }
    return p;
}

/** Cuts the word that ends at the next quote and returns the text behind it. */
static char *cut_quoted(char *p, Statement *out) {
    add_word(out, p);
    while (*p && *p != '"') {
        p++;
    }
    if (*p) {
        *p++ = 0;
    }
    return p;
}

/** Cuts a bare word and returns the text behind it. Sets `end` when the statement ends there. */
static char *cut_bare(char *p, Statement *out, bool *end) {
    add_word(out, p);
    while (*p && !isspace((unsigned char)*p) && *p != ';') {
        if (is_comment(p)) {
            break;
        }
        p++;
    }
    if (*p == 0) {
        return p;
    }
    bool comment = *p == '/';
    *end = *p == '\n' || *p == ';';
    *p++ = 0;
    return comment ? skip_line(p) : p;
}

/** Splits the next statement into words in place and returns the text behind it. */
static char *read_statement(char *p, Statement *out) {
    bool end = false;
    out->argc = 0;
    out->overflow = false;
    while (!end && *p) {
        if (*p == ';' || *p == '\n') {
            p++;
            end = true;
        } else if (isspace((unsigned char)*p)) {
            p++;
        } else if (is_comment(p)) {
            p = skip_line(p);
        } else {
            p = *p == '"' ? cut_quoted(p + 1, out) : cut_bare(p, out, &end);
        }
    }
    return p;
}

int motech_console_exec(MoTechConsole *c, const char *line) {
    if (!c || !line) {
        return MOTECH_ERR_INVALID;
    }
    char *buf = motech_strdup(line);
    if (!buf) {
        return MOTECH_ERR_NOMEM;
    }
    if (c->run_depth == 0) {
        c->exec_count = 0; /* a new top level run has the whole budget */
    }
    c->run_depth++;
    int first_error = MOTECH_OK;
    char *p = buf;
    while (*p) {
        Statement words;
        p = read_statement(p, &words);
        int rc = words.argc > 0 ? run_statement(c, &words) : MOTECH_OK;
        first_error = first_error == MOTECH_OK ? rc : first_error;
    }
    c->run_depth--;
    free(buf);
    return first_error;
}

/* Built in commands. */

/** Prints one cvar with its value, default and readonly mark. */
static void list_cvar(void *user, const MoTechCvar *cv) {
    char text[REPLY_BYTES];
    motech_text_message(text, sizeof(text), "%s \"%s\" (default \"%s\")%s", cv->name, cv->string,
                        cv->reset, (cv->flags & MOTECH_CVAR_READONLY) ? " readonly" : "");
    motech_console_print((MoTechConsole *)user, text);
}

/** Prints every cvar and then how many there are. */
static void cmd_cvarlist(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc,
                         [[maybe_unused]] const char *const *argv) {
    motech_cvar_each(con->cvars, list_cvar, con);
    char text[COUNT_BYTES];
    motech_text_message(text, sizeof(text), "%zu cvars", motech_cvar_count(con->cvars));
    motech_console_print(con, text);
}

/** Prints every command with its help and then how many there are. */
static void cmd_cmdlist(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc,
                        [[maybe_unused]] const char *const *argv) {
    for (size_t i = 0; i < con->count; i++) {
        char text[REPLY_BYTES];
        motech_text_message(text, sizeof(text), "%s  %s", con->commands[i].name,
                            con->commands[i].help);
        motech_console_print(con, text);
    }
    char text[COUNT_BYTES];
    motech_text_message(text, sizeof(text), "%zu commands", con->count);
    motech_console_print(con, text);
}

/** Prints the help of one command, or lists them all when none is named. */
static void cmd_help(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    if (argc < 2) {
        cmd_cmdlist(con, user, argc, argv);
        return;
    }
    const char *help = motech_console_help(con, argv[1]);
    char text[REPLY_BYTES];
    if (help) {
        motech_text_message(text, sizeof(text), "%s: %s", argv[1], help);
    } else {
        motech_text_message(text, sizeof(text), "no help for \"%s\"", argv[1]);
    }
    motech_console_print(con, text);
}

/** Prints the value of one cvar. */
static void cmd_get(MoTechConsole *con, [[maybe_unused]] void *user, int argc,
                    const char *const *argv) {
    if (argc != 2) {
        motech_console_print(con, "usage: get <name>");
        return;
    }
    const MoTechCvar *cv = motech_cvar_find(con->cvars, argv[1]);
    char text[REPLY_BYTES];
    if (cv) {
        motech_text_message(text, sizeof(text), "%s = %s", cv->name, cv->string);
    } else {
        motech_text_message(text, sizeof(text), "unknown cvar \"%s\"", argv[1]);
    }
    motech_console_print(con, text);
}

/** Sets a cvar to 0 when its integer value is not 0, and to 1 otherwise. */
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

/** Reads a script through the reader and runs it, to a bounded nesting depth and total count. */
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
    /* the depth limit alone lets a script that runs itself twice or more grow without end */
    if (con->exec_count >= MOTECH_CONSOLE_EXEC_MAX) {
        motech_console_print(con, "exec: too many scripts in one run");
        return;
    }
    if (con->exec_depth >= MAX_EXEC_DEPTH) {
        motech_console_print(con, "exec: nested too deep");
        return;
    }
    char *text = nullptr;
    con->exec_count++;
    int rc = con->reader(con->reader_user, argv[1], &text);
    if (rc != MOTECH_OK || !text) {
        char msg[REPLY_BYTES];
        motech_text_message(msg, sizeof(msg), "exec: cannot read \"%s\": %s", argv[1],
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

/** Prints the submitted lines, numbered from the oldest. */
static void cmd_history(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc,
                        [[maybe_unused]] const char *const *argv) {
    for (size_t i = 0; i < con->history_count; i++) {
        char text[MOTECH_CONSOLE_LINE_MAX + NUMBER_BYTES];
        motech_text_message(text, sizeof(text), "%zu  %s", i + 1,
                            motech_console_history_line(con, i));
        motech_console_print(con, text);
    }
}

/** Empties the console log. */
static void cmd_clear(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc,
                      [[maybe_unused]] const char *const *argv) {
    motech_console_log_clear(con);
}

/** The commands that every console has, in the order cmdlist prints them. */
static const struct {
    const char *name;
    MoTechCmdFn fn;
    const char *help;
} builtins[] = {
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

static constexpr size_t BUILTINS = sizeof(builtins) / sizeof(builtins[0]);

/** Registers every built in command. */
static int register_builtins(MoTechConsole *c) {
    for (size_t i = 0; i < BUILTINS; i++) {
        int rc =
            motech_console_register(c, builtins[i].name, builtins[i].fn, nullptr, builtins[i].help);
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
    for (size_t i = 0; i < BUILTINS; i++) {
        if (!motech_console_has_command(c, builtins[i].name)) {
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

bool motech_console_log_is_command(const MoTechConsole *c, size_t index) {
    return c && index < c->log_count &&
           c->log_command[(c->log_head + index) % MOTECH_CONSOLE_LOG_LINES];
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
    c->scroll = 0;
}

void motech_console_set_view(MoTechConsole *c, size_t page, size_t top) {
    if (c) {
        c->view_page = page > 0 ? page : 1;
        c->view_top = top > 0 ? top : 1;
        clamp_scroll(c);
    }
}

void motech_console_scroll(MoTechConsole *c, ptrdiff_t lines) {
    if (!c) {
        return;
    }
    if (lines < 0) {
        size_t down = (size_t)0 - (size_t)lines;
        c->scroll = down < c->scroll ? c->scroll - down : 0;
        return;
    }
    /* the count of the log bounds the step, so the sum cannot wrap */
    size_t up = (size_t)lines < c->log_count ? (size_t)lines : c->log_count;
    c->scroll += up;
    clamp_scroll(c);
}

void motech_console_scroll_pages(MoTechConsole *c, int pages) {
    if (!c) {
        return;
    }
    /* a log of this many lines has no more pages than lines */
    constexpr int most = (int)MOTECH_CONSOLE_LOG_LINES;
    int turned = pages > most ? most : pages;
    turned = turned < -most ? -most : turned;
    size_t step = c->view_page > 1 ? c->view_page - 1 : 1;
    step = step < MOTECH_CONSOLE_LOG_LINES ? step : MOTECH_CONSOLE_LOG_LINES;
    motech_console_scroll(c, (ptrdiff_t)turned * (ptrdiff_t)step);
}

size_t motech_console_scroll_offset(const MoTechConsole *c) {
    return c ? c->scroll : 0;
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

/** Puts a line the editor once held back in it, with the cursor at its end. */
static void load_line(MoTechConsole *c, const char *text) {
    c->line_len = strlen(text); /* the editor held it, so it fits */
    memcpy(c->line, text, c->line_len + 1);
    c->cursor = c->line_len;
}

/** Empties the editor and forgets the draft. */
static void reset_line(MoTechConsole *c) {
    load_line(c, "");
    c->draft[0] = 0;
    c->recalled = 0;
}

void motech_console_history_previous(MoTechConsole *c) {
    if (!c || c->recalled >= c->history_count) {
        return;
    }
    if (c->recalled == 0) {
        memcpy(c->draft, c->line, c->line_len + 1);
    }
    c->recalled++;
    load_line(c, motech_console_history_line(c, c->history_count - c->recalled));
}

void motech_console_history_next(MoTechConsole *c) {
    if (!c || c->recalled == 0) {
        return;
    }
    c->recalled--;
    load_line(c, c->recalled == 0 ? c->draft
                                  : motech_console_history_line(c, c->history_count - c->recalled));
}

bool motech_console_is_open(const MoTechConsole *c) {
    return c && c->open;
}

void motech_console_set_open(MoTechConsole *c, bool open) {
    if (c) {
        c->open = open;
        if (!open) {
            reset_line(c);
            c->scroll = 0;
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
        if (fabsf(ev->value) > 0.0f) { /* false for a value that is not a number */
            motech_console_toggle(c);
        }
        return true;
    }
    return c->open;
}

/** True for a byte inside a UTF-8 character, which is never its first byte. */
static bool is_continuation(char byte) {
    return ((unsigned char)byte & UTF8_TOP_BITS) == UTF8_CONTINUATION_BITS;
}

/** Returns the start of the UTF-8 character that ends before the byte, or 0 at the start. */
static size_t character_before(const MoTechConsole *c, size_t at) {
    if (at == 0) {
        return 0;
    }
    at--;
    while (is_continuation(c->line[at]) && at > 0 &&
           (unsigned char)c->line[at - 1] >= UTF8_FIRST_NON_ASCII_BYTE) {
        at--;
    }
    return at;
}

/** Returns the end of the UTF-8 character that starts at the byte, or the end of the line. */
static size_t character_after(const MoTechConsole *c, size_t at) {
    if (at >= c->line_len) {
        return c->line_len;
    }
    at++;
    while (at < c->line_len && is_continuation(c->line[at])) {
        at++;
    }
    return at;
}

/** Cuts the bytes from `from` up to `to` out of the line and puts the cursor there. */
static void cut(MoTechConsole *c, size_t from, size_t to) {
    memmove(c->line + from, c->line + to, c->line_len - to + 1);
    c->line_len -= to - from;
    c->cursor = from;
}

void motech_console_input_text(MoTechConsole *c, const char *text) {
    if (!c || !text) {
        return;
    }
    size_t room = sizeof(c->line) - 1 - c->line_len;
    size_t take = 0;
    while (take < room && text[take]) {
        take++;
    }
    /* the line limit would cut a character, so none of it goes in */
    while (take > 0 && is_continuation(text[take])) {
        take--;
    }
    char *at = c->line + c->cursor;
    memmove(at + take, at, c->line_len - c->cursor + 1);
    memcpy(at, text, take);
    c->line_len += take;
    c->cursor += take;
}

void motech_console_input_backspace(MoTechConsole *c) {
    if (c) {
        cut(c, character_before(c, c->cursor), c->cursor);
    }
}

void motech_console_input_delete(MoTechConsole *c) {
    if (c) {
        cut(c, c->cursor, character_after(c, c->cursor));
    }
}

void motech_console_input_move(MoTechConsole *c, MoTechConsoleMove move) {
    if (!c) {
        return;
    }
    switch (move) {
    case MOTECH_CONSOLE_MOVE_LEFT:
        c->cursor = character_before(c, c->cursor);
        break;
    case MOTECH_CONSOLE_MOVE_RIGHT:
        c->cursor = character_after(c, c->cursor);
        break;
    case MOTECH_CONSOLE_MOVE_HOME:
        c->cursor = 0;
        break;
    case MOTECH_CONSOLE_MOVE_END:
        c->cursor = c->line_len;
        break;
    }
}

size_t motech_console_input_cursor(const MoTechConsole *c) {
    return c ? c->cursor : 0;
}

const char *motech_console_input_line(const MoTechConsole *c) {
    return c ? c->line : "";
}

int motech_console_submit(MoTechConsole *c) {
    if (!c) {
        return MOTECH_ERR_INVALID;
    }
    /* the prompt and the line behind it, which is what the log shows */
    constexpr size_t prompt = sizeof(MOTECH_CONSOLE_PROMPT) - 1;
    char echo[sizeof(MOTECH_CONSOLE_PROMPT) + MOTECH_CONSOLE_LINE_MAX];
    memcpy(echo, MOTECH_CONSOLE_PROMPT, prompt);
    memcpy(echo + prompt, c->line, c->line_len + 1);
    const char *line = echo + prompt;
    reset_line(c);
    c->scroll = 0;
    if (line[0] == 0) {
        return MOTECH_OK;
    }
    (void)ring_push(c->history, MOTECH_CONSOLE_HISTORY_LINES, &c->history_head, &c->history_count,
                    line);
    print_line(c, echo, true);
    return motech_console_exec(c, line);
}
