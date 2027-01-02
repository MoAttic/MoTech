#ifndef MOTECH_PROFILER_H
#define MOTECH_PROFILER_H

#include <stddef.h>
#include <stdint.h>

#include "motech/plugin.h"
#include "motech/status.h"

/**
 * @module The profiler seam of debug and profile builds. Code marks zones, frames, arenas and
 * counters through the macros of this header. With MOTECH_PROFILE at 0 every macro is an empty
 * expression, evaluates no argument and leaves no symbol, string or branch in the build. A sample
 * MUST NOT reach a simulation.
 */

#if !defined(MOTECH_PROFILE)
#error "MOTECH_PROFILE is not set. Link motech_contracts, which sets it to 0 or 1."
#elif MOTECH_PROFILE != 0 && MOTECH_PROFILE != 1
#error "MOTECH_PROFILE is neither 0 nor 1."
#endif

/**
 * Who owns the time or the memory.
 * @behavior Names one owner in every zone, arena and allocation.
 * @invariant A new owner goes before MOTECH_PROFILE_TAG_COUNT.
 */
typedef enum MoTechProfileTag : uint32_t {
    MOTECH_PROFILE_TAG_NONE = 0,
    MOTECH_PROFILE_TAG_ENGINE,
    MOTECH_PROFILE_TAG_GAME,
    MOTECH_PROFILE_TAG_RENDER,
    MOTECH_PROFILE_TAG_GPU,
    MOTECH_PROFILE_TAG_PHYSICS,
    MOTECH_PROFILE_TAG_ANIMATION,
    MOTECH_PROFILE_TAG_AUDIO,
    MOTECH_PROFILE_TAG_NET,
    MOTECH_PROFILE_TAG_PACK,
    MOTECH_PROFILE_TAG_UI,
    MOTECH_PROFILE_TAG_SYNC, /* waits for another thread */
    MOTECH_PROFILE_TAG_COUNT
} MoTechProfileTag;

/**
 * What a device or a renderer did.
 * @behavior Names one running sum. Bytes and calls are separate counters.
 * @invariant Only the code that calls the driver counts, so no draw counts twice.
 */
typedef enum MoTechProfileCounter : uint32_t {
    MOTECH_PROFILE_DRAWS = 0,
    MOTECH_PROFILE_VERTICES,
    MOTECH_PROFILE_INDICES,
    MOTECH_PROFILE_PASSES,
    MOTECH_PROFILE_CLEARS,
    MOTECH_PROFILE_COPIES,
    MOTECH_PROFILE_READBACKS,
    MOTECH_PROFILE_PIPELINE_CHANGES,
    MOTECH_PROFILE_PIPELINE_CREATES,
    MOTECH_PROFILE_TEXTURE_BINDS,
    MOTECH_PROFILE_TARGET_BINDS,
    MOTECH_PROFILE_UNIFORM_BYTES,
    MOTECH_PROFILE_VERTEX_BYTES,
    MOTECH_PROFILE_TEXTURE_BYTES,
    MOTECH_PROFILE_SHADER_CREATES,
    MOTECH_PROFILE_COLD_COMPILES,
    MOTECH_PROFILE_WARM_COMPILES,
    MOTECH_PROFILE_COLD_COMPILE_NS,
    MOTECH_PROFILE_WARM_COMPILE_NS,
    MOTECH_PROFILE_COUNTER_COUNT
} MoTechProfileCounter;

/**
 * What a compile made, and where the code came from.
 * @behavior A compile makes a shader, or with PIPELINE a pipeline or a linked program. It is cold,
 * or with WARM a cache had the result.
 * @invariant WARM needs a proof, such as the creation feedback of Vulkan or a loaded binary. A
 * compile that only might have hit a cache of the driver is cold.
 */
typedef enum MoTechProfileCompile : uint32_t {
    MOTECH_PROFILE_SHADER = 0,
    MOTECH_PROFILE_PIPELINE = 1,
    MOTECH_PROFILE_WARM = 2
} MoTechProfileCompile;

/**
 * How a zone is measured.
 * @behavior CPU also reads the thread CPU clock, which costs a system call at both ends. WAIT marks
 * time that waits for the screen or for another thread and is taken out of the frame work.
 * @invariant A zone without a flag reads the wall clock only.
 */
typedef enum MoTechProfileFlag : uint32_t {
    MOTECH_PROFILE_WALL = 0,
    MOTECH_PROFILE_CPU = 1,
    MOTECH_PROFILE_WAIT = 2
} MoTechProfileFlag;

/**
 * One place in the code.
 * @behavior Holds the name, the file, the line, the owner and the flags.
 * @invariant It has static storage and never changes, so its address is its identity.
 */
