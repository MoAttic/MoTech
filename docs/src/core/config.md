<!-- motech:generated, do not edit by hand -->
[Prev](../character_blend/character_blend.md) | [Up](../../Home.md) | [Next](conformance.md)

# config

Quake 3 style config persistence: archived cvars and key binds as a console script. The console and the registry MUST outlive the config.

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
- `motech_config_handle_input`: Consumes the press and the release of a bound key and runs its command. A value that is not a number is consumed and runs nothing.
- `motech_config_render`: Renders every archived cvar and every bind as a console script.
- `motech_config_save`: Saves the config text under the path, which MUST pass motech_config_path_valid and end in ".cfg". The default writer also refuses a path that crosses a symbolic link.
- `motech_config_load_text`: Executes every statement of the text on the console.
- `motech_config_read_file`: Returns the text of the file.
- `motech_config_path_valid`: Returns true for a relative path of at most 200 bytes with no "..", backslash, drive letter or control byte.

---

## Related

- Module: `core`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [console](console.md)
  - [cvar](cvar.md)
  - [fs](fs.md)
  - [text](text.md)
  - [input](../input/input.md)
- Used By:
  - [conformance](conformance.md)
  - [engine](engine.md)
