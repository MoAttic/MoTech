#include "internal.h"

/*
 * The switch of a debug build. It starts and ends a run without one line of code in the game: at
 * the start of the program from MOTECH_PROFILE_DIR, and on Android at any time from the system
 * property debug.motech.profile, which adb sets. A game can also call it from a debug key.
 */

#if MOTECH_PROFILE

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__ANDROID__)
#include <android/log.h>
#include <sys/system_properties.h>
#include <time.h>
#endif

/** The sizes of a switched run. They hold a large game, and a part that stays unused costs none. */
enum {
    THREADS = 32,
    SPANS = 1 << 14,
    ALLOCATIONS = 1 << 19,
    CALLS = 1 << 15,
    FOLDER_MODE = 0755,
    PRODUCT_ROOM = 128,
    FIRST_CONSTRUCTOR = 101 /* the first place that the compilers leave to a program */
};
/** One picture at 60 Hz. */
constexpr uint64_t BUDGET_NS = 16666667;
/** A function call as long as this gets a span of its own. Shorter ones are in the tree alone. */
constexpr uint64_t CALL_MIN_NS = 100000;

/** The run of the switch. The lock guards all of it. */
typedef struct Switched {
    pthread_mutex_t lock;
    MoTechProfiler *run;
    uint32_t runs;
    bool ended; /* the program exits, so no run may start */
    char folder[FILENAME_MAX];
} Switched;

static Switched g_switch = {.lock = PTHREAD_MUTEX_INITIALIZER};

static const char GOES_TO[] = "goes to";

/** Tells the developer what the switch did. */
static void tell(const char *what, int status) {
#if defined(__ANDROID__)
    (void)__android_log_print(ANDROID_LOG_INFO, "MoTechProfile", "%s %s: %s", what, g_switch.folder,
                              motech_status_name(status));
#else
    (void)fprintf(stderr, "MoTech profile %s %s: %s\n", what, g_switch.folder,
                  motech_status_name(status));
#endif
}

/** Reads the name of the program, which is the package name in an Android app. The folders before
 * it may be longer than any room, so each slash begins the name again. */
static void read_product(char *out, size_t room) {
    static const char UNNAMED[] = "unnamed";
    FILE *file = fopen("/proc/self/cmdline", "r");
    size_t length = 0;
    for (int byte = file ? fgetc(file) : EOF; byte > 0; byte = fgetc(file)) {
        if (byte == '/') {
            length = 0;
        } else if (length < room - 1) {
            out[length++] = (char)byte;
        }
    }
    out[length] = 0;
    if (file && fclose(file) != 0) {
        mp_fail(MOTECH_ERR_IO);
    }
    if (out[0] == 0) {
        memcpy(out, UNNAMED, sizeof UNNAMED);
    }
}

/** Makes a folder that may be there already. */
static bool make_folder(const char *path) {
    return mkdir(path, FOLDER_MODE) == 0 || errno == EEXIST;
}

/** Makes the new folder of a run below the given one. */
static int make_run_folder(const char *folder) {
    Switched *s = &g_switch;
    const int length = snprintf(s->folder, sizeof s->folder, "%s/run-%jd-%u", folder,
                                (intmax_t)getpid(), ++s->runs);
    if (length < 0 || (size_t)length >= sizeof s->folder) {
        return MOTECH_ERR_INVALID;
    }
    return make_folder(folder) && make_folder(s->folder) ? MOTECH_OK : MOTECH_ERR_IO;
}

