#include "motech/plugin.h"

#include <stdlib.h>
#include <string.h>

typedef struct Slot {
    int used;
    MoTechPluginInfo info;
    char name[48];
} Slot;

struct MoTechPluginRegistry {
    Slot slots[MOTECH_PLUGIN_KIND_COUNT];
};

const char *motech_status_name(int status) {
    switch (status) {
    case MOTECH_OK:
        return "ok";
    case MOTECH_ERR_INVALID:
        return "invalid";
    case MOTECH_ERR_NOT_FOUND:
        return "not found";
    case MOTECH_ERR_EXISTS:
        return "exists";
    case MOTECH_ERR_NOMEM:
        return "out of memory";
    case MOTECH_ERR_IO:
        return "io error";
    case MOTECH_ERR_UNSUPPORTED:
        return "unsupported";
    case MOTECH_ERR_VERSION:
        return "version mismatch";
    case MOTECH_ERR_FORMAT:
        return "bad format";
    case MOTECH_ERR_FULL:
        return "full";
    case MOTECH_ERR_READONLY:
        return "read only";
    case MOTECH_ERR_CONTRACT:
        return "contract violated";
    case MOTECH_ERR_CONSOLE:
        return "console missing";
    default:
        return "unknown";
    }
}

bool motech_abi_compatible(uint32_t host, uint32_t plugin) {
    return MOTECH_ABI_VERSION_MAJOR(host) == MOTECH_ABI_VERSION_MAJOR(plugin) &&
           MOTECH_ABI_VERSION_MINOR(plugin) <= MOTECH_ABI_VERSION_MINOR(host);
}

const char *motech_plugin_kind_name(uint32_t kind) {
    switch (kind) {
    case MOTECH_PLUGIN_PACK:
        return "pack";
    case MOTECH_PLUGIN_RENDERER:
        return "renderer";
    case MOTECH_PLUGIN_UI:
        return "ui";
    case MOTECH_PLUGIN_INPUT:
        return "input";
    case MOTECH_PLUGIN_AUDIO:
        return "audio";
    case MOTECH_PLUGIN_NET:
        return "net";
    case MOTECH_PLUGIN_PHYSICS:
        return "physics";
    case MOTECH_PLUGIN_GAMEMOD:
        return "gamemod";
    default:
        return "unknown";
    }
}

MoTechPluginRegistry *motech_plugin_registry_create(void) {
    return (MoTechPluginRegistry *)calloc(1, sizeof(MoTechPluginRegistry));
}

void motech_plugin_registry_destroy(MoTechPluginRegistry *registry) {
    free(registry);
}

int motech_plugin_register(MoTechPluginRegistry *registry, const MoTechPluginInfo *info) {
    if (!registry || !info || !info->name || !info->api || info->kind == MOTECH_PLUGIN_NONE ||
        info->kind >= MOTECH_PLUGIN_KIND_COUNT ||
        strlen(info->name) >= sizeof(registry->slots[0].name)) {
        return MOTECH_ERR_INVALID;
    }
    if (!motech_abi_compatible(MOTECH_ABI_VERSION, info->abi_version)) {
        return MOTECH_ERR_VERSION;
    }
    Slot *slot = &registry->slots[info->kind];
    if (slot->used) {
        return MOTECH_ERR_EXISTS;
    }
    slot->used = 1;
    slot->info = *info;
    memcpy(slot->name, info->name, strlen(info->name) + 1);
    slot->info.name = slot->name;
    return MOTECH_OK;
}

int motech_plugin_unregister(MoTechPluginRegistry *registry, uint32_t kind) {
    if (!registry || kind == MOTECH_PLUGIN_NONE || kind >= MOTECH_PLUGIN_KIND_COUNT) {
        return MOTECH_ERR_INVALID;
    }
    if (!registry->slots[kind].used) {
        return MOTECH_ERR_NOT_FOUND;
    }
    memset(&registry->slots[kind], 0, sizeof(Slot));
    return MOTECH_OK;
}

const MoTechPluginInfo *motech_plugin_find(const MoTechPluginRegistry *registry, uint32_t kind) {
    if (!registry || kind == MOTECH_PLUGIN_NONE || kind >= MOTECH_PLUGIN_KIND_COUNT ||
        !registry->slots[kind].used) {
        return nullptr;
    }
    return &registry->slots[kind].info;
}

size_t motech_plugin_count(const MoTechPluginRegistry *registry) {
    size_t n = 0;
    if (registry) {
        for (size_t i = 0; i < MOTECH_PLUGIN_KIND_COUNT; i++) {
            n += registry->slots[i].used ? 1u : 0u;
        }
    }
    return n;
}
