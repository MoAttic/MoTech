#ifndef MOTECH_CONSOLE_H
#define MOTECH_CONSOLE_H

#include <stddef.h>

#include "motech/cvar.h"
#include "motech/input.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The command console: dispatcher, log ring, history, line editor and input capture. The
 * index of a log or history line MUST be below its count.
 */

typedef struct MoTechConsole MoTechConsole;

/* argv[0] is the command name. */
typedef void (*MoTechCmdFn)(MoTechConsole *console, void *user, int argc, const char *const *argv);
typedef void (*MoTechConsoleOutputFn)(void *user, const char *text);
/* Loads a script. Stores a heap string the console releases with free(). */
typedef int (*MoTechConsoleReadFn)(void *user, const char *path, char **text);

constexpr size_t MOTECH_CONSOLE_LOG_LINES = 256;
constexpr size_t MOTECH_CONSOLE_HISTORY_LINES = 64;
constexpr size_t MOTECH_CONSOLE_LINE_MAX = 256;
/* The most scripts that exec reads in one top level run, nested and sibling ones together. */
constexpr size_t MOTECH_CONSOLE_EXEC_MAX = 64;
/* Default toggle key: keyboard code 0x60 (the backtick). */
constexpr uint32_t MOTECH_CONSOLE_TOGGLE_CODE = 0x60;

/**
 * Command dispatcher over a cvar registry. A line holds statements separated by
 * ';' or newlines. Tokens split on whitespace, double quotes group a token and
 * "//" starts a comment. A statement names a command, or a cvar: the name alone
 * prints it and "name value" sets it. Names ignore case. A statement of more than
 * 32 words is refused with MOTECH_ERR_INVALID and does not run.
 *
 * Built in commands, always present: help, cvarlist, cmdlist, set, get, toggle,
 * echo, exec, history and clear.
 * @behavior Returns a console over the cvar registry that runs command lines, or nullptr on
 * failure.
 * @invariant A new console holds the ten built in commands. motech_console_unregister can remove
 * one, and motech_console_is_complete then returns false.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechConsole *) motech_console_create(MoTechCvarRegistry *cvars);
/**
 * Destroys a console.
 * @behavior Frees the console, its log and its history.
 * @invariant The cvar registry is not freed.
 */
void motech_console_destroy(MoTechConsole *console);

/**
 * Sets the output sink.
 * @behavior Sends every printed line to the callback.
 * @invariant The log ring still receives the line.
 */
void motech_console_set_output(MoTechConsole *console, MoTechConsoleOutputFn fn, void *user);
/**
 * Sets the script reader.
 * @behavior Lets the exec command load scripts through the callback.
 * @invariant The text from the reader is released with free().
 */
void motech_console_set_reader(MoTechConsole *console, MoTechConsoleReadFn fn, void *user);
/**
 * Prints a line: it lands in the log ring and goes to the output sink.
 * @behavior Records the line and forwards it to the sink. The text may be one of the console's own
 * log lines.
 * @invariant The log keeps at most MOTECH_CONSOLE_LOG_LINES lines.
 */
void motech_console_print(MoTechConsole *console, const char *text);
/**
 * Adds a line to the log ring only.
 * @behavior Records the line without calling the sink.
 * @invariant The log keeps at most MOTECH_CONSOLE_LOG_LINES lines.
 */
void motech_console_log(MoTechConsole *console, const char *text);

/**
 * Registers a command.
 * @behavior Adds the command with its callback and help text.
 * @invariant Names ignore case. A null console or function and a bad name return
 * MOTECH_ERR_INVALID, a taken name MOTECH_ERR_EXISTS and no memory MOTECH_ERR_NOMEM.
 */
int motech_console_register(MoTechConsole *console, const char *name, MoTechCmdFn fn, void *user,
                            const char *help);
/**
 * Marks a command as one that changes the simulation.
 * @behavior Makes every later run of the command ask the deferral first.
 * @invariant Returns MOTECH_ERR_NOT_FOUND for an unknown name. The mark never goes away.
 */
int motech_console_mark_simulation(MoTechConsole *console, const char *name);
/**
 * Decides when a simulation command runs.
 * @behavior Returns 1 to run the statement now, MOTECH_OK when it kept the statement for the next
 * tick and a negative status to refuse it.
 * @invariant The text is one whole statement that the console reads back as the same words.
 */
typedef int (*MoTechConsoleDeferFn)(void *user, const char *text);
/**
 * Sends every simulation command to a callback. A null function ends that.
 * @behavior Hands the statement of a marked command to the callback before it runs.
 * @invariant Other commands run at once. The engine owns the deferral of its console.
 */
