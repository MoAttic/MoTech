<!-- motech:generated, do not edit by hand -->
[Prev](Audio) | [Up](Home) | [Next](CoreConformance)

# CoreConfig

Quake 3 style config persistence: archived cvars and key binds as a console script.

- Module: `core`
- Header: `include/motech/config.h`
- Source: `src/core/config.c`

## Types

- `MoTechConfig`: Stores archived cvars and key binds and saves or loads them as a console script.

## Functions

- `motech_config_create`: Returns a config and registers its commands on the console, or nullptr on failure.
- `motech_config_destroy`: Frees the config.
- `motech_config_set_writer`: Replaces the default file writer with the callback.
- `motech_config_set_fs`: Routes the config reads and the default writes through the table.
- `motech_config_is_complete`: Returns true when the console holds every command the config registers.
- `motech_config_bind`: Binds the key name to a console command.
- `motech_config_unbind`: Removes the bind of the key.
- `motech_config_unbind_all`: Clears all binds.
- `motech_config_binding`: Returns the command bound to the key.
- `motech_config_bind_count`: Returns the number of bound keys.
- `motech_config_key_parse`: Fills the input source of the key name or refuses the name.
- `motech_config_key_format`: Writes the lowercase name of the source and returns true, or writes "" and false.
- `motech_config_handle_input`: Consumes the press and the release of a bound key and runs its command.
- `motech_config_render`: Renders every archived cvar and every bind as a console script.
- `motech_config_save`: Saves the config text under the path.
- `motech_config_load_text`: Executes every statement of the text on the console.
- `motech_config_read_file`: Returns the text of the file.
- `motech_config_path_valid`: Returns true for a relative path without "..", at most 200 bytes.

---

## Related

- Module: `core`
- Uses: [CoreConsole](CoreConsole), [CoreCvar](CoreCvar), [CoreFs](CoreFs), [CoreStatus](CoreStatus), [Input](Input)
- Used By: [CoreConformance](CoreConformance), [CoreEngine](CoreEngine)
