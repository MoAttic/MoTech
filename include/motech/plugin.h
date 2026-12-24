#ifndef MOTECH_PLUGIN_H
#define MOTECH_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"

/**
 * @module The versioned plugin ABI and the registry that holds one plugin per kind.
 */

/*
 * ABI version: a major change breaks the layout of a table, a minor change keeps every layout.
 * Minor 1 made the GameMod hook reseed mandatory. Boot refuses a GameMod without it, whatever
 * minor it was built for.
 */
#define MOTECH_ABI_MAJOR 2u
#define MOTECH_ABI_MINOR 1u
#define MOTECH_ABI_VERSION ((MOTECH_ABI_MAJOR << 16) | MOTECH_ABI_MINOR)
#define MOTECH_ABI_VERSION_MAJOR(v) ((uint32_t)(v) >> 16)
#define MOTECH_ABI_VERSION_MINOR(v) ((uint32_t)(v) & 0xffffu)

/**
 * The kinds of plugin the engine knows.
 * @behavior Names the slot a plugin fills in the registry.
 * @invariant MOTECH_PLUGIN_NONE is 0 and MOTECH_PLUGIN_KIND_COUNT is one past the last kind.
 */
typedef enum MoTechPluginKind {
    MOTECH_PLUGIN_NONE = 0,
    MOTECH_PLUGIN_PACK,
    MOTECH_PLUGIN_RENDERER,
    MOTECH_PLUGIN_UI,
    MOTECH_PLUGIN_INPUT,
    MOTECH_PLUGIN_AUDIO,
    MOTECH_PLUGIN_NET,
    MOTECH_PLUGIN_PHYSICS,
    MOTECH_PLUGIN_GAMEMOD,
    MOTECH_PLUGIN_KIND_COUNT
} MoTechPluginKind;

/**
 * Describes one plugin. `api` points to the kind specific function table
 * (MoTechPackApi, MoTechInputApi, MoTechPhysicsApi, MoTechGameModApi). Tables for
 * kinds without a defined layout yet are opaque to the registry.
 * @behavior Carries the kind, the ABI version it was built for, a stable name and its table.
 * @invariant The table outlives the registration of the plugin.
 */
typedef struct MoTechPluginInfo {
    uint32_t kind;
    uint32_t abi_version;
    const char *name;
    const void *api;
} MoTechPluginInfo;

/**
 * Tests ABI compatibility.
 * @behavior Returns true when a plugin built for `plugin` can run on a host built for `host`.
 * @invariant A different major version is never compatible.
 */
bool motech_abi_compatible(uint32_t host, uint32_t plugin);
/**
 * Names a plugin kind.
 * @behavior Returns the display name of the kind.
 * @invariant The result is a read only string.
 */
const char *motech_plugin_kind_name(uint32_t kind);

/**
 * The plugin registry.
 * @behavior Holds the registered plugins by kind.
 * @invariant It holds at most one plugin per kind.
 */
typedef struct MoTechPluginRegistry MoTechPluginRegistry;

/**
 * Creates an empty registry.
 * @behavior Returns a registry with no plugin, or nullptr on failure.
 * @invariant The caller destroys the registry exactly once.
 */
MoTechPluginRegistry *motech_plugin_registry_create(void);
/**
 * Destroys a registry.
 * @behavior Frees the registry. The plugins and their tables stay with their owners.
 * @invariant The registry never frees a plugin table.
 */
void motech_plugin_registry_destroy(MoTechPluginRegistry *registry);

/**
 * Registers a plugin.
 * @behavior Stores the plugin under its kind. Returns MOTECH_ERR_VERSION on incompatible ABI and
 * MOTECH_ERR_EXISTS when the kind is taken.
 * @invariant A refused call leaves the registry unchanged.
 */
int motech_plugin_register(MoTechPluginRegistry *registry, const MoTechPluginInfo *info);
/**
 * Removes the plugin of a kind.
 * @behavior Frees the slot of the kind.
 * @invariant Other kinds are not touched.
 */
int motech_plugin_unregister(MoTechPluginRegistry *registry, uint32_t kind);
/**
 * Finds the plugin of a kind.
 * @behavior Returns the registered info, or nullptr when the kind has no plugin.
 * @invariant The result stays valid until the kind is unregistered.
 */
const MoTechPluginInfo *motech_plugin_find(const MoTechPluginRegistry *registry, uint32_t kind);
/**
 * Counts plugins.
 * @behavior Returns the number of registered plugins.
 * @invariant The count never exceeds MOTECH_PLUGIN_KIND_COUNT.
 */
size_t motech_plugin_count(const MoTechPluginRegistry *registry);

#endif
