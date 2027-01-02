#include "motech_profiler_gl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * The pass times on a GL driver that the test plays, so each nanosecond is exact. The GPU of the
 * test works only when the test says so, and its answers arrive when the test lets them.
 */

static_assert(MOTECH_PROFILE == 1, "the pass times are a part of the seam");

enum { FRAMES = 2, PASSES = 2, QUERIES = 64, HEARD_MAX = 16 };
constexpr uint32_t ELAPSED = 0x88BF;
constexpr uint32_t MOMENT = 0x8E28;
constexpr uint32_t DISJOINT = 0x8FBB;
constexpr uint32_t AVAILABLE = 0x8867;
constexpr uint32_t RESULT = 0x8866;
constexpr uint32_t CURRENT = 0x8865;
constexpr uint64_t AHEAD = 50000; /* the clock of the CPU less the one of the GPU */

static int g_failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            (void)fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                  \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

/** The driver of the test. */
typedef struct Driver {
    uint64_t now;
    uint32_t last;    /* the newest query name */
    int32_t live;     /* queries made and not deleted */
    uint32_t running; /* the elapsed time query that runs */
    uint64_t began;
    uint64_t results[QUERIES];
    bool done[QUERIES];
    bool stalled;   /* no result has arrived */
    bool startless; /* the next query does not see its start, so its time is the age of the GPU */
    bool disjoint;  /* the flag, which a read clears */
    int32_t bits;   /* of a moment */
    bool listed;    /* the extension */
    bool core;      /* names have no suffix */
    const char *missing;
    uint32_t calls;
} Driver;

static Driver g_driver;

/** What the profiler of the test heard. */
typedef struct Heard {
    const char *names[HEARD_MAX];
    uint64_t starts[HEARD_MAX], times[HEARD_MAX];
    size_t passes;
    size_t wholes;
} Heard;

static Heard g_heard;

static const uint8_t *fake_string([[maybe_unused]] uint32_t name) {
    static const uint8_t with[] = "GL_A GL_EXT_disjoint_timer_query GL_B";
    static const uint8_t without[] = "GL_A GL_B";
    return g_driver.listed ? with : without;
}

static void fake_integer(uint32_t name, int32_t *out) {
    CHECK(name == DISJOINT && !g_driver.core);
    *out = g_driver.disjoint ? 1 : 0;
    g_driver.disjoint = false;
}

static void fake_integer_64(uint32_t name, int64_t *out) {
    CHECK(name == MOMENT && g_driver.bits > 0);
    *out = (int64_t)g_driver.now;
}

static void fake_make(int32_t count, uint32_t *names) {
    CHECK(count == 1 && g_driver.last + 1 < QUERIES);
    names[0] = ++g_driver.last;
    g_driver.live++;
}

static void fake_drop(int32_t count, const uint32_t *names) {
    CHECK(count == 1 && names[0] != 0 && names[0] != g_driver.running);
    g_driver.live--;
}

static void fake_begin(uint32_t target, uint32_t query) {
    CHECK(target == ELAPSED && g_driver.running == 0); /* a second one is an error of the driver */
    g_driver.running = query;
    g_driver.began = g_driver.startless ? 0 : g_driver.now;
    g_driver.startless = false;
    g_driver.done[query % QUERIES] = false;
    g_driver.calls++;
}

static void fake_end(uint32_t target) {
    CHECK(target == ELAPSED && g_driver.running != 0);
    g_driver.results[g_driver.running % QUERIES] = g_driver.now - g_driver.began;
    g_driver.done[g_driver.running % QUERIES] = true;
    g_driver.running = 0;
}

static void fake_mark(uint32_t query, uint32_t target) {
    CHECK(target == MOMENT && g_driver.bits > 0);
    g_driver.results[query % QUERIES] = g_driver.now;
    g_driver.done[query % QUERIES] = true;
}

static void fake_query(uint32_t target, uint32_t name, int32_t *out) {
    CHECK(target == ELAPSED || target == MOMENT);
    *out = name == CURRENT ? (int32_t)g_driver.running : g_driver.bits;
}

static void fake_state(uint32_t query, uint32_t name, int32_t *out) {
    CHECK(name == AVAILABLE); /* the only question that never waits */
    *out = !g_driver.stalled && g_driver.done[query % QUERIES] ? 1 : 0;
}

static void fake_time(uint32_t query, uint32_t name, uint64_t *out) {
    CHECK(name == RESULT && g_driver.done[query % QUERIES]);
    CHECK(!g_driver.stalled); /* this read would wait */
    *out = g_driver.results[query % QUERIES];
}