void motech_console_set_deferral(MoTechConsole *console, MoTechConsoleDeferFn fn, void *user);
/**
 * Removes a command.
 * @behavior Drops the command of the name.
 * @invariant Other commands are not touched. An unknown name returns MOTECH_ERR_NOT_FOUND.
 */
int motech_console_unregister(MoTechConsole *console, const char *name);
/**
 * Tests for a command.
 * @behavior Returns true when the command is registered.
 * @invariant The console is not changed.
 */
bool motech_console_has_command(const MoTechConsole *console, const char *name);
/**
 * Reads help text.
 * @behavior Returns the help text of the command.
 * @invariant The console is not changed.
 */
const char *motech_console_help(const MoTechConsole *console MOTECH_BORROWED, const char *name);
/**
 * Counts commands.
 * @behavior Returns the number of registered commands.
 * @invariant The count includes the built in commands that are still registered.
 */
size_t motech_console_command_count(const MoTechConsole *console);

/**
 * Checks the built in commands.
 * @behavior Returns true when every built in command is registered.
 * @invariant The console is not changed.
 */
bool motech_console_is_complete(const MoTechConsole *console);

/**
 * Runs every statement.
 * @behavior Returns the first failure status, or MOTECH_OK.
 * @invariant Statements run in order. exec nests at most 8 deep and one top level call reads at
 * most MOTECH_CONSOLE_EXEC_MAX scripts. A refused exec prints why and the statements after it
 * still run.
 */
int motech_console_exec(MoTechConsole *console, const char *line);

/**
 * Counts log lines.
 * @behavior Returns the number of kept log lines.
 * @invariant The count never exceeds MOTECH_CONSOLE_LOG_LINES.
 */
size_t motech_console_log_count(const MoTechConsole *console);
/**
 * Reads a log line.
 * @behavior Returns the log line at the index, where index 0 is the oldest kept line.
 * @invariant The index is below the log count.
 */
const char *motech_console_log_line(const MoTechConsole *console MOTECH_BORROWED, size_t index);
/**
 * Clears the log.
 * @behavior Drops every log line.
 * @invariant The log count is 0 afterwards.
 */
void motech_console_log_clear(MoTechConsole *console);

/**
 * Counts history lines.
 * @behavior Returns the number of kept submitted lines.
 * @invariant The count never exceeds MOTECH_CONSOLE_HISTORY_LINES.
 */
size_t motech_console_history_count(const MoTechConsole *console);
/**
 * Reads a history line.
 * @behavior Returns the submitted line at the index, where index 0 is the oldest kept line.
 * @invariant The index is below the history count.
 */
const char *motech_console_history_line(const MoTechConsole *console MOTECH_BORROWED, size_t index);

/**
 * Tests the open state.
 * @behavior Returns true while the console is open.
 * @invariant A closed console never captures input.
 */
bool motech_console_is_open(const MoTechConsole *console);
/**
 * Opens or closes the console.
 * @behavior Sets the open state.
 * @invariant A closed console never captures input.
 */
void motech_console_set_open(MoTechConsole *console, bool open);
/**
 * Toggles the console.
 * @behavior Opens a closed console and closes an open one.
 * @invariant A closed console never captures input.
 */
void motech_console_toggle(MoTechConsole *console);
/**
 * Sets the toggle key.
 * @behavior Selects the input source that toggles the console.
 * @invariant The default is the keyboard code MOTECH_CONSOLE_TOGGLE_CODE.
 */
void motech_console_set_toggle_source(MoTechConsole *console, MoTechInputSource source);

/**
 * Input capture routing. Returns true when the console consumed the event: the
 * toggle key press and release always, and every event while the console is
 * open. The caller must not pass a captured event on to the game.
 * @behavior Decides whether the console consumes an input event.
 * @invariant The toggle key press and release are always consumed.
 */
bool motech_console_handle_input(MoTechConsole *console, const MoTechInputEvent *event);

/**
 * Line editor used while open. Text is UTF-8 and text beyond the line limit is dropped, a whole
 * character at a time.
 * @behavior Appends text to the pending line.
 * @invariant The pending line never exceeds MOTECH_CONSOLE_LINE_MAX.
 */
void motech_console_input_text(MoTechConsole *console, const char *text);
/**
 * Erases one character.
 * @behavior Removes the last character of the pending line.
 * @invariant An empty line stays empty.
 */
void motech_console_input_backspace(MoTechConsole *console);
/**
 * Reads the pending line.
 * @behavior Returns the text typed so far.
 * @invariant The console is not changed.
 */
const char *motech_console_input_line(const MoTechConsole *console MOTECH_BORROWED);
/**
 * Records the pending line in the history, runs it and clears it.
 * @behavior Submits the pending line.
 * @invariant The pending line is empty afterwards.
 */
int motech_console_submit(MoTechConsole *console);

#endif
