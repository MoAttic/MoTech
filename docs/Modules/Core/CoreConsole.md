<!-- cakeunbake:generated, do not edit by hand -->

# CoreConsole

Source: `src/core/console.c`

## struct Command

```c
struct Command
```

No docblock yet.

## struct MoTechConsole

```c
struct MoTechConsole
```

No docblock yet.

## find_command

```c
static Command *find_command(const MoTechConsole *c, const char *name);
```

No docblock yet.

## cmd_echo

```c
static void cmd_echo(MoTechConsole *con, void *user, int argc, const char *const *argv);
```

No docblock yet.

## cmd_set

```c
static void cmd_set(MoTechConsole *con, void *user, int argc, const char *const *argv);
```

No docblock yet.

## motech_console_create

```c
MoTechConsole *motech_console_create(MoTechCvarRegistry *cvars);
```

No docblock yet.

## motech_console_destroy

```c
void motech_console_destroy(MoTechConsole *c);
```

No docblock yet.

## ring_push

```c
static void ring_push(char **ring, size_t cap, size_t *head, size_t *count, const char *text);
```

No docblock yet.

## motech_console_log

```c
void motech_console_log(MoTechConsole *c, const char *text);
```

No docblock yet.

## motech_console_set_output

```c
void motech_console_set_output(MoTechConsole *c, MoTechConsoleOutputFn fn, void *user);
```

No docblock yet.

## motech_console_set_reader

```c
void motech_console_set_reader(MoTechConsole *c, MoTechConsoleReadFn fn, void *user);
```

No docblock yet.

## motech_console_print

```c
void motech_console_print(MoTechConsole *c, const char *text);
```

No docblock yet.

## motech_console_register

```c
int motech_console_register(MoTechConsole *c, const char *name, MoTechCmdFn fn, void *user, const char *help);
```

No docblock yet.

## motech_console_unregister

```c
int motech_console_unregister(MoTechConsole *c, const char *name);
```

No docblock yet.

## motech_console_has_command

```c
bool motech_console_has_command(const MoTechConsole *c, const char *name);
```

No docblock yet.

## motech_console_help

```c
const char *motech_console_help(const MoTechConsole *c, const char *name);
```

No docblock yet.

## motech_console_command_count

```c
size_t motech_console_command_count(const MoTechConsole *c);
```

No docblock yet.

## run_statement

```c
static int run_statement(MoTechConsole *c, int argc, char **argv);
```

No docblock yet.

## motech_console_exec

```c
int motech_console_exec(MoTechConsole *c, const char *line);
```

No docblock yet.

## list_cvar

```c
static void list_cvar(void *user, const MoTechCvar *cv);
```

No docblock yet.

## cmd_cvarlist

```c
static void cmd_cvarlist(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc, [[maybe_unused]] const char *const *argv);
```

No docblock yet.

## cmd_cmdlist

```c
static void cmd_cmdlist(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc, [[maybe_unused]] const char *const *argv);
```

No docblock yet.

## cmd_help

```c
static void cmd_help(MoTechConsole *con, void *user, int argc, const char *const *argv);
```

No docblock yet.

## cmd_get

```c
static void cmd_get(MoTechConsole *con, [[maybe_unused]] void *user, int argc, const char *const *argv);
```

No docblock yet.

## cmd_toggle

```c
static void cmd_toggle(MoTechConsole *con, [[maybe_unused]] void *user, int argc, const char *const *argv);
```

No docblock yet.

## cmd_exec

```c
static void cmd_exec(MoTechConsole *con, [[maybe_unused]] void *user, int argc, const char *const *argv);
```

No docblock yet.

## cmd_history

```c
static void cmd_history(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc, [[maybe_unused]] const char *const *argv);
```

No docblock yet.

## cmd_clear

```c
static void cmd_clear(MoTechConsole *con, [[maybe_unused]] void *user, [[maybe_unused]] int argc, [[maybe_unused]] const char *const *argv);
```

No docblock yet.

## register_builtins

```c
static int register_builtins(MoTechConsole *c);
```

No docblock yet.

## motech_console_is_complete

```c
bool motech_console_is_complete(const MoTechConsole *c);
```

No docblock yet.

## motech_console_log_count

```c
size_t motech_console_log_count(const MoTechConsole *c);
```

No docblock yet.

## motech_console_log_line

```c
const char *motech_console_log_line(const MoTechConsole *c, size_t index);
```

No docblock yet.

## motech_console_log_clear

```c
void motech_console_log_clear(MoTechConsole *c);
```

No docblock yet.

## motech_console_history_count

```c
size_t motech_console_history_count(const MoTechConsole *c);
```

No docblock yet.

## motech_console_history_line

```c
const char *motech_console_history_line(const MoTechConsole *c, size_t index);
```

No docblock yet.

## motech_console_is_open

```c
bool motech_console_is_open(const MoTechConsole *c);
```

No docblock yet.

## motech_console_set_open

```c
void motech_console_set_open(MoTechConsole *c, bool open);
```

No docblock yet.

## motech_console_toggle

```c
void motech_console_toggle(MoTechConsole *c);
```

No docblock yet.

## motech_console_set_toggle_source

```c
void motech_console_set_toggle_source(MoTechConsole *c, MoTechInputSource source);
```

No docblock yet.

## motech_console_handle_input

```c
bool motech_console_handle_input(MoTechConsole *c, const MoTechInputEvent *ev);
```

No docblock yet.

## motech_console_input_text

```c
void motech_console_input_text(MoTechConsole *c, const char *text);
```

No docblock yet.

## motech_console_input_backspace

```c
void motech_console_input_backspace(MoTechConsole *c);
```

No docblock yet.

## motech_console_input_line

```c
const char *motech_console_input_line(const MoTechConsole *c);
```

No docblock yet.

## motech_console_submit

```c
int motech_console_submit(MoTechConsole *c);
```

No docblock yet.
