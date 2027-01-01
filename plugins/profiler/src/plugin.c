#include "internal.h"

#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <time.h>

constexpr uint64_t NS_PER_SECOND = 1000000000;

/** One open zone or function. */
typedef struct Open {
    const MoTechProfileSite *site; /* null for a function */
    const void *function;
    MpCall *call;             /* the row in the tree, the one of the outer call in a full tree */
    MpPlace place;            /* of a function */
    uint64_t start_ns;        /* by the clock */
    uint64_t wall_ns, cpu_ns; /* by the clocks of the stack, which stand still while it is away */
    uint64_t inner_ns, inner_zones_ns;
    uint64_t id;         /* 0 for a function until a span inside it names it */
    uint32_t outer_zone; /* one past the place of the zone around this one, 0 for none */
    bool has_cpu;        /* cpu_ns is the time of the finished zone */
} Open;

/** The open zones and functions of one stack, and the time that counts for none of them. */
typedef struct Stack {
    uint64_t skipped_wall_ns, skipped_cpu_ns;
    uint64_t left_wall_ns, left_cpu_ns;
    bool away;
    uint32_t thread; /* the last one that ran on it */
    uint32_t depth;
    uint32_t zone; /* one past the place of the innermost zone, 0 for none */
    uint32_t deeper;
    Open open[MP_DEPTH];
} Stack;

/** What one thread holds. It is static, so a late thread never touches freed memory. */
typedef struct Slot {
    _Atomic uint32_t used;
    _Atomic bool busy;
    bool fresh;
    Stack *own, *current;
    uint64_t wait_ns, overhead_ns;
    uint64_t free_locks;   /* over every thread that had the slot */
    uint64_t frame_cpu_ns; /* the CPU clock of the thread when its frame began */
} Slot;

/** The plugin of one run. The configuration is all that a caller could see. */
struct MoTechProfiler {
    MoTechProfilerConfig config;
};

static MoTechProfiler g_profiler;
static atomic_flag g_exists = ATOMIC_FLAG_INIT;
static _Atomic bool g_open;
static _Atomic uint32_t g_epoch;
static _Atomic int g_failure;
static _Atomic uint64_t g_lost;

static uint32_t g_threads;
static Slot g_slots[MOTECH_PROFILER_THREADS_MAX];
static Stack *g_stacks; /* one for each thread, then those that threads switch to */
static _Atomic(const void *) g_stack_keys[MP_STACKS];
static MpRing g_rings[MOTECH_PROFILER_THREADS_MAX];
static MpSiteTotals g_sites[MP_SITES];

static _Atomic uint64_t g_span_ids;
static _Atomic uint64_t g_counters[MOTECH_PROFILE_COUNTER_COUNT];
static _Atomic uint64_t g_gpu_ns, g_allocations, g_allocated_bytes;
static _Atomic uint64_t g_frame;
static uint64_t g_call_min_ns;
static MpFrame g_last; /* the totals at the end of the last frame, and its end as start_ns */

/*
 * What a thread keeps is one number under this key: the run and the slot, or EXCLUDED. It is never
 * thread_local. Android before API 29 takes the memory of a thread_local from malloc, and the audit
 * stands inside malloc, so the first allocation of a thread would call itself without end.
 */
static tss_t g_thread_key;
static once_flag g_thread_once = ONCE_FLAG_INIT;
static bool g_thread_ready;
/** The number of a thread whose work stays out of the run. The numbers of a run are larger. */
constexpr uintptr_t EXCLUDED = 1;
static_assert(MOTECH_PROFILER_THREADS_MAX > EXCLUDED, "no number of a run is EXCLUDED");

static uint64_t (*g_wall_clock)(void);
static uint64_t (*g_cpu_clock)(void);

/* Clocks. */

/** Reads a clock of the system in nanoseconds. */
static uint64_t read_clock(clockid_t clock) {
    struct timespec now;
    if (clock_gettime(clock, &now) != 0) {
        abort(); /* both clocks exist on every supported system */
    }
    return (uint64_t)now.tv_sec * NS_PER_SECOND + (uint64_t)now.tv_nsec;
}

uint64_t mp_now_ns(void) {
    return g_wall_clock ? g_wall_clock() : read_clock(CLOCK_MONOTONIC);
}

uint64_t mp_thread_cpu_ns(void) {
    return g_cpu_clock ? g_cpu_clock() : read_clock(CLOCK_THREAD_CPUTIME_ID);
}

void mp_set_clocks(uint64_t (*wall)(void), uint64_t (*cpu)(void)) {
    g_wall_clock = wall;
    g_cpu_clock = cpu;
}