typedef struct MoTechProfileSite {
    const char *name;
    const char *file;
    uint32_t line;
    uint32_t tag;   /* MoTechProfileTag */
    uint32_t flags; /* MoTechProfileFlag bits */
    uint32_t reserved;
} MoTechProfileSite;

/**
 * The profiler plugin contract. Every callback is mandatory.
 * @behavior zone_begin and zone_end nest on the calling thread. count adds to a counter. arena
 * reports the bytes in use and the size of one arena. gpu_time takes the GPU time of a finished
 * picture. frame_end closes the frame of the simulation thread. stack says that the calling thread
 * is about to run on another stack, where null is its own one. Zones then nest on that stack, and
 * the time away counts for no zone of the stack it left. now reads the wall clock of the profiler
 * in nanoseconds. send says that the calling thread hands the thing at an address to another
 * thread, and take that the calling thread got it. gpu_pass takes the time of one pass on the GPU
 * and its start on the clock of now, where 0 is a start that nobody knows.
 * @invariant No callback blocks or writes a file, and none returns a status. A failure is kept and
 * comes back from the close of the plugin. Every callback but frame_end is safe from any thread. A
 * stack other than the own one stays on one thread.
 */
typedef struct MoTechProfilerApi {
    MoTechTableHeader table;
    void *self;
    void (*zone_begin)(void *self, const MoTechProfileSite *site);
    void (*zone_end)(void *self, const MoTechProfileSite *site);
    void (*count)(void *self, uint32_t counter, uint64_t amount);
    void (*arena)(void *self, const MoTechProfileSite *site, uint64_t used, uint64_t capacity);
    void (*gpu_time)(void *self, uint64_t ns);
    void (*frame_end)(void *self);
    void (*stack)(void *self, const void *stack);
    uint64_t (*now)(void *self);
    void (*send)(void *self, const void *key);
    void (*take)(void *self, const MoTechProfileSite *site, const void *key);
    void (*gpu_pass)(void *self, const MoTechProfileSite *site, uint64_t start_ns, uint64_t ns);
} MoTechProfilerApi;

#if MOTECH_PROFILE

/**
 * Checks a profiler table.
 * @behavior Returns MOTECH_OK when the prefix and every callback are right.
 * @invariant Returns the refusals of motech_table_check and MOTECH_ERR_CONTRACT for a missing one.
 */
[[nodiscard]] int motech_profile_api_check(const MoTechProfilerApi *api);
/**
 * Binds the one profiler of the process.
 * @behavior Sends every mark of the process to the table.
 * @invariant Returns the refusals of motech_profile_api_check and MOTECH_ERR_EXISTS when a profiler
 * is bound. A refused call changes nothing.
 */
[[nodiscard]] int motech_profile_bind(const MoTechProfilerApi *api);
/**
 * Unbinds the profiler.
 * @behavior Drops the table. Later marks do nothing.
 * @invariant Returns MOTECH_ERR_NOT_FOUND when the table is not the bound one. A mark that another
 * thread has begun may still reach the table, so the table outlives that thread.
 */
[[nodiscard]] int motech_profile_unbind(const MoTechProfilerApi *api);

/**
 * Opens a zone.
 * @behavior Sends zone_begin to the bound profiler and does nothing without one.
 */
void motech_profile_zone_begin(const MoTechProfileSite *site);
/**
 * Closes a zone.
 * @behavior Sends zone_end to the bound profiler and does nothing without one.
 */
void motech_profile_zone_end(const MoTechProfileSite *site);
/**
 * Adds to a counter.
 * @behavior Sends count to the bound profiler and does nothing without one.
 */
void motech_profile_count(uint32_t counter, uint64_t amount);
/**
 * Reports how full an arena is.
 * @behavior Sends arena to the bound profiler and does nothing without one.
 */
void motech_profile_arena(const MoTechProfileSite *site, uint64_t used, uint64_t capacity);
/**
 * Reports the GPU time of a finished picture.
 * @behavior Sends gpu_time to the bound profiler and does nothing without one.
 */
void motech_profile_gpu_time(uint64_t ns);
/**
 * Closes a frame.
 * @behavior Sends frame_end to the bound profiler and does nothing without one.
 */
void motech_profile_frame_end(void);
/**
 * Tells that the calling thread moves to another stack.
 * @behavior Sends stack to the bound profiler and does nothing without one.
 */
void motech_profile_stack(const void *stack);
/**
 * Opens the zone of a compile.
 * @behavior Sends zone_begin to the bound profiler and returns its clock, or 0 without one.
 */
[[nodiscard]] uint64_t motech_profile_compile_begin(const MoTechProfileSite *site);
/**
 * Closes the zone of a compile and counts it.
 * @behavior Counts one shader or pipeline, one cold or warm compile and its time, then sends
 * zone_end. The bits are those of MoTechProfileCompile.
 * @invariant A compile that began without a profiler counts nothing.
 */
