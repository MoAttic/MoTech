#ifndef MOTECH_CONFIG_H
#define MOTECH_CONFIG_H

#include <stddef.h>
#include <stdint.h>

#include "motech/console.h"
#include "motech/cvar.h"
#include "motech/fs.h"
#include "motech/input.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module Quake 3 style config persistence: archived cvars and key binds as a console script. The
 * console and the registry MUST outlive the config.
 */

/**
 * Quake 3 style config persistence. A config file is a plain console script:
 *
 *   unbindall
 *   seta s_volume "0.8"
 *   bind space "jump"
 *
 * motech_config_create registers these commands on the console:
 *   writeconfig [path]  saves every MOTECH_CVAR_ARCHIVE cvar that is not read only
 *                       and every bind (default path config.cfg)
 *   bind <key> [command...]  binds a key, or prints its bind
 *   unbind <key>        drops one bind
 *   unbindall           drops every bind
 *   seta <name> <value> sets a cvar and archives it, creating it when it is new.
 *                       A refused value does not archive it
 * Loading is the built in console command exec, so a config is also an ordinary
 * script. Command paths follow motech_config_path_valid.
 *
 * Key names are lowercase: a single letter, digit or symbol, or space, enter,
 * tab, escape, backspace, delete, up, down, left, right, f1 to f12, lshift,
 * lctrl, lalt, rshift, rctrl, ralt, semicolon, quote, mouse1 to mouse8 and pad0
 * to pad31. Keyboard codes are ASCII for the printable keys, which matches the
 * default console toggle code. Up, down, left and right are 0x111 to 0x114, f1
 * to f12 are 0x121 to 0x12c, and lshift, lctrl, lalt, rshift, rctrl and ralt are
 * 0x130 to 0x135.
 * @behavior Stores archived cvars and key binds and saves or loads them as a console script.
 * @invariant The config does not own the console or the registry, and both outlive it.
 */
typedef struct MoTechConfig MoTechConfig;

/* Stores `size` bytes of `text` under `path`. Replaces the default file writer. */
typedef int (*MoTechConfigWriteFn)(void *user, const char *path, const char *text, size_t size);

/**
 * Creates a config. `dir` is the folder that relative paths resolve against, nullptr selects the
 * current folder.
 * @behavior Returns a config and registers its commands on the console, or nullptr on failure.
 * @invariant The console and the registry must outlive the config.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechConfig *)
    motech_config_create(MoTechConsole *console, MoTechCvarRegistry *cvars, const char *dir);
/**
 * Destroys a config.
 * @behavior Frees the config.
 * @invariant The console and the registry are not freed. The commands that the config registered
 * leave the console.
 */
void motech_config_destroy(MoTechConfig *config);

/**
 * Sets the writer.
 * @behavior Replaces the default file writer with the callback.
 * @invariant Saving goes through the writer from then on. A null function selects the default
 * writer again.
 */
void motech_config_set_writer(MoTechConfig *config, MoTechConfigWriteFn fn, void *user);
/**
 * Selects the file system seam for reads and the default writer, nullptr selects the real disk.
 * @behavior Routes the config reads and the default writes through the table.
 * @invariant The table must outlive the config.
 */
void motech_config_set_fs(MoTechConfig *config, const MoTechFs *fs);

/**
 * Checks a console.
 * @behavior Returns true when the console holds every command the config registers.
 * @invariant The console is not changed.
 */
bool motech_config_is_complete(const MoTechConsole *console);

/**
 * Binds a key.
 * @behavior Binds the key name to a console command.
 * @invariant A refused call leaves the binds unchanged. A bad key or command returns
 * MOTECH_ERR_INVALID, a bind past 256 keys MOTECH_ERR_FULL and no memory MOTECH_ERR_NOMEM.
 */
int motech_config_bind(MoTechConfig *config, const char *key, const char *command);
/**
 * Drops one bind.
 * @behavior Removes the bind of the key.
 * @invariant Other binds are not touched. A bad key returns MOTECH_ERR_INVALID and a key without
 * a bind MOTECH_ERR_NOT_FOUND.
 */
int motech_config_unbind(MoTechConfig *config, const char *key);
/**
 * Drops every bind.
 * @behavior Clears all binds.
 * @invariant The bind count is 0 afterwards.
 */
void motech_config_unbind_all(MoTechConfig *config);
/**
 * Reads a bind. Returns nullptr when the key is not bound or not a valid key name.
 * @behavior Returns the command bound to the key.
 * @invariant The config is not changed.
 */
MOTECH_NULLABLE(const char *)
motech_config_binding(const MoTechConfig *config MOTECH_BORROWED, const char *key);
/**
 * Counts binds.
 * @behavior Returns the number of bound keys.
 * @invariant The count is 0 after motech_config_unbind_all.
 */
size_t motech_config_bind_count(const MoTechConfig *config);

/**
 * Parses a key name. Parse accepts upper case.
 * @behavior Fills the input source of the key name or refuses the name.
 * @invariant Upper and lower case names give the same source.
 */
int motech_config_key_parse(const char *name, MoTechInputSource *source);

/* The bytes of the longest key name, its end included. */
constexpr size_t MOTECH_CONFIG_KEY_BYTES = 16;

/**
 * Formats a key name. Format needs 16 bytes, "" for no name.
 * @behavior Writes the lowercase name of the source and returns true, or writes "" and false.
 * @invariant The output never exceeds 16 bytes.
 */
bool motech_config_key_format(MoTechInputSource source, char out[MOTECH_CONFIG_KEY_BYTES]);

/**
 * Runs the command of a bound button. Returns true when the event is consumed:
 * the press and the release of a bound key, so the game never sees half a pair.
 * @behavior Consumes the press and the release of a bound key and runs its command. A value that
 * is not a number is consumed and runs nothing.
 * @invariant The game never sees half of a press and release pair.
 */
bool motech_config_handle_input(MoTechConfig *config, const MoTechInputEvent *event);

/**
 * Builds the config text on the heap, free() it. Read only cvars and cvar values that cannot be
 * quoted are skipped.
 * @behavior Renders every archived cvar and every bind as a console script.
 * @invariant The text loads back through motech_config_load_text.
 */
int motech_config_render(const MoTechConfig *config, char **text);
/**
 * Renders and stores it through the writer.
 * @behavior Saves the config text under the path, which MUST pass motech_config_path_valid and end
 * in ".cfg". The default writer also refuses a path that crosses a symbolic link.
 * @invariant A path that fails these rules is refused with MOTECH_ERR_INVALID and a text over
 * 1 MiB, the most that can be read back, with MOTECH_ERR_FULL. A refusal writes no file.
 */
int motech_config_save(MoTechConfig *config, const char *path);
/**
 * Runs the text as a console script.
 * @behavior Executes every statement of the text on the console.
 * @invariant The text is not changed.
 */
int motech_config_load_text(MoTechConfig *config, const char *text);
/**
 * Reads a relative path under the config folder. The text is heap allocated.
 * @behavior Returns the text of the file.
 * @invariant A path that fails the path rules is refused.
 */
int motech_config_read_file(const MoTechConfig *config, const char *path, char **text);

/**
 * Checks a config path.
 * @behavior Returns true for a relative path of at most 200 bytes with no "..", backslash, drive
 * letter or control byte.
 * @invariant The check reads the text only and touches no file.
 */
bool motech_config_path_valid(const char *path);

#endif