/* Failures and totals. */

bool mp_running(void) {
    return atomic_load_explicit(&g_open, memory_order_acquire);
}

uint32_t mp_epoch(void) {
    return atomic_load(&g_epoch);
}

void mp_fail(int status) {
    int none = MOTECH_OK;
    (void)atomic_compare_exchange_strong(&g_failure, &none, status);
}

void mp_lose(void) {
    atomic_fetch_add_explicit(&g_lost, 1, memory_order_relaxed);
    mp_fail(MOTECH_ERR_FULL);
}

uint64_t mp_lost(void) {
    return atomic_load(&g_lost);
}

MpSiteTotals *mp_sites(void) {
    return g_sites;
}

uint64_t mp_counter(uint32_t counter) {
    return atomic_load(&g_counters[counter]);
}

uint64_t mp_frame_count(void) {
    return atomic_load(&g_frame);
}

/** Adds to a total that threads share. */
static void add(_Atomic uint64_t *total, uint64_t amount) {
    atomic_fetch_add_explicit(total, amount, memory_order_relaxed);
}

void mp_raise_to(_Atomic uint64_t *total, uint64_t value) {
    uint64_t seen = atomic_load_explicit(total, memory_order_relaxed);
    while (seen < value && !atomic_compare_exchange_weak_explicit(
                               total, &seen, value, memory_order_relaxed, memory_order_relaxed)) {
    }
}

/** The row of a site, which its address picks. */
static MpSiteTotals *site_row(const MoTechProfileSite *site) {
    uint32_t at = (uint32_t)((uintptr_t)site / alignof(MoTechProfileSite)) % MP_SITES;
    for (uint32_t tried = 0; tried < MP_SITES; tried++, at = (at + 1) % MP_SITES) {
        const MoTechProfileSite *found = nullptr;
        if (atomic_compare_exchange_strong(&g_sites[at].site, &found, site) || found == site) {
            return &g_sites[at];
        }
    }
    mp_lose();
    return nullptr;
}

/* Threads. */

/** The number that the calling thread keeps, 0 for none. */
static uintptr_t kept_number(void) {
    const void *number = tss_get(g_thread_key);
    return (uintptr_t)number;
}

/** The slot of the calling thread, between mp_enter and mp_leave. */
static Slot *this_slot(void) {
    return &g_slots[kept_number() % MOTECH_PROFILER_THREADS_MAX];
}

/** Gives the slot of a thread back when the thread ends. */
static void leave_slot(void *number) {
    const uintptr_t kept = (uintptr_t)number;
    if (kept != EXCLUDED && kept / MOTECH_PROFILER_THREADS_MAX == atomic_load(&g_epoch)) {
        atomic_store(&g_slots[kept % MOTECH_PROFILER_THREADS_MAX].used, 0);
    }
}

/** Makes the key whose destructor runs at the end of a thread. */
static void make_thread_key(void) {
    g_thread_ready = tss_create(&g_thread_key, leave_slot) == thrd_success;
}

/** Keeps a number for the calling thread. */
static bool keep_number(uintptr_t number) {
    return tss_set(g_thread_key, (void *)number) == thrd_success;
}

/** Takes a free slot for the calling thread. */
static bool claim_slot(uint32_t epoch) {
    for (uint32_t i = 0; i < g_threads; i++) {
        uint32_t nobody = 0;
        if (atomic_compare_exchange_strong(&g_slots[i].used, &nobody, 1)) {
            if (keep_number((uintptr_t)epoch * MOTECH_PROFILER_THREADS_MAX + i)) {
                g_slots[i].fresh = true;
                return true;
            }
            atomic_store(&g_slots[i].used, 0);
            break;
        }
    }
    mp_lose();
    return false;
}

/** Forgets what an earlier thread left in a slot. */
static void reset_slot(Slot *slot) {
    Stack *own = &g_stacks[slot - g_slots];
    own->skipped_wall_ns = 0;
    own->skipped_cpu_ns = 0;
    own->away = false;
    own->depth = 0;
    own->zone = 0;
    own->deeper = 0;
    own->thread = (uint32_t)(slot - g_slots);
    slot->own = own;
    slot->current = own;
    slot->wait_ns = 0;
    slot->overhead_ns = 0;
    slot->frame_cpu_ns = mp_thread_cpu_ns();
    slot->fresh = false;
}

