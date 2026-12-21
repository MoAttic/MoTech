<!-- cakeunbake:generated, do not edit by hand -->

# CorePlugin

Source: `src/core/plugin.c`

## struct Slot

```c
struct Slot
```

No docblock yet.

## struct MoTechPluginRegistry

```c
struct MoTechPluginRegistry
```

No docblock yet.

## motech_status_name

```c
const char *motech_status_name(int status);
```

No docblock yet.

## motech_abi_compatible

```c
bool motech_abi_compatible(uint32_t host, uint32_t plugin);
```

No docblock yet.

## motech_plugin_kind_name

```c
const char *motech_plugin_kind_name(uint32_t kind);
```

No docblock yet.

## motech_plugin_registry_create

```c
MoTechPluginRegistry *motech_plugin_registry_create(void);
```

No docblock yet.

## motech_plugin_registry_destroy

```c
void motech_plugin_registry_destroy(MoTechPluginRegistry *registry);
```

No docblock yet.

## motech_plugin_register

```c
int motech_plugin_register(MoTechPluginRegistry *registry, const MoTechPluginInfo *info);
```

No docblock yet.

## motech_plugin_unregister

```c
int motech_plugin_unregister(MoTechPluginRegistry *registry, uint32_t kind);
```

No docblock yet.

## motech_plugin_find

```c
const MoTechPluginInfo *motech_plugin_find(const MoTechPluginRegistry *registry, uint32_t kind);
```

No docblock yet.

## motech_plugin_count

```c
size_t motech_plugin_count(const MoTechPluginRegistry *registry);
```

No docblock yet.
