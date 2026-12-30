#ifndef MOTECH_PLUGIN_H
#define MOTECH_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The versioned plugin ABI, the size prefix of every growable table, the exact tick rate
 * and the registry that holds one plugin per kind. A reader MUST check the prefix of a table before
 * any other member.
 */

/* ABI version: major breaks compatibility, minor only adds. */
#define MOTECH_ABI_MAJOR 12U
#define MOTECH_ABI_MINOR 0U
#define MOTECH_ABI_VERSION ((MOTECH_ABI_MAJOR << 16U) | MOTECH_ABI_MINOR)
#define MOTECH_ABI_VERSION_MAJOR(v) ((uint32_t)(v) >> 16U)
#define MOTECH_ABI_VERSION_MINOR(v) ((uint32_t)(v) & 0xffffU)

/**
 * The first member of every table and config record that may grow.
 * @behavior Tells a reader how many bytes the builder of the table knew and for which ABI.
 * @invariant struct_size is the sizeof of the whole table at the build of its owner. A minor
 * version only appends members, so a reader never touches a member at or past struct_size.
 */
typedef struct MoTechTableHeader {
    uint32_t struct_size;
    uint32_t abi_version;
} MoTechTableHeader;

/* Initializer of the `table` member of a table of this type. */
#define MOTECH_TABLE_HEADER(type) {(uint32_t)sizeof(type), MOTECH_ABI_VERSION}
/* Bytes of a table up to and including one member. */
#define MOTECH_TABLE_BYTES_THROUGH(type, member)                                                   \
    (offsetof(type, member) + sizeof(((const type *)0)->member))
/* True when the table behind the pointer carries a member that a later minor version appended. */
#define MOTECH_TABLE_HAS(pointer, type, member)                                                    \
    ((pointer)->table.struct_size >= MOTECH_TABLE_BYTES_THROUGH(type, member))

/**
 * Checks the size prefix of a table before any other member is read.
 * @behavior Returns MOTECH_OK when the table was built for a compatible ABI and holds at least
 * `required` bytes. The required size is the size of the table in ABI 6.0.
 * @invariant A null table returns MOTECH_ERR_INVALID, an incompatible ABI returns
 * MOTECH_ERR_VERSION and a short table returns MOTECH_ERR_CONTRACT. Nothing past the prefix is
 * read.
 */
[[nodiscard]] int motech_table_check(const MoTechTableHeader *table, size_t required);

/**
 * A simulation rate as two integers: `ticks` fixed steps in every `period_ns` nanoseconds.
 * @behavior Holds a rate such as 60000 ticks in 1001 seconds with no rounding.
 * @invariant A valid rate has ticks from 1 to MOTECH_TICK_RATE_MAX_TICKS, a period from 1 to
 * MOTECH_TICK_RATE_MAX_PERIOD_NS and a value from 1 to 1000 ticks per second.
 */
typedef struct MoTechTickRate {
    uint64_t ticks;
    uint64_t period_ns;
} MoTechTickRate;

#define MOTECH_NS_PER_SECOND 1000000000ull
#define MOTECH_TICK_RATE_MAX_TICKS 1000000ull
#define MOTECH_TICK_RATE_MAX_PERIOD_NS 10000000000000ull

/**
 * Tests a tick rate.
 * @behavior Returns true when both integers and the rate they give are in range.
 * @invariant The products of the other tick rate functions never overflow for a valid rate.
 */
[[nodiscard]] bool motech_tick_rate_valid(MoTechTickRate rate);
/**
 * Compares two tick rates by value.
 * @behavior Returns true when both rates are valid and give the same number of ticks per second. So
 * 60 in 1 second equals 120 in 2 seconds.
 * @invariant The comparison is exact and uses integers only.
 */