bool mp_enter(void) {
    if (!atomic_load_explicit(&g_open, memory_order_acquire)) { /* the key may not exist yet */
        return false;
    }
    const uint32_t epoch = atomic_load(&g_epoch);
    const uintptr_t kept = kept_number();
    if (kept == EXCLUDED) {
        return false;
    }
    const bool stale = kept / MOTECH_PROFILER_THREADS_MAX != epoch;
    if (stale && !claim_slot(epoch)) {
        return false;
    }
    Slot *slot = this_slot();
    if (atomic_load_explicit(&slot->busy, memory_order_relaxed)) { /* the plugin calls itself */
        return false;
    }
    /* The close clears g_open and then waits for busy, so one of the two sees the other. */
    atomic_store(&slot->busy, true);
    if (!atomic_load(&g_open) || atomic_load(&g_epoch) != epoch) {
        mp_leave();
        return false;
    }
    if (slot->fresh) {
        reset_slot(slot);
    }
    return true;
}

void mp_leave(void) {
    atomic_store_explicit(&this_slot()->busy, false, memory_order_release);
}

void mp_exclude_thread(void) {
    call_once(&g_thread_once, make_thread_key);
    if (!g_thread_ready || !keep_number(EXCLUDED)) {
        mp_fail(MOTECH_ERR_NOMEM);
    }
}

/** The number of the calling thread in this run. */
static uint32_t thread_number(void) {
    return (uint32_t)(this_slot() - g_slots);
}

/* Zones and functions. */

/**
 * Takes the work of the plugin since `begun` out of every open zone and function. The CPU time
 * keeps it, since the host may stop the thread in between and the wall clock then tells too much.
 */
static void finish(Stack *stack, uint64_t begun) {
    uint64_t spent = mp_now_ns() - begun;
    stack->skipped_wall_ns += spent;
    this_slot()->overhead_ns += spent;
}

/** The span number of an open call. A function takes one when something first asks for it. */
static uint64_t id_of(Open *open) {
    if (open->id == 0) {
        open->id = atomic_fetch_add_explicit(&g_span_ids, 1, memory_order_relaxed) + 1;
    }
    return open->id;
}

/** The row of the innermost call among the outermost ones of a stack, or the root for none. */
static MpCall *row_at(const Stack *stack, uint32_t depth) {
    return depth > 0 ? stack->open[depth - 1].call : mp_call_root(stack->thread);
}

/** Opens a zone or a function, or null when the stack is full. */
static Open *push(Stack *stack, const void *what, bool zone, uint64_t now) {
    if (stack->depth == MP_DEPTH) {
        stack->deeper++;
        mp_lose();
        return nullptr;
    }
    MpCall *outer = row_at(stack, stack->depth);
    Open *open = &stack->open[stack->depth++];
    *open = (Open){.call = mp_call_below(stack->thread, outer, what, zone),
                   .start_ns = now,
                   .wall_ns = now - stack->skipped_wall_ns,
                   .outer_zone = stack->zone};
    if (zone) {
        open->site = (const MoTechProfileSite *)what;
    } else {
        open->function = what;
    }
    return open;
}

/** Waits until the writer made room in a ring, when the run has ended and nothing else waits. */
static void await_room(const MpRing *ring, uint64_t head) {
    while (!atomic_load(&g_open) &&
           head - atomic_load_explicit(&ring->tail, memory_order_acquire) == ring->capacity) {
        thrd_yield();
    }
}

/** Puts a finished zone or function into the ring of its thread. */
static void push_span(const MpSpan *span) {
    MpRing *ring = &g_rings[span->thread];
    uint64_t head = atomic_load_explicit(&ring->head, memory_order_relaxed);
    await_room(ring, head);
    if (head - atomic_load_explicit(&ring->tail, memory_order_acquire) == ring->capacity) {
        mp_lose();
        return;
    }
    ring->spans[head % ring->capacity] = *span;
    atomic_store_explicit(&ring->head, head + 1, memory_order_release);
}

/** The owner of the innermost zone of a stack. */
static uint32_t stack_tag(const Stack *stack) {
    const uint32_t tag = stack->zone != 0 ? stack->open[stack->zone - 1].site->tag : 0;
    return tag < MOTECH_PROFILE_TAG_COUNT ? tag : MOTECH_PROFILE_TAG_NONE;
}

/** The track of a stack in the trace. One that a thread switches to has a track of its own. */
static uint32_t track_of(const Stack *stack) {
    const uint32_t place = (uint32_t)(stack - g_stacks);
    return place < g_threads ? stack->thread : place;
}