/** One function of the driver. */
typedef struct Entry {
    const char *name;
    MoTechGlPassesFn function;
    bool extension;
} Entry;

static const Entry ENTRIES[] = {{"glGetString", (MoTechGlPassesFn)fake_string, false},
                                {"glGetIntegerv", (MoTechGlPassesFn)fake_integer, false},
                                {"glGetInteger64v", (MoTechGlPassesFn)fake_integer_64, false},
                                {"glGenQueries", (MoTechGlPassesFn)fake_make, true},
                                {"glDeleteQueries", (MoTechGlPassesFn)fake_drop, true},
                                {"glBeginQuery", (MoTechGlPassesFn)fake_begin, true},
                                {"glEndQuery", (MoTechGlPassesFn)fake_end, true},
                                {"glQueryCounter", (MoTechGlPassesFn)fake_mark, true},
                                {"glGetQueryiv", (MoTechGlPassesFn)fake_query, true},
                                {"glGetQueryObjectiv", (MoTechGlPassesFn)fake_state, true},
                                {"glGetQueryObjectui64v", (MoTechGlPassesFn)fake_time, true}};

/** Finds a function under its name in this context, unless the test took it away. */
static MoTechGlPassesFn fake_load(void *self, const char *name) {
    const Driver *driver = (const Driver *)self;
    for (size_t i = 0; i < sizeof ENTRIES / sizeof ENTRIES[0]; i++) {
        const Entry *entry = &ENTRIES[i];
        const size_t length = strlen(entry->name);
        const char *suffix = entry->extension && !driver->core ? "EXT" : "";
        const bool same = strncmp(name, entry->name, length) == 0;
        if (same && strcmp(name + length, suffix) == 0) {
            const bool gone = driver->missing && strcmp(entry->name, driver->missing) == 0;
            return gone ? nullptr : entry->function;
        }
    }
    return nullptr;
}

static void hear_pass([[maybe_unused]] void *self, const MoTechProfileSite *site, uint64_t start_ns,
                      uint64_t ns) {
    const size_t at = g_heard.passes++ % HEARD_MAX;
    CHECK(site->tag == MOTECH_PROFILE_TAG_GPU);
    g_heard.names[at] = site->name;
    g_heard.starts[at] = start_ns;
    g_heard.times[at] = ns;
}

static void hear_whole([[maybe_unused]] void *self, [[maybe_unused]] uint64_t ns) {
    g_heard.wholes++;
}

