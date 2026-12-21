#ifndef MOTECH_CONSOLE_H
#define MOTECH_CONSOLE_H

#include <stddef.h>

#include "motech/cvar.h"
#include "motech/input.h"
#include "motech/status.h"

typedef struct MoTechConsole MoTechConsole;

/* argv[0] is the command name. */
typedef void (*MoTechCmdFn)(MoTechConsole *console, void *user, int argc, const char *const *argv);
typedef void (*MoTechConsoleOutputFn)(void *user, const char *text);
/* Loads a script. Stores a heap string the console releases with free(). */
typedef int (*MoTechConsoleReadFn)(void *user, const char *path, char **text);

constexpr size_t MOTECH_CONSOLE_LOG_LINES = 256;
constexpr size_t MOTECH_CONSOLE_HISTORY_LINES = 64;
constexpr size_t MOTECH_CONSOLE_LINE_MAX = 256;
/* Default toggle key: keyboard code 0x60 (the backtick). */
constexpr uint32_t MOTECH_CONSOLE_TOGGLE_CODE = 0x60;

/*
 * Command dispatcher over a cvar registry. A line holds statements separated by
 * ';' or newlines. Tokens split on whitespace, double quotes group a token and
 * "//" starts a comment. A statement names a command, or a cvar: the name alone
 * prints it and "name value" sets it. Names ignore case.
 *
 * Built in commands, always present: help, cvarlist, cmdlist, set, get, toggle,
 * echo, exec, history and clear.
 */
[[nodiscard]] MoTechConsole *motech_console_create(MoTechCvarRegistry *cvars);
void motech_console_destroy(MoTechConsole *console);

void motech_console_set_output(MoTechConsole *console, MoTechConsoleOutputFn fn, void *user);
void motech_console_set_reader(MoTechConsole *console, MoTechConsoleReadFn fn, void *user);
/* Prints a line: it lands in the log ring and goes to the output sink. */
void motech_console_print(MoTechConsole *console, const char *text);
/* Adds a line to the log ring only. */
void motech_console_log(MoTechConsole *console, const char *text);

int motech_console_register(MoTechConsole *console, const char *name, MoTechCmdFn fn, void *user,
                            const char *help);
int motech_console_unregister(MoTechConsole *console, const char *name);
bool motech_console_has_command(const MoTechConsole *console, const char *name);
const char *motech_console_help(const MoTechConsole *console, const char *name);
size_t motech_console_command_count(const MoTechConsole *console);

/* True when every built in command is registered. */
bool motech_console_is_complete(const MoTechConsole *console);

/* Runs every statement. Returns the first failure status, or MOTECH_OK. */
int motech_console_exec(MoTechConsole *console, const char *line);

/* Log ring: index 0 is the oldest kept line. */
size_t motech_console_log_count(const MoTechConsole *console);
const char *motech_console_log_line(const MoTechConsole *console, size_t index);
void motech_console_log_clear(MoTechConsole *console);

/* History of submitted lines: index 0 is the oldest kept line. */
size_t motech_console_history_count(const MoTechConsole *console);
const char *motech_console_history_line(const MoTechConsole *console, size_t index);

/* Open and close. A closed console never captures input. */
bool motech_console_is_open(const MoTechConsole *console);
void motech_console_set_open(MoTechConsole *console, bool open);
void motech_console_toggle(MoTechConsole *console);
void motech_console_set_toggle_source(MoTechConsole *console, MoTechInputSource source);

/*
 * Input capture routing. Returns true when the console consumed the event: the
 * toggle key press and release always, and every event while the console is
 * open. The caller must not pass a captured event on to the game.
 */
bool motech_console_handle_input(MoTechConsole *console, const MoTechInputEvent *event);

/* Line editor used while open. Text beyond the line limit is dropped. */
void motech_console_input_text(MoTechConsole *console, const char *text);
void motech_console_input_backspace(MoTechConsole *console);
const char *motech_console_input_line(const MoTechConsole *console);
/* Records the pending line in the history, runs it and clears it. */
int motech_console_submit(MoTechConsole *console);

#endif