/** Writes the span of the innermost call, unless it is a short function that no span names. */
static void write_closed(Stack *stack, uint64_t now, uint64_t wall_ns) {
    Open *open = &stack->open[stack->depth - 1];
    if (!open->site && open->id == 0 && wall_ns < g_call_min_ns) {
        return;
    }
    const void *site = open->site;
    const void *what = site ? site : open->function;
    const MpSpanKind kind = site ? MP_ZONE : MP_FUNCTION;
    MpSpan span = {.what = what,
                   .frame = mp_frame_count(),
                   .id = id_of(open),
                   .start_ns = open->start_ns,
                   .end_ns = now,
                   .wall_ns = wall_ns,
                   .cpu_ns = open->has_cpu ? open->cpu_ns : 0,
                   .thread = stack->thread,
                   .track = track_of(stack),
                   .tag = stack_tag(stack),
                   .kind = kind,
                   .has_cpu = open->has_cpu};
    if (stack->depth > 1) {
        span.parent = id_of(&stack->open[stack->depth - 2]);
    }
    push_span(&span);
}

/** Books a closed call to its row. */
static void book_call(MpCallTotals *total, uint64_t wall_ns, uint64_t self_ns) {
    total->calls++;
    total->wall_ns += wall_ns;
    total->self_ns += self_ns;
    total->max_ns = wall_ns > total->max_ns ? wall_ns : total->max_ns;
}

/** Closes the innermost call and gives its wall time. */
static uint64_t pop(Stack *stack, uint64_t now) {
    const Open *open = &stack->open[stack->depth - 1];
    const uint64_t wall_ns = now - stack->skipped_wall_ns - open->wall_ns;
    write_closed(stack, now, wall_ns);
    uint64_t outside_ns = wall_ns;
    if (open->call == row_at(stack, stack->depth - 1)) {
        outside_ns = open->inner_ns; /* it had no room, so its own time is that of the outer one */
    } else {
        book_call(&open->call->total, wall_ns, wall_ns - open->inner_ns);
    }
    if (stack->depth > 1) {
        stack->open[stack->depth - 2].inner_ns += outside_ns;
    }
    if (open->site) {
        stack->zone = open->outer_zone;
    }
    stack->depth--;
    return wall_ns;
}

/** Closes everything above a place. An exception left it without an end of its own. */
static void pop_to(Stack *stack, uint32_t depth, uint64_t now) {
    while (stack->depth > depth) {
        (void)pop(stack, now);
    }
}

/** Adds a finished zone to the totals of its site. */
static void book_zone(const Open *zone, uint64_t wall_ns) {
    MpSiteTotals *row = site_row(zone->site);
    if (!row) {
        return;
    }
    uint32_t bucket = 0;
    while (bucket < MP_BUCKETS && wall_ns > MP_FIRST_BOUND_NS << bucket) {
        bucket++;
    }
    add(&row->count, 1);
    add(&row->wall_ns, wall_ns);
    add(&row->self_ns, wall_ns - zone->inner_zones_ns);
    add(&row->cpu_ns, zone->has_cpu ? zone->cpu_ns : 0);
    add(&row->buckets[bucket], 1);
    mp_raise_to(&row->max_ns, wall_ns);
}

/** True when a zone around the innermost one already waits. */
static bool waits_outside(const Stack *stack) {
    for (uint32_t zone = stack->zone; zone != 0; zone = stack->open[zone - 1].outer_zone) {
        if (stack->open[zone - 1].site->flags & MOTECH_PROFILE_WAIT) {
            return true;
        }
    }
    return false;
}

/** True for a site with the texts that the close writes. */
static bool site_named(const MoTechProfileSite *site) {
    return site && site->name && site->file;
}

/** Opens a zone on the stack of the calling thread. */
static void on_zone_begin([[maybe_unused]] void *self, const MoTechProfileSite *site) {
    if (!site_named(site) || !mp_enter()) {
        return;
    }
    uint64_t now = mp_now_ns();
    Stack *stack = this_slot()->current;
    Open *open = push(stack, site, true, now);
    if (open) {
        (void)id_of(open); /* zones are numbered in the order they open */
        stack->zone = stack->depth;
        if (site->flags & MOTECH_PROFILE_CPU) {
            open->cpu_ns = mp_thread_cpu_ns() - stack->skipped_cpu_ns;
        }
    }
    finish(stack, now);
    mp_leave();
}