static void hear_site([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site) {
}

static void hear_count([[maybe_unused]] void *self, [[maybe_unused]] uint32_t counter,
                       [[maybe_unused]] uint64_t amount) {
}

static void hear_arena([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site,
                       [[maybe_unused]] uint64_t used, [[maybe_unused]] uint64_t capacity) {
}

static void hear_end([[maybe_unused]] void *self) {
}

static void hear_address([[maybe_unused]] void *self, [[maybe_unused]] const void *address) {
}

static void hear_take([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site,
                      [[maybe_unused]] const void *key) {
}

static uint64_t hear_now([[maybe_unused]] void *self) {
    return g_driver.now + AHEAD;
}

static const MoTechProfilerApi HEARING = {.table = MOTECH_TABLE_HEADER(MoTechProfilerApi),
                                          .zone_begin = hear_site,
                                          .zone_end = hear_site,
                                          .count = hear_count,
                                          .arena = hear_arena,
                                          .gpu_time = hear_whole,
                                          .frame_end = hear_end,
                                          .stack = hear_address,
                                          .now = hear_now,
                                          .send = hear_address,
                                          .take = hear_take,
                                          .gpu_pass = hear_pass};

/** A fresh driver and the configuration of a timer on it. */
static MoTechGlPassesConfig fresh(void) {
    g_driver = (Driver){.now = 1000, .bits = 64, .listed = true};
    g_heard = (Heard){0};
    return (MoTechGlPassesConfig){.table = MOTECH_TABLE_HEADER(MoTechGlPassesConfig),
                                  .self = &g_driver,
                                  .load = fake_load,
                                  .frames = FRAMES,
                                  .passes = PASSES,
                                  .embedded = true};
}

/** Makes a timer, or ends the test. */
static MoTechGlPasses *open_timer(const MoTechGlPassesConfig *config) {
    MoTechGlPasses *passes = nullptr;
    if (motech_gl_passes_create(config, &passes) != MOTECH_OK) {
        (void)fprintf(stderr, "no timer\n");
        exit(1);
    }
    return passes;
}

/** Frees a timer, which leaves no query behind. */
static void close_timer(MoTechGlPasses *passes) {
    motech_gl_passes_destroy(passes);
    CHECK(g_driver.live == 0 && g_driver.running == 0);
}

/** Draws a frame: 10 ns of shadows, a gap of 5 and 20 ns of the world. */
static int draw_frame(MoTechGlPasses *passes) {
    const int rc = motech_gl_passes_frame(passes);
    MOTECH_GL_PASS_BEGIN(passes, shadows, "Shadow Draw");
    g_driver.now += 10;
    MOTECH_GL_PASS_END(passes);
    g_driver.now += 5;
    MOTECH_GL_PASS_BEGIN(passes, world, "World Draw");
    g_driver.now += 20;
    MOTECH_GL_PASS_END(passes);
    return rc;
}

/** True when a pass was heard with this name, start and time. */
static bool heard(size_t at, const char *name, uint64_t start, uint64_t ns) {
    return at < g_heard.passes && strcmp(g_heard.names[at], name) == 0 &&
           g_heard.starts[at] == start && g_heard.times[at] == ns;
}

/** A refused timer leaves out unchanged and no query behind. */
static void check_refused(const MoTechGlPassesConfig *config, int wanted) {
    MoTechGlPasses *passes = nullptr;
    CHECK(motech_gl_passes_create(config, &passes) == wanted);
    CHECK(passes == nullptr && g_driver.live == 0);
}

static void test_refusals(void) {
    MoTechGlPassesConfig bad = fresh();
    CHECK(motech_gl_passes_create(&bad, nullptr) == MOTECH_ERR_INVALID);
    check_refused(nullptr, MOTECH_ERR_INVALID);
    bad.table.abi_version = 0;
    check_refused(&bad, MOTECH_ERR_VERSION);
    bad = fresh();
    bad.load = nullptr;
    check_refused(&bad, MOTECH_ERR_INVALID);
    bad = fresh();
    bad.frames = 0;
    check_refused(&bad, MOTECH_ERR_INVALID);
    bad = fresh();
    bad.passes = 0;
    check_refused(&bad, MOTECH_ERR_INVALID);
    bad = fresh();
    g_driver.listed = false;
    check_refused(&bad, MOTECH_ERR_UNSUPPORTED);
    for (size_t i = 0; i < sizeof ENTRIES / sizeof ENTRIES[0]; i++) {
        bad = fresh();
        g_driver.missing = ENTRIES[i].name;
        check_refused(&bad, MOTECH_ERR_CONTRACT);
    }
}

/** A context without the timer has none, and the marks of a game then do nothing. */
static void test_no_timer(void) {
    (void)fresh();
    CHECK(draw_frame(nullptr) == MOTECH_OK);
    CHECK(motech_gl_passes_collect(nullptr) == MOTECH_OK);
    motech_gl_passes_destroy(nullptr);
    CHECK(g_driver.calls == 0 && g_heard.passes == 0);
}

/** The times of a frame come with the next one, exact and on the clock of the CPU. */
static void test_times(bool core) {
    MoTechGlPassesConfig config = fresh();
    g_driver.core = core;
    config.embedded = !core;
    MoTechGlPasses *passes = open_timer(&config);
    CHECK(draw_frame(passes) == MOTECH_OK && g_heard.passes == 0);
    CHECK(draw_frame(passes) == MOTECH_OK && g_heard.passes == PASSES);
    CHECK(heard(0, "Shadow Draw", AHEAD + 1000, 10));
    CHECK(heard(1, "World Draw", AHEAD + 1015, 20));
    CHECK(motech_gl_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == FRAMES * PASSES && heard(2, "Shadow Draw", AHEAD + 1035, 10));
    CHECK(motech_gl_passes_collect(passes) == MOTECH_OK && g_heard.passes == FRAMES * PASSES);
    CHECK(g_heard.wholes == 0); /* the device that shows the picture tells the whole */
    close_timer(passes);
}

/** Late times are kept and a frame without room goes untimed, and no call waits. */
static void test_delay(void) {
    const MoTechGlPassesConfig config = fresh();
    MoTechGlPasses *passes = open_timer(&config);
    g_driver.stalled = true;
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(draw_frame(passes) == MOTECH_OK);
    const uint32_t calls = g_driver.calls;
    CHECK(draw_frame(passes) == MOTECH_ERR_FULL);
    CHECK(draw_frame(passes) == MOTECH_ERR_FULL);
    CHECK(g_driver.calls == calls && g_heard.passes == 0);
    CHECK(motech_gl_passes_collect(passes) == MOTECH_ERR_CONTRACT && g_heard.passes == 0);
    g_driver.stalled = false;
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(g_heard.passes == FRAMES * PASSES);
    CHECK(heard(0, "Shadow Draw", AHEAD + 1000, 10)); /* the oldest frame first */
    CHECK(heard(3, "World Draw", AHEAD + 1050, 20));
    CHECK(motech_gl_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == FRAMES * PASSES + PASSES);
    close_timer(passes);
}

/** A break of the GPU clock drops every frame that was in flight and none after it. */
static void test_disjoint(void) {
    const MoTechGlPassesConfig config = fresh();
    MoTechGlPasses *passes = open_timer(&config);
    g_driver.stalled = true;
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(draw_frame(passes) == MOTECH_OK);
    g_driver.stalled = false;
    g_driver.disjoint = true;
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(g_heard.passes == 0 && !g_driver.disjoint);
    CHECK(draw_frame(passes) == MOTECH_OK && g_heard.passes == PASSES);
    /* other code in the context has read the flag first, and says so */
    (void)motech_profile_gpu_breaks(true);
    CHECK(motech_gl_passes_collect(passes) == MOTECH_OK && g_heard.passes == PASSES);
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(motech_gl_passes_collect(passes) == MOTECH_OK && g_heard.passes == 2 * PASSES);
    close_timer(passes);
}

/** A pass without room or inside a foreign query is lost alone and said once. */
static void test_lost(void) {
    MoTechGlPassesConfig config = fresh();
    config.passes = 1;
    MoTechGlPasses *passes = open_timer(&config);
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(motech_gl_passes_frame(passes) == MOTECH_ERR_FULL);
    CHECK(g_heard.passes == 1 && heard(0, "Shadow Draw", AHEAD + 1000, 10));
    g_driver.running = QUERIES - 1;
    MOTECH_GL_PASS_BEGIN(passes, foreign, "Foreign Draw");
    MOTECH_GL_PASS_END(passes);
    CHECK(g_driver.running == QUERIES - 1);
    g_driver.running = 0;
    CHECK(motech_gl_passes_frame(passes) == MOTECH_ERR_FULL);
    CHECK(motech_gl_passes_frame(passes) == MOTECH_OK && g_heard.passes == 1);
    close_timer(passes);
}

/** A pass inside another one is a part of it, and an open pass ends with its frame or the timer. */
static void test_nested_and_open(void) {
    const MoTechGlPassesConfig config = fresh();
    MoTechGlPasses *passes = open_timer(&config);
    MOTECH_GL_PASS_BEGIN(passes, outer, "World Draw");
    g_driver.now += 3;
    MOTECH_GL_PASS_BEGIN(passes, inner, "Sky Draw");
    g_driver.now += 4;
    MOTECH_GL_PASS_END(passes);
    g_driver.now += 5;
    MOTECH_GL_PASS_END(passes);
    MOTECH_GL_PASS_END(passes); /* one too many */
    MOTECH_GL_PASS_BEGIN(passes, unended, "Smoke Draw");
    g_driver.now += 6;
    CHECK(motech_gl_passes_frame(passes) == MOTECH_OK);
    CHECK(g_heard.passes == 2 && heard(0, "World Draw", AHEAD + 1000, 12));
    CHECK(heard(1, "Smoke Draw", AHEAD + 1012, 6));
    MOTECH_GL_PASS_BEGIN(passes, last, "Smoke Draw");
    close_timer(passes);
}

/** A context that tells no moments gives the time of a pass without a place. */
static void test_no_moments(void) {
    const MoTechGlPassesConfig config = fresh();
    g_driver.bits = 0;
    MoTechGlPasses *passes = open_timer(&config);
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(motech_gl_passes_collect(passes) == MOTECH_OK);
    CHECK(heard(0, "Shadow Draw", 0, 10) && heard(1, "World Draw", 0, 20));
    close_timer(passes);
}

/** A time longer than the time since the pass began is dropped alone. */
static void test_false_time(void) {
    const MoTechGlPassesConfig config = fresh();
    g_driver.startless = true;
    MoTechGlPasses *passes = open_timer(&config);
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(motech_gl_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == 1 && heard(0, "World Draw", AHEAD + 1015, 20));
    close_timer(passes);
}

int main(void) {
    CHECK(motech_profile_bind(&HEARING) == MOTECH_OK);
    test_refusals();
    test_no_timer();
    test_times(false);
    test_times(true);
    test_delay();
    test_disjoint();
    test_lost();
    test_nested_and_open();
    test_no_moments();
    test_false_time();
    CHECK(motech_profile_unbind(&HEARING) == MOTECH_OK);
    if (g_failures != 0) {
        (void)fprintf(stderr, "%d check(s) failed\n", g_failures);
    }
    return g_failures != 0;
}
