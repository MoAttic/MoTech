<!-- motech:generated, do not edit by hand -->
[Prev](fs.md) | [Up](../../Home.md) | [Next](../cursor/cursor.md)

# plugin

The versioned plugin ABI and the registry that holds one plugin per kind.

- Module: `contracts`
- Header: `include/motech/plugin.h`
- Source: `src/core/plugin.c`

## Types

- `MoTechPluginKind`: Names the slot a plugin fills in the registry.
- `MoTechPluginInfo`: Carries the kind, the ABI version it was built for, a stable name and its table.
- `MoTechPluginRegistry`: Holds the registered plugins by kind.

## Functions

- `motech_abi_compatible`: Returns true when a plugin built for `plugin` can run on a host built for `host`.
- `motech_plugin_kind_name`: Returns the display name of the kind.
- `motech_plugin_registry_create`: Returns a registry with no plugin, or nullptr on failure.
- `motech_plugin_registry_destroy`: Frees the registry. The plugins and their tables stay with their owners.
- `motech_plugin_register`: Stores the plugin under its kind. Returns MOTECH_ERR_VERSION on incompatible ABI and MOTECH_ERR_EXISTS when the kind is taken.
- `motech_plugin_unregister`: Frees the slot of the kind.
- `motech_plugin_find`: Returns the registered info, or nullptr when the kind has no plugin.
- `motech_plugin_count`: Returns the number of registered plugins.

---

## Related

- Module: `contracts`
- Uses: [status](../../include/motech/status.md)
- Used By: [engine](engine.md)
