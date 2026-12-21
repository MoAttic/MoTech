#ifndef MOTECH_CONFIG_H
#define MOTECH_CONFIG_H

#include <stddef.h>
#include <stdint.h>

#include "motech/console.h"
#include "motech/cvar.h"
#include "motech/fs.h"
#include "motech/input.h"
#include "motech/status.h"

/*
 * Quake 3 style config persistence. A config file is a plain console script:
 *
 *   unbindall
 *   seta s_volume "0.8"
 *   bind space "jump"
 *
 * motech_config_create registers these commands on the console:
 *   writeconfig [path]  saves every MOTECH_CVAR_ARCHIVE cvar and every bind
 *                       (default path config.cfg)
 *   bind <key> [command...]  binds a key, or prints its bind
 *   unbind <key>        drops one bind
 *   unbindall           drops every bind
 *   seta <name> <value> sets a cvar and, when it is new, archives it
 * Loading is the built in console command exec, so a config is also an ordinary
 * script. Command paths must be relative and must not contain "..".
 *
 * Key names are lowercase: a single letter, digit or symbol, or space, enter,
 * tab, escape, backspace, delete, up, down, left, right, f1 to f12, semicolon,
 * quote, mouse1 to mouse8 and pad0 to pad31. Keyboard codes are ASCII for the
 * printable keys, which matches the default console toggle code.
 */
typedef struct MoTechConfig MoTechConfig;

/* Stores `size` bytes of `text` under `path`. Replaces the default file writer. */
typedef int (*MoTechConfigWriteFn)(void *user, const char *path, const char *text, size_t size);

/*
 * `dir` is the folder that relative paths resolve against, nullptr selects the
 * current folder. The config does not own the console or the registry, and both
 * must outlive it.
 */
[[nodiscard]] MoTechConfig *motech_config_create(MoTechConsole *console, MoTechCvarRegistry *cvars,
                                                 const char *dir);
void motech_config_destroy(MoTechConfig *config);

void motech_config_set_writer(MoTechConfig *config, MoTechConfigWriteFn fn, void *user);
/* Selects the file system seam for reads and the default writer, nullptr selects the real disk. */
void motech_config_set_fs(MoTechConfig *config, const MoTechFs *fs);

/* True when the console holds every command the config registers. */
bool motech_config_is_complete(const MoTechConsole *console);

int motech_config_bind(MoTechConfig *config, const char *key, const char *command);
int motech_config_unbind(MoTechConfig *config, const char *key);
void motech_config_unbind_all(MoTechConfig *config);
/* nullptr when the key is not bound or not a valid key name. */
const char *motech_config_binding(const MoTechConfig *config, const char *key);
size_t motech_config_bind_count(const MoTechConfig *config);

/* Key names. Parse accepts upper case. Format needs 16 bytes, "" for no name. */
int motech_config_key_parse(const char *name, MoTechInputSource *source);
bool motech_config_key_format(MoTechInputSource source, char out[16]);

/*
 * Runs the command of a bound button. Returns true when the event is consumed:
 * the press and the release of a bound key, so the game never sees half a pair.
 */
bool motech_config_handle_input(MoTechConfig *config, const MoTechInputEvent *event);

/* Builds the config text on the heap, free() it. Cvar values that cannot be quoted are skipped. */
int motech_config_render(const MoTechConfig *config, char **text);
/* Renders and stores it through the writer. */
int motech_config_save(MoTechConfig *config, const char *path);
/* Runs the text as a console script. */
int motech_config_load_text(MoTechConfig *config, const char *text);
/* Reads a relative path under the config folder. The text is heap allocated. */
int motech_config_read_file(const MoTechConfig *config, const char *path, char **text);

/* True for a relative path without "..", at most 200 bytes. */
bool motech_config_path_valid(const char *path);

#endif