/** Closes the zone at a place, one past its index, and all inside it. */
static void close_zone(Stack *stack, uint32_t zone, uint64_t now) {
    pop_to(stack, zone, now);
    Open *open = &stack->open[zone - 1];
    if (open->site->flags & MOTECH_PROFILE_CPU) {
        open->cpu_ns = mp_thread_cpu_ns() - stack->skipped_cpu_ns - open->cpu_ns;
        open->has_cpu = true;
    }
    const Open closed = *open;
    const uint64_t wall_ns = pop(stack, now);
    if (stack->zone != 0) {
        stack->open[stack->zone - 1].inner_zones_ns += wall_ns;
    }
    if ((closed.site->flags & MOTECH_PROFILE_WAIT) && !waits_outside(stack)) {
        this_slot()->wait_ns += wall_ns;
    }
    book_zone(&closed, wall_ns);
}

/** Closes the zone of a site and books its time. */
static void on_zone_end([[maybe_unused]] void *self, const MoTechProfileSite *site) {
    if (!site_named(site) || !mp_enter()) {
        return;
    }
    uint64_t now = mp_now_ns();
    Stack *stack = this_slot()->current;
    if (stack->deeper > 0) {
        stack->deeper--;
    } else {
        uint32_t zone = stack->zone;
        while (zone != 0 && stack->open[zone - 1].site != site) {
            zone = stack->open[zone - 1].outer_zone;
        }
        if (zone != 0) { /* a zone from before the run has no beginning here */
            close_zone(stack, zone, now);
        }
    }
    finish(stack, now);
    mp_leave();
}

/**
 * True when an open function is around a new one. Its frame is then the one around the new frame.
 * GCC also times a function inside its caller, where both have one frame and one return address.
 */
static bool is_around(const MpPlace *open, const MpPlace *place) {
#if !defined(__clang__)
    if (open->frame == place->frame && open->caller == place->caller) {
        return true; /* from Clang it would be an ended call of the same line */
    }
#endif
    return open->frame == place->outer_frame;
}

/**
 * Closes the functions that an exception or a long jump left before a new one begins. They are the
 * ones above the function around it. Code that is not timed may stand between, and then only a
 * function whose frame lies below the new one has surely ended, since a stack grows down.
 */
static void pop_left(Stack *stack, const MpPlace *place, uint64_t now) {
    uint32_t inside = stack->depth; /* the lowest function above the one around the new one */
    uint32_t below = stack->depth;  /* the lowest function whose frame lies below */
    bool around = false;
    for (uint32_t at = stack->depth; at > 0 && !around; at--) {
        const Open *open = &stack->open[at - 1];
        if (open->site) {
            continue; /* a zone has no frame, so the function around it decides */
        }
        around = is_around(&open->place, place);
        if (!around) {
            inside = at - 1;
            below = open->place.frame <= place->frame ? at - 1 : below;
        }
    }
    pop_to(stack, around ? inside : below, now);
}

void mp_function_begin(const void *function, MpPlace place) {
    if (!mp_enter()) {
        return;
    }
    uint64_t now = mp_now_ns();
    Stack *stack = this_slot()->current;
    pop_left(stack, &place, now);
    Open *open = push(stack, function, false, now);
    if (open) {
        open->place = place;
    }
    finish(stack, now);
    mp_leave();
}

void mp_function_end(const void *function) {
    if (!mp_enter()) {
        return;
    }
    uint64_t now = mp_now_ns();
    Stack *stack = this_slot()->current;
    if (stack->deeper > 0) {
        stack->deeper--;
    } else {
        uint32_t depth = stack->depth;
        while (depth > 0 && stack->open[depth - 1].function != function) {
            depth--;
        }
        if (depth > 0) { /* a function that began before the run has no beginning here */
            pop_to(stack, depth - 1, now);
        }
    }
    finish(stack, now);
    mp_leave();
}

/** Books the functions and zones that still run at the end, such as the loop of a thread. */
static void close_running(void) {
    uint64_t now = mp_now_ns();
    for (uint32_t i = 0; i < g_threads + MP_STACKS; i++) {
        Stack *stack = &g_stacks[i];
        pop_to(stack, 0, stack->away ? stack->left_wall_ns : now);
    }
}

/* Stacks. */

/** The stack of a key, taken from the free ones the first time, or null. */
static Stack *stack_of(const void *key) {
    for (uint32_t i = 0; i < MP_STACKS; i++) {
        const void *found = nullptr;
        if (atomic_compare_exchange_strong(&g_stack_keys[i], &found, key) || found == key) {
            return &g_stacks[g_threads + i];
        }
    }
    mp_lose();
    return nullptr;
}

