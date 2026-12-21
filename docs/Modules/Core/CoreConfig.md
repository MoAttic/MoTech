<!-- cakeunbake:generated, do not edit by hand -->

# CoreConfig

Source: `src/core/config.c`

## struct Bind

```c
struct Bind
```

No docblock yet.

## struct MoTechConfig

```c
struct MoTechConfig
```

No docblock yet.

## parse_index

```c
static bool parse_index(const char *s, uint32_t max, uint32_t *out);
```

No docblock yet.

## motech_config_key_parse

```c
int motech_config_key_parse(const char *name, MoTechInputSource *source);
```

No docblock yet.

## motech_config_key_format

```c
bool motech_config_key_format(MoTechInputSource s, char out[16]);
```

No docblock yet.

## motech_config_path_valid

```c
bool motech_config_path_valid(const char *path);
```

No docblock yet.

## command_valid

```c
static bool command_valid(const char *cmd);
```

No docblock yet.

## find_bind

```c
static Bind *find_bind(const MoTechConfig *c, MoTechInputSource s);
```

No docblock yet.

## motech_config_bind

```c
int motech_config_bind(MoTechConfig *c, const char *key, const char *command);
```

No docblock yet.

## motech_config_unbind

```c
int motech_config_unbind(MoTechConfig *c, const char *key);
```

No docblock yet.

## motech_config_unbind_all

```c
void motech_config_unbind_all(MoTechConfig *c);
```

No docblock yet.

## motech_config_binding

```c
const char *motech_config_binding(const MoTechConfig *c, const char *key);
```

No docblock yet.

## motech_config_bind_count

```c
size_t motech_config_bind_count(const MoTechConfig *c);
```

No docblock yet.

## motech_config_handle_input

```c
bool motech_config_handle_input(MoTechConfig *c, const MoTechInputEvent *event);
```

No docblock yet.

## struct Text

```c
struct Text
```

No docblock yet.

## text_add

```c
static void text_add(Text *t, const char *s);
```

No docblock yet.

## value_quotable

```c
static bool value_quotable(const char *v);
```

No docblock yet.

## render_cvar

```c
static void render_cvar(void *user, const MoTechCvar *cv);
```

No docblock yet.

## motech_config_render

```c
int motech_config_render(const MoTechConfig *c, char **text);
```

No docblock yet.

## join_path

```c
static int join_path(const MoTechConfig *c, const char *path, char *out, size_t cap);
```

No docblock yet.

## file_write

```c
static int file_write(void *user, const char *path, const char *text, size_t size);
```

No docblock yet.

## motech_config_set_fs

```c
void motech_config_set_fs(MoTechConfig *c, const MoTechFs *fs);
```

No docblock yet.

## motech_config_save

```c
int motech_config_save(MoTechConfig *c, const char *path);
```

No docblock yet.

## motech_config_load_text

```c
int motech_config_load_text(MoTechConfig *c, const char *text);
```

No docblock yet.

## motech_config_read_file

```c
int motech_config_read_file(const MoTechConfig *c, const char *path, char **text);
```

No docblock yet.

## cmd_writeconfig

```c
static void cmd_writeconfig(MoTechConsole *con, void *user, int argc, const char *const *argv);
```

No docblock yet.

## append_word

```c
static size_t append_word(char *buf, size_t cap, size_t n, bool space, const char *word);
```

No docblock yet.

## cmd_bind

```c
static void cmd_bind(MoTechConsole *con, void *user, int argc, const char *const *argv);
```

No docblock yet.

## cmd_unbind

```c
static void cmd_unbind(MoTechConsole *con, void *user, int argc, const char *const *argv);
```

No docblock yet.

## cmd_unbindall

```c
static void cmd_unbindall(MoTechConsole *con, void *user, [[maybe_unused]] int argc, [[maybe_unused]] const char *const *argv);
```

No docblock yet.

## cmd_seta

```c
static void cmd_seta(MoTechConsole *con, void *user, int argc, const char *const *argv);
```

No docblock yet.

## motech_config_is_complete

```c
bool motech_config_is_complete(const MoTechConsole *console);
```

No docblock yet.

## motech_config_set_writer

```c
void motech_config_set_writer(MoTechConfig *c, MoTechConfigWriteFn fn, void *user);
```

No docblock yet.

## motech_config_create

```c
MoTechConfig *motech_config_create(MoTechConsole *console, MoTechCvarRegistry *cvars, const char *dir);
```

No docblock yet.

## motech_config_destroy

```c
void motech_config_destroy(MoTechConfig *c);
```

No docblock yet.