/** Creates the run of the switch and binds it to the marks of the engine. */
static int begin_run(const char *folder) {
    Switched *s = &g_switch;
    int rc = make_run_folder(folder);
    if (rc != MOTECH_OK) {
        tell(GOES_TO, rc);
        return rc;
    }
    char product[PRODUCT_ROOM];
    read_product(product, sizeof product);
    const MoTechProfilerConfig config = {.table = MOTECH_TABLE_HEADER(MoTechProfilerConfig),
                                         .product = product,
                                         .commit = "not given",
                                         .out_dir = s->folder,
                                         .budget_ns = BUDGET_NS,
                                         .verbosity = MOTECH_PROFILER_DETAILED,
                                         .threads = THREADS,
                                         .spans = SPANS,
                                         .allocations = ALLOCATIONS,
                                         .calls = CALLS,
                                         .call_min_ns = CALL_MIN_NS,
                                         .trace_frames = UINT64_MAX};
    MoTechProfiler *run = nullptr;
    rc = motech_profiler_create(&config, &run);
    if (rc != MOTECH_OK) {
        tell(GOES_TO, rc);
        return rc;
    }
    const bool quiet = mp_enter(); /* the seam is timed code too, and this call is no work */
    rc = motech_profile_bind(motech_profiler_api(run));
    tell(GOES_TO, rc);
    if (quiet) {
        mp_leave();
    }
    if (rc == MOTECH_OK) {
        s->run = run;
        return rc;
    }
    const int closed = motech_profiler_close(run);
    return closed == MOTECH_OK ? rc : closed;
}

/** Ends the run of the switch. The caller holds the lock. */
static int end_run(void) {
    Switched *s = &g_switch;
    if (!s->run) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const bool quiet = mp_enter();
    const int unbound = motech_profile_unbind(motech_profiler_api(s->run));
    if (quiet) {
        mp_leave();
    }
    const int closed = motech_profiler_close(s->run);
    s->run = nullptr;
    const int rc = closed == MOTECH_OK ? unbound : closed;
    tell("is in", rc);
    return rc;
}

/** Takes the lock of the switch. */
static void lock(void) {
    if (pthread_mutex_lock(&g_switch.lock) != 0) {
        abort(); /* only a broken mutex refuses */
    }
}

/** Gives the lock of the switch back. */
static void unlock(void) {
    if (pthread_mutex_unlock(&g_switch.lock) != 0) {
        abort(); /* only a broken mutex refuses */
    }
}

int motech_profiler_start(const char *folder) {
    if (!folder || folder[0] == 0) {
        return MOTECH_ERR_INVALID;
    }
    lock();
    const bool taken = g_switch.run || g_switch.ended;
    int rc = MOTECH_ERR_EXISTS;
    if (!taken) {
        rc = begin_run(folder);
    }
    unlock();
    return rc;
}

int motech_profiler_stop(void) {
    lock();
    const int rc = end_run();
    unlock();
    return rc;
}

/** Writes the run that is still open when the program exits. */
static void end_at_exit(void) {
    lock();
    g_switch.ended = true;
    if (g_switch.run) {
        (void)end_run(); /* it told the developer, and no caller is left */
    }
    unlock();
}

#if defined(__ANDROID__)

/** The pause between two looks at the property. */
static const struct timespec LOOK = {.tv_sec = 0, .tv_nsec = 250000000};

/** Ends the open run, and starts one when the property names a folder. Both tell the developer. */
static void follow(const char *value) {
    lock();
    if (g_switch.run) {
        (void)end_run();
    }
    unlock();
    if (value[0] == '/') {
        (void)motech_profiler_start(value);
    }
}

/** Looks at the property as long as the program runs. */
static void *follow_property([[maybe_unused]] void *unused) {
    mp_exclude_thread();
    char last[PROP_VALUE_MAX] = "";
    while (true) {
        char now[PROP_VALUE_MAX] = "";
        (void)__system_property_get("debug.motech.profile", now); /* its length, 0 for none */
        if (strcmp(now, last) != 0) {
            memcpy(last, now, sizeof last);
            follow(now);
        }
        (void)nanosleep(&LOOK, nullptr); /* a signal only brings the next look forward */
    }
    return nullptr;
}

#endif

/** Looks at the switch before main and before the constructors of C++. */
[[gnu::constructor(FIRST_CONSTRUCTOR)]] static void begin_program(void) {
    if (atexit(end_at_exit) != 0) {
        tell("has no end at exit in", MOTECH_ERR_NOMEM);
    }
#if defined(__ANDROID__)
    pthread_t follower;
    if (pthread_create(&follower, nullptr, follow_property, nullptr) != 0 ||
        pthread_detach(follower) != 0) {
        tell("has no switch in", MOTECH_ERR_NOMEM);
    }
#endif
    const char *folder = getenv("MOTECH_PROFILE_DIR");
    if (folder && folder[0] != 0) {
        (void)motech_profiler_start(folder); /* it tells the developer */
    }
}

#endif
