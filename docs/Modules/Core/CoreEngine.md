<!-- cakeunbake:generated, do not edit by hand -->

# CoreEngine

Source: `src/core/engine.c`

## struct MoTechEngine

```c
struct MoTechEngine
```

No docblock yet.

## system_clock

```c
static double system_clock(void *user);
```

No docblock yet.

## stderr_log

```c
static void stderr_log(void *user, int level, const char *message);
```

No docblock yet.

## self_of

```c
static MoTechEngine *self_of(const MoTechHost *host);
```

No docblock yet.

## host_log

```c
static void host_log(const MoTechHost *host, int level, const char *message);
```

No docblock yet.

## host_cvar_register

```c
static const MoTechCvar *host_cvar_register(const MoTechHost *host, const char *name, const char *def, uint32_t flags);
```

No docblock yet.

## host_cvar_set

```c
static int host_cvar_set(const MoTechHost *host, const char *name, const char *value);
```

No docblock yet.

## host_cmd_register

```c
static int host_cmd_register(const MoTechHost *host, const char *name, MoTechCmdFn fn, void *user, const char *help);
```

No docblock yet.

## host_cmd_exec

```c
static int host_cmd_exec(const MoTechHost *host, const char *line);
```

No docblock yet.

## host_clock

```c
static double host_clock(const MoTechHost *host);
```

No docblock yet.

## pack_api

```c
static const MoTechPackApi *pack_api(const MoTechHost *host);
```

No docblock yet.

## host_pack_exists

```c
static int host_pack_exists(const MoTechHost *host, const char *path);
```

No docblock yet.

## host_pack_read

```c
static int host_pack_read(const MoTechHost *host, const char *path, void **data, size_t *size);
```

No docblock yet.

## host_pack_free

```c
static void host_pack_free(const MoTechHost *host, void *data);
```

No docblock yet.

## host_query_plugin

```c
static const MoTechPluginInfo *host_query_plugin(const MoTechHost *host, uint32_t kind);
```

No docblock yet.

## console_to_log

```c
static void console_to_log(void *user, const char *text);
```

No docblock yet.

## console_read

```c
static int console_read(void *user, const char *path, char **text);
```

No docblock yet.

## motech_engine_create

```c
MoTechEngine *motech_engine_create(const MoTechEngineConfig *config);
```

No docblock yet.

## motech_engine_destroy

```c
void motech_engine_destroy(MoTechEngine *e);
```

No docblock yet.

## motech_engine_host

```c
const MoTechHost *motech_engine_host(const MoTechEngine *e);
```

No docblock yet.

## motech_engine_plugins

```c
MoTechPluginRegistry *motech_engine_plugins(MoTechEngine *e);
```

No docblock yet.

## motech_engine_cvars

```c
MoTechCvarRegistry *motech_engine_cvars(MoTechEngine *e);
```

No docblock yet.

## motech_engine_console

```c
MoTechConsole *motech_engine_console(MoTechEngine *e);
```

No docblock yet.

## motech_engine_config

```c
MoTechConfig *motech_engine_config(MoTechEngine *e);
```

No docblock yet.

## motech_engine_fs

```c
const MoTechFs *motech_engine_fs(const MoTechEngine *e);
```

No docblock yet.

## motech_engine_register_plugin

```c
int motech_engine_register_plugin(MoTechEngine *e, const MoTechPluginInfo *info);
```

No docblock yet.

## refuse

```c
static int refuse(MoTechEngine *e, int status, const char *what);
```

No docblock yet.

## host_complete

```c
static bool host_complete(const MoTechHost *h);
```

No docblock yet.

## motech_engine_boot

```c
int motech_engine_boot(MoTechEngine *e);
```

No docblock yet.

## motech_engine_contract_error

```c
const char *motech_engine_contract_error(const MoTechEngine *e);
```

No docblock yet.

## motech_engine_shutdown

```c
void motech_engine_shutdown(MoTechEngine *e);
```

No docblock yet.

## motech_engine_advance

```c
int motech_engine_advance(MoTechEngine *e, double dt);
```

No docblock yet.

## motech_engine_frame

```c
int motech_engine_frame(MoTechEngine *e);
```

No docblock yet.

## motech_engine_pump_input

```c
int motech_engine_pump_input(MoTechEngine *e);
```

No docblock yet.

## motech_engine_fixed_dt

```c
double motech_engine_fixed_dt(const MoTechEngine *e);
```

No docblock yet.

## motech_engine_alpha

```c
double motech_engine_alpha(const MoTechEngine *e);
```

No docblock yet.

## motech_engine_tick_count

```c
uint64_t motech_engine_tick_count(const MoTechEngine *e);
```

No docblock yet.