/** Switches the calling thread to the stack of a key, or back to its own for null. */
static void on_stack([[maybe_unused]] void *self, const void *key) {
    if (!mp_enter()) {
        return;
    }
    uint64_t now = mp_now_ns();
    Slot *slot = this_slot();
    Stack *from = slot->current;
    Stack *to = key ? stack_of(key) : slot->own;
    if (to && to != from) {
        uint64_t cpu = mp_thread_cpu_ns();
        from->left_wall_ns = now;
        from->left_cpu_ns = cpu;
        from->away = true;
        if (to->away) {
            to->skipped_wall_ns += now - to->left_wall_ns;
            to->skipped_cpu_ns += cpu - to->left_cpu_ns;
            to->away = false;
        }
        to->thread = thread_number();
        slot->current = to;
    }
    finish(slot->current, now);
    mp_leave();
}

/* Other threads. */

void mp_count_lock(void) {
    if (mp_enter()) {
        this_slot()->free_locks++;
        mp_leave();
    }
}

uint64_t mp_free_locks(void) {
    uint64_t total = 0;
    for (uint32_t i = 0; i < g_threads; i++) {
        total += g_slots[i].free_locks;
    }
    return total;
}

/* A stamp is the time with the number of the thread in its last digit, so one atomic holds both. */

uint64_t mp_stamp(void) {
    if (!mp_enter()) {
        return 0;
    }
    const uint64_t stamp = mp_now_ns() * MOTECH_PROFILER_THREADS_MAX + thread_number();
    mp_leave();
    return stamp;
}

uint64_t mp_stamp_ns(uint64_t stamp) {
    return stamp / MOTECH_PROFILER_THREADS_MAX;
}

uint64_t mp_handoff(const MoTechProfileSite *site, uint64_t stamp) {
    if (!mp_enter()) {
        return 0;
    }
    const uint64_t now = mp_now_ns();
    const uint64_t sent = mp_stamp_ns(stamp);
    const uint64_t ns = now > sent ? now - sent : 0;
    Stack *stack = this_slot()->current;
    MpSpan span = {.what = site,
                   .frame = mp_frame_count(),
                   .id = atomic_fetch_add_explicit(&g_span_ids, 1, memory_order_relaxed) + 1,
                   .start_ns = sent,
                   .end_ns = now,
                   .wall_ns = ns,
                   .thread = thread_number(),
                   .track = track_of(stack),
                   .tag = site->tag,
                   .from = (uint32_t)(stamp % MOTECH_PROFILER_THREADS_MAX),
                   .kind = MP_HANDOFF};
    if (stack->depth > 0) {
        span.parent = id_of(&stack->open[stack->depth - 1]);
    }
    push_span(&span);
    finish(stack, now);
    mp_leave();
    return ns;
}

/** Reads the clock for the marks that time themselves. */
static uint64_t on_now([[maybe_unused]] void *self) {
    return mp_now_ns();
}

/** Leaves a stamp for the thread that takes the key. */
static void on_send([[maybe_unused]] void *self, const void *key) {
    const uint64_t stamp = key ? mp_stamp() : 0;
    MpLock *row = stamp != 0 ? mp_lock_row(key, true) : nullptr;
    if (row) {
        atomic_store(&row->sent, stamp);
    }
}

/** Ends a handoff at the thread that got it. A key that nobody sent counts nothing. */
static void on_take([[maybe_unused]] void *self, const MoTechProfileSite *site, const void *key) {
    const bool heard = site_named(site) && key && mp_running();
    MpLock *row = heard ? mp_lock_row(key, false) : nullptr;
    const uint64_t stamp = row ? atomic_exchange(&row->sent, 0) : 0;
    if (stamp != 0) {
        atomic_store_explicit(&row->site, site, memory_order_relaxed);
        mp_book_handoff(row, site, stamp);
    }
}

/* Sums. */

/** Adds to one of the counters. */
static void on_count([[maybe_unused]] void *self, uint32_t counter, uint64_t amount) {
    if (counter < MOTECH_PROFILE_COUNTER_COUNT && mp_enter()) {
        add(&g_counters[counter], amount);
        mp_leave();
    }
}

/** Books how full an arena is. */
static void on_arena([[maybe_unused]] void *self, const MoTechProfileSite *site, uint64_t used,
                     uint64_t capacity) {
    if (!site_named(site) || !mp_enter()) {
        return;
    }
    MpSiteTotals *row = site_row(site);
    if (row) {
        add(&row->reports, 1);
        atomic_store_explicit(&row->used, used, memory_order_relaxed);
        atomic_store_explicit(&row->capacity, capacity, memory_order_relaxed);
        mp_raise_to(&row->peak, used);
    }
    mp_leave();
}

