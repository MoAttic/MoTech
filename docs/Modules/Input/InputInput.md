<!-- cakeunbake:generated, do not edit by hand -->

# InputInput

Source: `src/input/input.c`

## struct ActionBinding

```c
struct ActionBinding
```

No docblock yet.

## struct Action

```c
struct Action
```

No docblock yet.

## struct AxisBinding

```c
struct AxisBinding
```

No docblock yet.

## struct Axis

```c
struct Axis
```

No docblock yet.

## struct MoTechInputMap

```c
struct MoTechInputMap
```

No docblock yet.

## motech_input_create

```c
MoTechInputMap *motech_input_create(void);
```

No docblock yet.

## motech_input_destroy

```c
void motech_input_destroy(MoTechInputMap *map);
```

No docblock yet.

## name_ok

```c
static int name_ok(const char *name);
```

No docblock yet.

## motech_input_find_action

```c
int motech_input_find_action(const MoTechInputMap *map, const char *name);
```

No docblock yet.

## motech_input_find_axis

```c
int motech_input_find_axis(const MoTechInputMap *map, const char *name);
```

No docblock yet.

## motech_input_define_action

```c
int motech_input_define_action(MoTechInputMap *map, const char *name);
```

No docblock yet.

## motech_input_define_axis

```c
int motech_input_define_axis(MoTechInputMap *map, const char *name, int clamp_unit);
```

No docblock yet.

## action_get

```c
static const Action *action_get(const MoTechInputMap *map, int id);
```

No docblock yet.

## axis_get

```c
static const Axis *axis_get(const MoTechInputMap *map, int id);
```

No docblock yet.

## action_at

```c
static Action *action_at(MoTechInputMap *map, int id);
```

No docblock yet.

## axis_at

```c
static Axis *axis_at(MoTechInputMap *map, int id);
```

No docblock yet.

## source_ok

```c
static int source_ok(MoTechInputSource s);
```

No docblock yet.

## same_source

```c
static int same_source(MoTechInputSource a, MoTechInputSource b);
```

No docblock yet.

## motech_input_bind_action

```c
int motech_input_bind_action(MoTechInputMap *map, int id, MoTechInputSource source);
```

No docblock yet.

## motech_input_clear_action

```c
int motech_input_clear_action(MoTechInputMap *map, int id);
```

No docblock yet.

## motech_input_rebind_action

```c
int motech_input_rebind_action(MoTechInputMap *map, int id, MoTechInputSource source);
```

No docblock yet.

## motech_input_bind_axis

```c
int motech_input_bind_axis(MoTechInputMap *map, int id, MoTechInputSource source, float scale, float dead_zone);
```

No docblock yet.

## motech_input_clear_axis

```c
int motech_input_clear_axis(MoTechInputMap *map, int id);
```

No docblock yet.

## motech_input_rebind_axis

```c
int motech_input_rebind_axis(MoTechInputMap *map, int id, MoTechInputSource source, float scale, float dead_zone);
```

No docblock yet.

## motech_input_begin_frame

```c
void motech_input_begin_frame(MoTechInputMap *map);
```

No docblock yet.

## is_active

```c
static int is_active(float v);
```

No docblock yet.

## motech_input_handle_event

```c
void motech_input_handle_event(MoTechInputMap *map, const MoTechInputEvent *ev);
```

No docblock yet.

## motech_input_action_down

```c
bool motech_input_action_down(const MoTechInputMap *map, int id);
```

No docblock yet.

## motech_input_action_pressed

```c
bool motech_input_action_pressed(const MoTechInputMap *map, int id);
```

No docblock yet.

## motech_input_action_released

```c
bool motech_input_action_released(const MoTechInputMap *map, int id);
```

No docblock yet.

## motech_input_axis_value

```c
float motech_input_axis_value(const MoTechInputMap *map, int id);
```

No docblock yet.
