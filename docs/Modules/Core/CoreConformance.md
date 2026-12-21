<!-- cakeunbake:generated, do not edit by hand -->

# CoreConformance

Source: `src/core/conformance.c`

## record

```c
static void record(MoTechConformance *r, bool ok, const char *expr, int line);
```

No docblock yet.

## near_eq

```c
static bool near_eq(double a, double b, double eps);
```

No docblock yet.

## verdict

```c
static int verdict(const MoTechConformance *r);
```

No docblock yet.

## motech_conformance_init

```c
void motech_conformance_init(MoTechConformance *report, MoTechConformanceLogFn log, void *user);
```

No docblock yet.

## last_log

```c
static const char *last_log(MoTechConsole *con);
```

No docblock yet.

## key_event

```c
static MoTechInputEvent key_event(uint32_t code, float value);
```

No docblock yet.

## motech_conformance_console

```c
int motech_conformance_console(MoTechConformance *r, MoTechEngine *engine);
```

No docblock yet.

## motech_conformance_engine

```c
int motech_conformance_engine(MoTechConformance *r, MoTechEngine *engine);
```

No docblock yet.

## write_text

```c
static int write_text(const MoTechFs *fs, const char *root, const char *rel, const char *text);
```

No docblock yet.

## read_equals

```c
static bool read_equals(const MoTechVfs *vfs, const char *path, const char *expected);
```

No docblock yet.

## motech_conformance_pack

```c
int motech_conformance_pack(MoTechConformance *r, const MoTechFs *fs, const char *scratch_dir);
```

No docblock yet.

## motech_conformance_input

```c
int motech_conformance_input(MoTechConformance *r);
```

No docblock yet.

## rect_is

```c
static bool rect_is(MoTechRect a, float x, float y, float w, float h);
```

No docblock yet.

## motech_conformance_ui

```c
int motech_conformance_ui(MoTechConformance *r);
```

No docblock yet.

## motech_conformance_physics

```c
int motech_conformance_physics(MoTechConformance *r, const MoTechPhysicsApi *api);
```

No docblock yet.

## pixel_is

```c
static bool pixel_is(const uint8_t *buf, uint32_t x, uint32_t y, MoTechColor c, int tol);
```

No docblock yet.

## failed

```c
static int failed(int status);
```

No docblock yet.

## render_scene

```c
static int render_scene(const MoTechRendererApi *api, uint8_t *out);
```

No docblock yet.

## motech_conformance_render

```c
int motech_conformance_render(MoTechConformance *r, const MoTechRendererApi *api);
```

No docblock yet.

## struct SceneCase

```c
struct SceneCase
```

No docblock yet.

## scene_render

```c
static int scene_render(const MoTechSceneApi *api, const SceneCase *c, uint8_t *out);
```

No docblock yet.

## shade_at

```c
static int shade_at(const uint8_t *buf, uint32_t x, uint32_t y);
```

No docblock yet.

## motech_conformance_scene

```c
int motech_conformance_scene(MoTechConformance *r, const MoTechSceneApi *api);
```

No docblock yet.

## silent

```c
static bool silent(const int16_t *buf, size_t count);
```

No docblock yet.

## audible

```c
static bool audible(const MoTechAudioApi *api, size_t frames);
```

No docblock yet.

## set_cvar_value

```c
static void set_cvar_value(MoTechCvarRegistry *cvars, const char *name, const char *value);
```

No docblock yet.

## motech_conformance_audio

```c
int motech_conformance_audio(MoTechConformance *r, const MoTechAudioApi *api, MoTechCvarRegistry *cvars);
```

No docblock yet.

## count_lines_with

```c
static int count_lines_with(const char *text, const char *needle);
```

No docblock yet.

## motech_conformance_config

```c
int motech_conformance_config(MoTechConformance *r, MoTechEngine *engine);
```

No docblock yet.

## motech_conformance_run_all

```c
int motech_conformance_run_all(MoTechConformance *r, MoTechEngine *engine, const char *scratch_dir);
```

No docblock yet.