/** Adds to the time that the GPU worked. */
static void on_gpu_time([[maybe_unused]] void *self, uint64_t ns) {
    if (mp_enter()) {
        add(&g_gpu_ns, ns);
        mp_leave();
    }
}

/** Books a pass of the GPU to its site, and gives it a span on the track of the GPU. */
static void on_gpu_pass([[maybe_unused]] void *self, const MoTechProfileSite *site,
                        uint64_t start_ns, uint64_t ns) {
    if (!site_named(site) || !mp_enter()) {
        return;
    }
    MpSiteTotals *row = site_row(site);
    if (row) {
        add(&row->passes, 1);
        add(&row->gpu_ns, ns);
        mp_raise_to(&row->gpu_max_ns, ns);
    }
    const MpSpan span = {.what = site,
                         .frame = mp_frame_count(),
                         .id = atomic_fetch_add_explicit(&g_span_ids, 1, memory_order_relaxed) + 1,
                         .start_ns = start_ns,
                         .end_ns = start_ns + ns,
                         .wall_ns = ns,
                         .thread = thread_number(),
                         .track = MP_GPU_TRACK,
                         .tag = site->tag,
                         .kind = MP_GPU_PASS};
    push_span(&span);
    mp_leave();
}

uint32_t mp_current_tag(void) {
    return stack_tag(this_slot()->current);
}

void mp_book_allocation(size_t bytes) {
    add(&g_allocations, 1);
    add(&g_allocated_bytes, bytes);
    const Stack *stack = this_slot()->current;
    if (stack->depth > 0) {
        MpCallTotals *total = &stack->open[stack->depth - 1].call->total;
        total->allocations++;
        total->allocated_bytes += bytes;
    }
}

/** Closes a frame and hands it to the writer. */
static void on_frame_end([[maybe_unused]] void *self) {
    if (!mp_enter()) {
        return;
    }
    uint64_t now = mp_now_ns();
    uint64_t cpu = mp_thread_cpu_ns();
    Slot *slot = this_slot();
    MpFrame total = {.frame = mp_frame_count(),
                     .start_ns = now,
                     .gpu_ns = atomic_load(&g_gpu_ns),
                     .allocations = atomic_load(&g_allocations),
                     .allocated_bytes = atomic_load(&g_allocated_bytes)};
    MpFrame frame = {.frame = total.frame,
                     .start_ns = g_last.start_ns,
                     .wall_ns = now - g_last.start_ns,
                     .cpu_ns = cpu - slot->frame_cpu_ns,
                     .wait_ns = slot->wait_ns,
                     .overhead_ns = slot->overhead_ns,
                     .gpu_ns = total.gpu_ns - g_last.gpu_ns,
                     .allocations = total.allocations - g_last.allocations,
                     .allocated_bytes = total.allocated_bytes - g_last.allocated_bytes};
    for (uint32_t i = 0; i < MOTECH_PROFILE_COUNTER_COUNT; i++) {
        total.counters[i] = mp_counter(i);
        frame.counters[i] = total.counters[i] - g_last.counters[i];
    }
    g_last = total;
    slot->wait_ns = 0;
    slot->overhead_ns = 0;
    slot->frame_cpu_ns = cpu;
    atomic_fetch_add(&g_frame, 1);
    mp_writer_frame(&frame);
    finish(slot->current, now);
    mp_leave();
}

static const MoTechProfilerApi API = {.table = MOTECH_TABLE_HEADER(MoTechProfilerApi),
                                      .self = &g_profiler,
                                      .zone_begin = on_zone_begin,
                                      .zone_end = on_zone_end,
                                      .count = on_count,
                                      .arena = on_arena,
                                      .gpu_time = on_gpu_time,
                                      .frame_end = on_frame_end,
                                      .stack = on_stack,
                                      .now = on_now,
                                      .send = on_send,
                                      .take = on_take,
                                      .gpu_pass = on_gpu_pass};

/* Life of a run. */

/** True when a required string is there. */
static bool has_text(const char *text) {
    return text && text[0] != 0;
}

/** True when every text of the configuration that a run needs is there. */
static bool texts_given(const MoTechProfilerConfig *c) {
    return has_text(c->product) && has_text(c->commit) && has_text(c->out_dir);
}

/** True when the budget and the sizes of the configuration are in range. */
static bool sizes_ok(const MoTechProfilerConfig *c) {
    bool threads = c->threads > 0 && c->threads <= MOTECH_PROFILER_THREADS_MAX;
    bool rows = c->spans > 0 && c->allocations > 0;
    bool calls = c->calls > 0 && c->call_min_ns > 0;
    bool sizes = threads && rows;
    return sizes && calls && c->budget_ns > 0;
}