void motech_profile_compile_end(const MoTechProfileSite *site, uint64_t began_ns, uint32_t bits);
/**
 * Hands a thing to another thread.
 * @behavior Sends send to the bound profiler and does nothing without one.
 * @invariant Runs before the other thread can see the thing. A later send of the same key that
 * nobody took replaces the one before.
 */
void motech_profile_send(const void *key);
/**
 * Takes a thing from another thread.
 * @behavior Sends take to the bound profiler and does nothing without one.
 */
void motech_profile_take(const MoTechProfileSite *site, const void *key);
/**
 * Reports the time of one pass on the GPU.
 * @behavior Sends gpu_pass to the bound profiler and does nothing without one.
 */
void motech_profile_gpu_pass(const MoTechProfileSite *site, uint64_t start_ns, uint64_t ns);
/**
 * Reads the clock of the profiler.
 * @behavior Returns now of the bound profiler, or 0 without one.
 */
[[nodiscard]] uint64_t motech_profile_now(void);
/**
 * Counts the breaks of the GPU clock.
 * @behavior Adds one when the caller has seen a break, and returns the count. A time that began at
 * another count is void.
 * @invariant A driver tells a break once, to the first code that asks. So every timer of the
 * process counts here.
 */
uint32_t motech_profile_gpu_breaks(bool broke);

#define MOTECH_PROFILE_SITE(id, label, owner, bits)                                                \
    static const MoTechProfileSite id = {.name = (label),                                          \
                                         .file = __FILE__,                                         \
                                         .line = __LINE__,                                         \
                                         .tag = (owner),                                           \
                                         .flags = (bits),                                          \
                                         .reserved = 0}
/* Opens the zone `id`. The label is "Noun Verb". Nothing closes it by itself, so every path out of
 * the block MUST reach MOTECH_PROFILE_END. */
#define MOTECH_PROFILE_BEGIN(id, label, owner, bits)                                               \
    MOTECH_PROFILE_SITE(id, label, owner, bits);                                                   \
    motech_profile_zone_begin(&(id))
#define MOTECH_PROFILE_END(id) motech_profile_zone_end(&(id))
#define MOTECH_PROFILE_COUNT(counter, amount) motech_profile_count((counter), (uint64_t)(amount))
#define MOTECH_PROFILE_ARENA(label, owner, used, capacity)                                         \
    do {                                                                                           \
        MOTECH_PROFILE_SITE(motech_arena_site, label, owner, MOTECH_PROFILE_WALL);                 \
        motech_profile_arena(&motech_arena_site, (uint64_t)(used), (uint64_t)(capacity));          \
    } while (0)
#define MOTECH_PROFILE_GPU_TIME(ns) motech_profile_gpu_time(ns)
#define MOTECH_PROFILE_FRAME_END() motech_profile_frame_end()
#define MOTECH_PROFILE_STACK(stack) motech_profile_stack(stack)
/* Opens the zone `id` around a compile. Every path out MUST reach MOTECH_PROFILE_COMPILE_END. */
#define MOTECH_PROFILE_COMPILE_BEGIN(id, label, owner)                                             \
    MOTECH_PROFILE_SITE(id, label, owner, MOTECH_PROFILE_CPU);                                     \
    const uint64_t id##_began = motech_profile_compile_begin(&(id))
#define MOTECH_PROFILE_COMPILE_END(id, bits)                                                       \
    motech_profile_compile_end(&(id), id##_began, (uint32_t)(bits))
#define MOTECH_PROFILE_SEND(key) motech_profile_send(key)
#define MOTECH_PROFILE_TAKE(label, owner, key)                                                     \
    do {                                                                                           \
        MOTECH_PROFILE_SITE(motech_take_site, label, owner, MOTECH_PROFILE_WALL);                  \
        motech_profile_take(&motech_take_site, (key));                                             \
    } while (0)

#else

#define MOTECH_PROFILE_BEGIN(id, label, owner, bits) ((void)0)
#define MOTECH_PROFILE_END(id) ((void)0)
#define MOTECH_PROFILE_COUNT(counter, amount) ((void)0)
#define MOTECH_PROFILE_ARENA(label, owner, used, capacity) ((void)0)
#define MOTECH_PROFILE_GPU_TIME(ns) ((void)0)
#define MOTECH_PROFILE_FRAME_END() ((void)0)
#define MOTECH_PROFILE_STACK(stack) ((void)0)
#define MOTECH_PROFILE_COMPILE_BEGIN(id, label, owner) ((void)0)
#define MOTECH_PROFILE_COMPILE_END(id, bits) ((void)0)
#define MOTECH_PROFILE_SEND(key) ((void)0)
#define MOTECH_PROFILE_TAKE(label, owner, key) ((void)0)

#endif

#endif
