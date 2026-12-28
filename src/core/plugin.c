#include "motech/plugin.h"

#include <stdlib.h>
#include <string.h>

/* Room for a plugin name with its ending NUL. */
constexpr size_t PLUGIN_NAME_BYTES = 48;

/** The registry's own copy of one registered plugin. */
typedef struct Slot {
    int used;
    MoTechPluginInfo info;
    char name[PLUGIN_NAME_BYTES];
} Slot;

/** One slot for each plugin kind. */
struct MoTechPluginRegistry {
    Slot slots[MOTECH_PLUGIN_KIND_COUNT];
};

/** The names of the status codes. Every code is negative, so its place is the code negated. */
static const char *const STATUS_NAMES[] = {
    [-MOTECH_OK] = "ok",
    [-MOTECH_ERR_INVALID] = "invalid",
    [-MOTECH_ERR_NOT_FOUND] = "not found",
    [-MOTECH_ERR_EXISTS] = "exists",
    [-MOTECH_ERR_NOMEM] = "out of memory",
    [-MOTECH_ERR_IO] = "io error",
    [-MOTECH_ERR_UNSUPPORTED] = "unsupported",
    [-MOTECH_ERR_VERSION] = "version mismatch",
    [-MOTECH_ERR_FORMAT] = "bad format",
    [-MOTECH_ERR_FULL] = "full",
    [-MOTECH_ERR_READONLY] = "read only",
    [-MOTECH_ERR_CONTRACT] = "contract violated",
    [-MOTECH_ERR_CONSOLE] = "console missing",
};
static_assert(sizeof(STATUS_NAMES) / sizeof(STATUS_NAMES[0]) == 1 - MOTECH_ERR_CONSOLE);

const char *motech_status_name(int status) {
    if (status > MOTECH_OK || status < MOTECH_ERR_CONSOLE) {
        return "unknown";
    }
    return STATUS_NAMES[-status];
}

bool motech_abi_compatible(uint32_t host, uint32_t plugin) {
    return MOTECH_ABI_VERSION_MAJOR(host) == MOTECH_ABI_VERSION_MAJOR(plugin) &&
           MOTECH_ABI_VERSION_MINOR(plugin) <= MOTECH_ABI_VERSION_MINOR(host);
}

int motech_table_check(const MoTechTableHeader *table, size_t required) {
    if (!table) {
        return MOTECH_ERR_INVALID;
    }
    if (!motech_abi_compatible(MOTECH_ABI_VERSION, table->abi_version)) {
        return MOTECH_ERR_VERSION;
    }
    return table->struct_size >= required ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

/* Bounds of a valid rate in whole ticks per second. */
constexpr uint64_t MIN_TICKS_PER_SECOND = 1;
constexpr uint64_t MAX_TICKS_PER_SECOND = 1000;

bool motech_tick_rate_valid(MoTechTickRate rate) {
    bool ticks_bad = rate.ticks == 0 || rate.ticks > MOTECH_TICK_RATE_MAX_TICKS;
    if (ticks_bad || rate.period_ns == 0 || rate.period_ns > MOTECH_TICK_RATE_MAX_PERIOD_NS) {
        return false;
    }
    uint64_t scaled = rate.ticks * MOTECH_NS_PER_SECOND;
    return scaled >= rate.period_ns * MIN_TICKS_PER_SECOND &&
           scaled <= rate.period_ns * MAX_TICKS_PER_SECOND;
}

bool motech_tick_rate_equal(MoTechTickRate a, MoTechTickRate b) {
    return motech_tick_rate_valid(a) && motech_tick_rate_valid(b) &&
           a.ticks * b.period_ns == b.ticks * a.period_ns;
}

/** Divides both integers by their greatest common divisor, so later products stay small. */
static MoTechTickRate reduced(MoTechTickRate rate) {
    if (rate.ticks == 0 || rate.period_ns == 0) {
        abort(); /* the header requires a valid rate, so fail in every build, not divide by zero */
    }
    uint64_t a = rate.ticks;
    uint64_t b = rate.period_ns;
    while (b != 0) {
        uint64_t rest = a % b;
        a = b;
        b = rest;
    }
    return (MoTechTickRate){rate.ticks / a, rate.period_ns / a};
}

uint64_t motech_tick_rate_time_ns(MoTechTickRate rate, uint64_t tick) {
    MoTechTickRate r = reduced(rate);
    uint64_t whole = tick / r.ticks;
    uint64_t part = ((tick % r.ticks) * r.period_ns + r.ticks - 1) / r.ticks;
    if (whole > (UINT64_MAX - part) / r.period_ns) {
        return UINT64_MAX; /* past the range of the clock, centuries after tick 0 */
    }
    return whole * r.period_ns + part;
}

uint64_t motech_tick_rate_tick_at(MoTechTickRate rate, uint64_t time_ns) {
    MoTechTickRate r = reduced(rate);
    uint64_t whole = time_ns / r.period_ns;
    uint64_t part = (time_ns % r.period_ns) * r.ticks / r.period_ns;
    return whole * r.ticks + part;
}

double motech_tick_rate_hz(MoTechTickRate rate) {
    return (double)rate.ticks * (double)MOTECH_NS_PER_SECOND / (double)rate.period_ns;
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
    case MOTECH_PLUGIN_ANIMATION:
        return "animation";
    case MOTECH_PLUGIN_GAMEMOD:
        return "gamemod";
    case MOTECH_PLUGIN_GPU:
        return "gpu";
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

/** Checks the size prefix first, then every member the registry reads. */
static int check_info(const MoTechPluginInfo *info, size_t name_bytes) {
    int rc = motech_table_check(&info->table, MOTECH_TABLE_BYTES_THROUGH(MoTechPluginInfo, api));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool refused = !info->name || !*info->name || !info->api;
    refused = refused || info->api_size == 0 || info->kind == MOTECH_PLUGIN_NONE;
    refused = refused || info->kind >= MOTECH_PLUGIN_KIND_COUNT || strlen(info->name) >= name_bytes;
    if (refused) {
        return MOTECH_ERR_INVALID;
    }
    return MOTECH_OK;
}

int motech_plugin_register(MoTechPluginRegistry *registry, const MoTechPluginInfo *info) {
    if (!registry || !info) {
        return MOTECH_ERR_INVALID;
    }
    int rc = check_info(info, sizeof(registry->slots[0].name));
    if (rc != MOTECH_OK) {
        return rc;
    }
    Slot *slot = &registry->slots[info->kind];
    if (slot->used) {
        return MOTECH_ERR_EXISTS;
    }
    slot->used = 1;
    slot->info = *info;
    /* the copy holds only the members this host knows, so its prefix must not promise more */
    slot->info.table.struct_size = (uint32_t)sizeof(slot->info);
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
    bool unknown = !registry || kind == MOTECH_PLUGIN_NONE || kind >= MOTECH_PLUGIN_KIND_COUNT;
    if (unknown || !registry->slots[kind].used) {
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
