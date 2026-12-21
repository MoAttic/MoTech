#ifndef MOTECH_PLUGIN_H
#define MOTECH_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"

MOTECH_EXTERN_C_BEGIN

/* ABI version: major breaks compatibility, minor only adds. */
#define MOTECH_ABI_MAJOR 1u
#define MOTECH_ABI_MINOR 0u
#define MOTECH_ABI_VERSION ((MOTECH_ABI_MAJOR << 16) | MOTECH_ABI_MINOR)
#define MOTECH_ABI_VERSION_MAJOR(v) ((uint32_t)(v) >> 16)
#define MOTECH_ABI_VERSION_MINOR(v) ((uint32_t)(v) & 0xffffu)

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

/*
 * Describes one plugin. `api` points to the kind specific function table
 * (MoTechPackApi, MoTechInputApi, MoTechPhysicsApi, MoTechGameModApi). Tables for
 * kinds without a defined layout yet are opaque to the registry. The table must
 * outlive its registration.
 */
typedef struct MoTechPluginInfo {
    uint32_t kind;
    uint32_t abi_version;
    const char *name;
    const void *api;
} MoTechPluginInfo;

/* Nonzero when a plugin built for `plugin` can run on a host built for `host`. */
int motech_abi_compatible(uint32_t host, uint32_t plugin);
const char *motech_plugin_kind_name(uint32_t kind);

/* Holds at most one plugin per kind. */
typedef struct MoTechPluginRegistry MoTechPluginRegistry;

MoTechPluginRegistry *motech_plugin_registry_create(void);
void motech_plugin_registry_destroy(MoTechPluginRegistry *registry);

/* MOTECH_ERR_VERSION on incompatible ABI, MOTECH_ERR_EXISTS when the kind is taken. */
int motech_plugin_register(MoTechPluginRegistry *registry, const MoTechPluginInfo *info);
int motech_plugin_unregister(MoTechPluginRegistry *registry, uint32_t kind);
const MoTechPluginInfo *motech_plugin_find(const MoTechPluginRegistry *registry, uint32_t kind);
size_t motech_plugin_count(const MoTechPluginRegistry *registry);

MOTECH_EXTERN_C_END

#endif
