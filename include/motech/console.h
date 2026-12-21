#ifndef MOTECH_CONSOLE_H
#define MOTECH_CONSOLE_H

#include <stddef.h>

#include "motech/cvar.h"
#include "motech/status.h"

MOTECH_EXTERN_C_BEGIN

typedef struct MoTechConsole MoTechConsole;

/* argv[0] is the command name. */
typedef void (*MoTechCmdFn)(MoTechConsole *console, void *user, int argc, const char *const *argv);
typedef void (*MoTechConsoleOutputFn)(void *user, const char *text);

/*
 * Command dispatcher over a cvar registry. A line holds statements separated by
 * ';' or newlines. Tokens split on whitespace, double quotes group a token and
 * "//" starts a comment. A statement names a command, or a cvar: the name alone
 * prints it and "name value" sets it. Names ignore case. Built in commands: set
 * (creates the cvar when missing) and echo.
 */
MoTechConsole *motech_console_create(MoTechCvarRegistry *cvars);
void motech_console_destroy(MoTechConsole *console);

void motech_console_set_output(MoTechConsole *console, MoTechConsoleOutputFn fn, void *user);
void motech_console_print(MoTechConsole *console, const char *text);

int motech_console_register(MoTechConsole *console, const char *name, MoTechCmdFn fn, void *user,
                            const char *help);
int motech_console_unregister(MoTechConsole *console, const char *name);
int motech_console_has_command(const MoTechConsole *console, const char *name);
const char *motech_console_help(const MoTechConsole *console, const char *name);
size_t motech_console_command_count(const MoTechConsole *console);

/* Runs every statement. Returns the first failure status, or MOTECH_OK. */
int motech_console_exec(MoTechConsole *console, const char *line);

MOTECH_EXTERN_C_END

#endif
