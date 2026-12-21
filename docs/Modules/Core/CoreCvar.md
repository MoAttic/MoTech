<!-- cakeunbake:generated, do not edit by hand -->

# CoreCvar

Source: `src/core/cvar.c`

## struct Entry

```c
struct Entry
```

No docblock yet.

## struct MoTechCvarRegistry

```c
struct MoTechCvarRegistry
```

No docblock yet.

## parse_numbers

```c
static void parse_numbers(Entry *e);
```

No docblock yet.

## lookup

```c
static Entry *lookup(const MoTechCvarRegistry *r, const char *name);
```

No docblock yet.

## assign

```c
static int assign(Entry *e, const char *value);
```

No docblock yet.

## motech_cvar_name_valid

```c
bool motech_cvar_name_valid(const char *name);
```

No docblock yet.

## motech_cvar_registry_create

```c
MoTechCvarRegistry *motech_cvar_registry_create(void);
```

No docblock yet.

## motech_cvar_registry_destroy

```c
void motech_cvar_registry_destroy(MoTechCvarRegistry *r);
```

No docblock yet.

## motech_cvar_register

```c
const MoTechCvar *motech_cvar_register(MoTechCvarRegistry *r, const char *name, const char *def, uint32_t flags);
```

No docblock yet.

## motech_cvar_find

```c
const MoTechCvar *motech_cvar_find(const MoTechCvarRegistry *r, const char *name);
```

No docblock yet.

## motech_cvar_set_force

```c
int motech_cvar_set_force(MoTechCvarRegistry *r, const char *name, const char *value);
```

No docblock yet.

## motech_cvar_set

```c
int motech_cvar_set(MoTechCvarRegistry *r, const char *name, const char *value);
```

No docblock yet.

## motech_cvar_reset

```c
int motech_cvar_reset(MoTechCvarRegistry *r, const char *name);
```

No docblock yet.

## motech_cvar_clear_modified

```c
void motech_cvar_clear_modified(MoTechCvarRegistry *r, const char *name);
```

No docblock yet.

## motech_cvar_count

```c
size_t motech_cvar_count(const MoTechCvarRegistry *r);
```

No docblock yet.

## motech_cvar_each

```c
void motech_cvar_each(const MoTechCvarRegistry *r, MoTechCvarVisitFn fn, void *user);
```

No docblock yet.