[[nodiscard]] bool motech_tick_rate_equal(MoTechTickRate a, MoTechTickRate b);
/**
 * The start time of a tick.
 * @behavior Returns the nanoseconds from tick 0 to the start of `tick`, rounded up.
 * @invariant The result comes from the tick number alone, so it never accumulates an error. The
 * rate must be valid. A time past the 64 bit range gives UINT64_MAX.
 */
[[nodiscard]] uint64_t motech_tick_rate_time_ns(MoTechTickRate rate, uint64_t tick);
/**
 * The tick that runs at a time.
 * @behavior Returns the last tick whose start time is at or before `time_ns`.
 * @invariant Applied to the start time of a tick it returns that tick. The rate must be valid.
 */
[[nodiscard]] uint64_t motech_tick_rate_tick_at(MoTechTickRate rate, uint64_t time_ns);
/**
 * The rate as a real number, for display and for frame math.
 * @behavior Returns the ticks per second.
 * @invariant No simulation, wire or handshake code compares the result. The rate must be valid.
 */
[[nodiscard]] double motech_tick_rate_hz(MoTechTickRate rate);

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
    MOTECH_PLUGIN_ANIMATION,
    MOTECH_PLUGIN_GAMEMOD,
    MOTECH_PLUGIN_GPU,
    MOTECH_PLUGIN_KIND_COUNT
} MoTechPluginKind;

/**
 * Describes one plugin. `api` points to the kind specific function table
 * (MoTechPackApi, MoTechInputApi, MoTechPhysicsApi, MoTechAnimationApi, MoTechGameModApi,
 * MoTechGpuApi). Tables for kinds without a defined layout yet are opaque to the registry. The size
 * of that table travels in `api_size`, so a table without a prefix of its own can still grow in a
 * minor version.
 * @behavior Carries the kind, the ABI version it was built for, a stable name and its table.
 * @invariant The table outlives the registration of the plugin. api_size is the sizeof of the
 * table at the build of the plugin and is never 0.
 */
typedef struct MoTechPluginInfo {
    MoTechTableHeader table;
    uint32_t kind;
    uint32_t api_size;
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
MOTECH_NULLABLE(MoTechPluginRegistry *) motech_plugin_registry_create(void);
/**
 * Destroys a registry.
 * @behavior Frees the registry. The plugins and their tables stay with their owners.
 * @invariant The registry never frees a plugin table.
 */
void motech_plugin_registry_destroy(MoTechPluginRegistry *registry);

/**
 * Registers a plugin.
 * @behavior Stores the plugin under its kind. Returns the refusals of motech_table_check for the
 * info, MOTECH_ERR_INVALID on an api_size of 0 and MOTECH_ERR_EXISTS when the kind is taken.
 * @invariant A refused call leaves the registry unchanged. MOTECH_ERR_INVALID also refuses a null
 * argument or api, a name that is null, empty or longer than 47 bytes and an unknown kind.
 */
int motech_plugin_register(MoTechPluginRegistry *registry, const MoTechPluginInfo *info);
/**
 * Removes the plugin of a kind.
 * @behavior Frees the slot of the kind.
 * @invariant Other kinds are not touched. A null registry or unknown kind returns
 * MOTECH_ERR_INVALID and an empty slot MOTECH_ERR_NOT_FOUND.
 */
int motech_plugin_unregister(MoTechPluginRegistry *registry, uint32_t kind);
/**
 * Finds the plugin of a kind.
 * @behavior Returns the registered info, or nullptr when the kind has no plugin.
 * @invariant The result stays valid until the kind is unregistered.
 */
MOTECH_NULLABLE(const MoTechPluginInfo *)
motech_plugin_find(const MoTechPluginRegistry *registry MOTECH_BORROWED, uint32_t kind);
/**
 * Counts plugins.
 * @behavior Returns the number of registered plugins.
 * @invariant The count never exceeds MOTECH_PLUGIN_KIND_COUNT.
 */
size_t motech_plugin_count(const MoTechPluginRegistry *registry);

#endif