/** Checks every field of the configuration. */
static int check_config(const MoTechProfilerConfig *c) {
    if (!c) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&c->table,
                                MOTECH_TABLE_BYTES_THROUGH(MoTechProfilerConfig, trace_frames));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool verbosity =
        c->verbosity >= MOTECH_PROFILER_BASIC && c->verbosity <= MOTECH_PROFILER_DETAILED;
    return verbosity && texts_given(c) && sizes_ok(c) ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** Frees the trees, the stacks and the rings. */
static void free_memory(void) {
    mp_calls_free();
    mp_names_free();
    free(g_stacks);
    g_stacks = nullptr;
    for (uint32_t i = 0; i < MOTECH_PROFILER_THREADS_MAX; i++) {
        free(g_rings[i].spans);
        g_rings[i].spans = nullptr;
    }
}

/** Reserves the trees, the stacks and the rings and clears every total. */
static bool reserve_memory(const MoTechProfilerConfig *config) {
    g_threads = config->threads;
    g_stacks = (Stack *)calloc((size_t)g_threads + MP_STACKS, sizeof(Stack));
    g_call_min_ns = config->call_min_ns;
    bool room = mp_calls_start(config->threads, config->calls) == MOTECH_OK && g_stacks;
    for (uint32_t i = 0; i < g_threads && room; i++) {
        g_rings[i].spans = (MpSpan *)calloc(config->spans, sizeof(MpSpan));
        g_rings[i].capacity = config->spans;
        atomic_store(&g_rings[i].head, 0);
        atomic_store(&g_rings[i].tail, 0);
        room = g_rings[i].spans != nullptr;
    }
    memset(g_slots, 0, sizeof g_slots);
    memset(g_stack_keys, 0, sizeof g_stack_keys);
    memset(g_sites, 0, sizeof g_sites);
    mp_locks_start();
    memset(g_counters, 0, sizeof g_counters);
    atomic_store(&g_span_ids, 0);
    atomic_store(&g_gpu_ns, 0);
    atomic_store(&g_allocations, 0);
    atomic_store(&g_allocated_bytes, 0);
    atomic_store(&g_frame, 0);
    atomic_store(&g_failure, MOTECH_OK);
    atomic_store(&g_lost, 0);
    return room;
}

/** Starts the parts of the run. A part that refuses takes the ones before it down. */
static int start_parts(const MoTechProfilerConfig *config) {
    if (!reserve_memory(config)) {
        return MOTECH_ERR_NOMEM;
    }
    int rc = mp_writer_start(config, g_rings);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = mp_heap_start(config->allocations);
    if (rc != MOTECH_OK) {
        mp_writer_abort();
    }
    return rc;
}

int motech_profiler_create(const MoTechProfilerConfig *config, MoTechProfiler **out) {
    int rc = out ? check_config(config) : MOTECH_ERR_INVALID;
    if (rc != MOTECH_OK) {
        return rc;
    }
    call_once(&g_thread_once, make_thread_key);
    if (!g_thread_ready) {
        return MOTECH_ERR_NOMEM;
    }
    if (atomic_flag_test_and_set(&g_exists)) {
        return MOTECH_ERR_EXISTS;
    }
    rc = start_parts(config);
    if (rc != MOTECH_OK) {
        free_memory();
        atomic_flag_clear(&g_exists);
        return rc;
    }
    g_profiler.config = *config;
    g_last = (MpFrame){.start_ns = mp_now_ns()};
    atomic_fetch_add(&g_epoch, 1);
    atomic_store(&g_open, true);
    *out = &g_profiler;
    return MOTECH_OK;
}

const MoTechProfilerApi *motech_profiler_api([[maybe_unused]] const MoTechProfiler *profiler) {
    return &API;
}

int motech_profiler_close(MoTechProfiler *profiler) {
    if (profiler != &g_profiler || !atomic_exchange(&g_open, false)) {
        return MOTECH_ERR_INVALID;
    }
    mp_heap_stop();
    for (uint32_t i = 0; i < g_threads; i++) {
        while (atomic_load(&g_slots[i].busy)) {
            thrd_yield();
        }
    }
    close_running();
    mp_writer_stop();
    mp_heap_free();
    free_memory();
    int rc = atomic_load(&g_failure);
    atomic_flag_clear(&g_exists);
    return rc;
}
