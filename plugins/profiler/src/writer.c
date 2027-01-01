#include "internal.h"

#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <time.h>

/** The pause of the writer thread between two looks at the rings. */
static const struct timespec PAUSE = {.tv_sec = 0, .tv_nsec = 10000000};
constexpr double NS_PER_US = 1000.0;
constexpr int FIRST_PRINTED = 0x20;

/** The files of a run. */
enum { SPANS_FILE = 0, METRICS_FILE, CALLS_FILE, TRACE_FILE, FILE_COUNT };
static const char *const FILE_NAMES[FILE_COUNT] = {"spans.jsonl", "metrics.txt", "calls.txt",
                                                   "trace.json"};

/** The names of the owners, in the order of MoTechProfileTag. */
static const char *const TAG_NAMES[MOTECH_PROFILE_TAG_COUNT] = {
    "none",      "engine", "game", "render", "gpu", "physics",
    "animation", "audio",  "net",  "pack",   "ui",  "sync"};

/** What the lines call each kind of span, in the order of MpSpanKind. */
static const char *const SOURCES[] = {"Function", "Zone", "Handoff", "GpuPass"};

/** Everything the writer owns. Only its thread touches it while the thread runs. */
typedef struct Writer {
    FILE *files[FILE_COUNT];
    char paths[FILE_COUNT][FILENAME_MAX];
    char *product;
    uint64_t budget_ns, trace_first, trace_frames, started_ns;
    uint32_t verbosity, threads;
    MpRing *rings;
    MpSpan *held; /* the spans of frames that are still open */
    size_t held_count, held_capacity;
    bool traced, gpu_traced;
    pthread_t thread;
    _Atomic bool ending;
    MpFrame frames[MP_FRAMES];
    _Atomic uint64_t head, tail;
} Writer;

static Writer g_writer;

const char *mp_tag_name(uint32_t tag) {
    return TAG_NAMES[tag < MOTECH_PROFILE_TAG_COUNT ? tag : MOTECH_PROFILE_TAG_NONE];
}

const char *mp_base_name(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

char mp_printed(char byte) {
    return (unsigned char)byte < FIRST_PRINTED ? ' ' : byte;
}

void mp_write_text(FILE *out, const char *text) {
    for (const char *c = text; *c; c++) {
        if (*c == '"' || *c == '\\') {
            (void)fputc('\\', out);
        }
        (void)fputc(mp_printed(*c), out);
    }
}

/** Opens a line with its kind and the product. */
static void begin_line(FILE *out, const char *kind) {
    (void)fprintf(out, "{\"Kind\":\"%s\",\"Product\":\"", kind);
    mp_write_text(out, g_writer.product);
    (void)fputc('"', out);
}

/** Writes the field of a duration. */
static void write_duration(FILE *out, uint64_t ns) {
    (void)fprintf(out, ",\"DurationNanoseconds\":%" PRIu64, ns);
}

/** True when a span has a place on the clock. A pass of the GPU has none when the driver gives no
 * clock to compare, or when it began before the run. */
static bool is_placed(const MpSpan *s) {
    return s->start_ns >= g_writer.started_ns;
}

/** Writes one span as a line. */
static void write_span(const MpSpan *s) {
    FILE *out = g_writer.files[SPANS_FILE];
    begin_line(out, "Span");
    (void)fprintf(out, ",\"Source\":\"%s\",\"Action\":\"", SOURCES[s->kind]);
    mp_write_text(out, mp_call_name(s->what, s->kind != MP_FUNCTION));
    (void)fprintf(out,
                  "\",\"Owner\":\"%s\",\"Frame\":%" PRIu64 ",\"SpanID\":\"%016" PRIx64
                  "\",\"ParentSpanID\":\"",
                  mp_tag_name(s->tag), s->frame, s->id);
    if (s->parent != 0) {
        (void)fprintf(out, "%016" PRIx64, s->parent);
    }
    (void)fprintf(out, "\",\"Thread\":%" PRIu32, s->thread);
    if (s->kind == MP_HANDOFF) {
        (void)fprintf(out, ",\"FromThread\":%" PRIu32, s->from);
    }
    if (is_placed(s)) {
        (void)fprintf(out, ",\"StartedNanoseconds\":%" PRIu64, s->start_ns - g_writer.started_ns);
    }
    write_duration(out, s->wall_ns);
    if (s->has_cpu) {
        (void)fprintf(out, ",\"CpuNanoseconds\":%" PRIu64, s->cpu_ns);
    }
    (void)fputs("}\n", out);
}

/** Opens an event of the Chrome trace with its name. */
static void begin_event(const char *name) {
    FILE *out = g_writer.files[TRACE_FILE];
    (void)fputs(g_writer.traced ? ",\n{\"name\":\"" : "\n{\"name\":\"", out);
    mp_write_text(out, name);
    g_writer.traced = true;
}

/** Writes one end of the arrow that a handoff draws from a thread to another one. */
static void write_arrow(const MpSpan *s, const char *end, uint64_t at_ns, uint32_t track) {
    begin_event(mp_call_name(s->what, true));
    (void)fprintf(g_writer.files[TRACE_FILE],
                  "\",\"cat\":\"handoff\",%s,\"id\":%" PRIu64
                  ",\"ts\":%.3f,\"pid\":1,\"tid\":%" PRIu32 "}",
                  end, s->id, (double)(at_ns - g_writer.started_ns) / NS_PER_US, track);
}

/**
 * Writes one finished zone, function or pass of the GPU as an event of the Chrome trace. The viewer
 * nests events by their place on the clock, so an event lasts by the clock, with the work of the
 * plugin in it. Its argument names the time without that work.
 */
static void write_event(const MpSpan *s) {
    FILE *out = g_writer.files[TRACE_FILE];
    begin_event(mp_call_name(s->what, s->kind != MP_FUNCTION));
    (void)fprintf(
        out,
        "\",\"cat\":\"%s\",\"ph\":\"X\",\"ts\":%.3f,\"dur\":%.3f,\"pid\":1,\"tid\":%" PRIu32
        ",\"args\":{\"us\":%.3f}}",
        mp_tag_name(s->tag), (double)(s->start_ns - g_writer.started_ns) / NS_PER_US,
        (double)(s->end_ns - s->start_ns) / NS_PER_US, s->track, (double)s->wall_ns / NS_PER_US);
    g_writer.gpu_traced = g_writer.gpu_traced || s->kind == MP_GPU_PASS;
}

/** Writes a span into the trace, when it has a place there. */
static void trace_span(const MpSpan *s) {
    if (!is_placed(s)) {
        return;
    }
    if (s->kind == MP_HANDOFF) {
        write_arrow(s, "\"ph\":\"s\"", s->start_ns, s->from);
        write_arrow(s, "\"ph\":\"f\",\"bp\":\"e\"", s->end_ns, s->track);
        return;
    }
    write_event(s);
}

/** Names a track of the trace. */
static void name_track(uint32_t track, const char *name) {
    FILE *out = g_writer.files[TRACE_FILE];
    begin_event("thread_name");
    (void)fprintf(out, "\",\"ph\":\"M\",\"pid\":1,\"tid\":%" PRIu32 ",\"args\":{\"name\":\"",
                  track);
    mp_write_text(out, name);
    (void)fputs("\"}}", out);
}

/** Names the tracks of the threads and of the GPU, and ends the trace. */
static void end_trace(void) {
    uint32_t threads = 0;
    const MpTree *trees = mp_trees(&threads);
    for (uint32_t t = 0; t < threads; t++) {
        if (trees[t].name[0] != 0) {
            name_track(t, trees[t].name);
        }
    }
    if (g_writer.gpu_traced) {
        name_track(MP_GPU_TRACK, "GPU");
    }
    (void)fputs("\n]\n", g_writer.files[TRACE_FILE]);
}

/** The time of a frame that is neither waiting nor the work of the plugin. */
static uint64_t frame_work(const MpFrame *f) {
    uint64_t other = f->wait_ns + f->overhead_ns;
    return f->wall_ns > other ? f->wall_ns - other : 0;
}

/** Writes one closed frame as a line. */
static void write_frame(const MpFrame *f) {
    FILE *out = g_writer.files[SPANS_FILE];
    begin_line(out, "Frame");
    (void)fprintf(out, ",\"Frame\":%" PRIu64 ",\"StartedNanoseconds\":%" PRIu64, f->frame,
                  f->start_ns - g_writer.started_ns);
    write_duration(out, f->wall_ns);
    (void)fprintf(out,
                  ",\"WorkNanoseconds\":%" PRIu64 ",\"CpuNanoseconds\":%" PRIu64
                  ",\"WaitNanoseconds\":%" PRIu64 ",\"OverheadNanoseconds\":%" PRIu64
                  ",\"GpuNanoseconds\":%" PRIu64 ",\"OverBudget\":%s",
                  frame_work(f), f->cpu_ns, f->wait_ns, f->overhead_ns, f->gpu_ns,
                  frame_work(f) > g_writer.budget_ns ? "true" : "false");
    (void)fprintf(out,
                  ",\"Allocations\":%" PRIu64 ",\"AllocatedBytes\":%" PRIu64 ",\"Draws\":%" PRIu64
                  ",\"Vertices\":%" PRIu64 ",\"Passes\":%" PRIu64 ",\"PipelineChanges\":%" PRIu64
                  ",\"TextureBytes\":%" PRIu64,
                  f->allocations, f->allocated_bytes, f->counters[MOTECH_PROFILE_DRAWS],
                  f->counters[MOTECH_PROFILE_VERTICES], f->counters[MOTECH_PROFILE_PASSES],
                  f->counters[MOTECH_PROFILE_PIPELINE_CHANGES],
                  f->counters[MOTECH_PROFILE_TEXTURE_BYTES]);
    (void)fprintf(
        out,
        ",\"PipelineCreates\":%" PRIu64 ",\"ShaderCreates\":%" PRIu64 ",\"ColdCompiles\":%" PRIu64
        ",\"WarmCompiles\":%" PRIu64 ",\"ColdCompileNanoseconds\":%" PRIu64
        ",\"WarmCompileNanoseconds\":%" PRIu64 "}\n",
        f->counters[MOTECH_PROFILE_PIPELINE_CREATES], f->counters[MOTECH_PROFILE_SHADER_CREATES],
        f->counters[MOTECH_PROFILE_COLD_COMPILES], f->counters[MOTECH_PROFILE_WARM_COMPILES],
        f->counters[MOTECH_PROFILE_COLD_COMPILE_NS], f->counters[MOTECH_PROFILE_WARM_COMPILE_NS]);
}

/** Sends a span to the trace and to the lines, or keeps it until its frame closes. */
static void take_span(const MpSpan *span) {
    Writer *w = &g_writer;
    if (span->frame >= w->trace_first && span->frame - w->trace_first < w->trace_frames) {
        trace_span(span);
    }
    if (w->verbosity == MOTECH_PROFILER_DETAILED) {
        write_span(span);
    } else if (w->verbosity == MOTECH_PROFILER_NORMAL) {
        if (w->held_count == w->held_capacity) {
            mp_lose();
            return;
        }
        w->held[w->held_count++] = *span;
    }
}

/** Writes a frame, and its spans when it is over the budget. Then forgets them. */
static void take_frame(const MpFrame *frame) {
    Writer *w = &g_writer;
    bool over = frame_work(frame) > w->budget_ns;
    size_t kept = 0;
    write_frame(frame);
    for (size_t i = 0; i < w->held_count; i++) {
        if (w->held[i].frame > frame->frame) {
            w->held[kept++] = w->held[i];
        } else if (over) {
            write_span(&w->held[i]);
        }
    }
    w->held_count = kept;
}

/** Empties the rings. The frames are read first, so the spans of each one are here already. */
static void drain(void) {
    Writer *w = &g_writer;
    uint64_t frames = atomic_load_explicit(&w->head, memory_order_acquire);
    for (uint32_t i = 0; i < w->threads; i++) {
        MpRing *ring = &w->rings[i];
        uint64_t head = atomic_load_explicit(&ring->head, memory_order_acquire);
        uint64_t tail = atomic_load_explicit(&ring->tail, memory_order_relaxed);
        for (; tail != head; tail++) {
            take_span(&ring->spans[tail % ring->capacity]);
            atomic_store_explicit(&ring->tail, tail + 1, memory_order_release);
        }
    }
    uint64_t tail = atomic_load_explicit(&w->tail, memory_order_relaxed);
    for (; tail != frames; tail++) {
        take_frame(&w->frames[tail % MP_FRAMES]);
        atomic_store_explicit(&w->tail, tail + 1, memory_order_release);
    }
}

/**
 * The writer thread. It is a POSIX one, since thrd_create of Android before API 30 is a header
 * function whose new thread frees a block. The audit must not see that block.
 */
static void *run([[maybe_unused]] void *unused) {
    mp_exclude_thread();
    while (!atomic_load(&g_writer.ending)) {
        drain();
        (void)thrd_sleep(&PAUSE, nullptr);
    }
    drain();
    return nullptr;
}

void mp_writer_frame(const MpFrame *frame) {
    Writer *w = &g_writer;
    uint64_t head = atomic_load_explicit(&w->head, memory_order_relaxed);
    if (head - atomic_load_explicit(&w->tail, memory_order_acquire) == MP_FRAMES) {
        mp_lose();
        return;
    }
    w->frames[head % MP_FRAMES] = *frame;
    atomic_store_explicit(&w->head, head + 1, memory_order_release);
}

/** Closes the files that are open and frees the memory. */
static void close_files(bool remove_them) {
    for (int i = 0; i < FILE_COUNT; i++) {
        FILE *file = g_writer.files[i];
        g_writer.files[i] = nullptr;
        if (!file) {
            continue;
        }
        bool bad = ferror(file) != 0;
        if (fclose(file) != 0 || bad) {
            mp_fail(MOTECH_ERR_IO);
        }
        if (remove_them && remove(g_writer.paths[i]) != 0) {
            mp_fail(MOTECH_ERR_IO);
        }
    }
    free(g_writer.product);
    free(g_writer.held);
    g_writer.product = nullptr;
    g_writer.held = nullptr;
}

/** Opens one file that must not exist yet. A folder may end in a slash, as SDL_GetPrefPath does. */
static int open_file(int which, const char *folder) {
    Writer *w = &g_writer;
    const char *gap = folder[strlen(folder) - 1] == '/' ? "" : "/";
    int length =
        snprintf(w->paths[which], sizeof w->paths[which], "%s%s%s", folder, gap, FILE_NAMES[which]);
    if (length < 0 || (size_t)length >= sizeof w->paths[which]) {
        return MOTECH_ERR_INVALID;
    }
    errno = 0;
    w->files[which] = fopen(w->paths[which], "wx");
    if (w->files[which]) {
        return MOTECH_OK;
    }
    return errno == EEXIST ? MOTECH_ERR_EXISTS : MOTECH_ERR_IO;
}

/** Opens every file of the configuration. */
static int open_files(const MoTechProfilerConfig *config) {
    int rc = MOTECH_OK;
    for (int i = 0; i < FILE_COUNT && rc == MOTECH_OK; i++) {
        if (i != TRACE_FILE || config->trace_frames > 0) {
            rc = open_file(i, config->out_dir);
        }
    }
    return rc;
}

/** Writes the first line, which names the build. */
static void write_started(const MoTechProfilerConfig *config) {
    FILE *out = g_writer.files[SPANS_FILE];
    begin_line(out, "Started");
    (void)fputs(",\"Commit\":\"", out);
    mp_write_text(out, config->commit);
    (void)fprintf(out, "\",\"BudgetNanoseconds\":%" PRIu64 "}\n", config->budget_ns);
    if (g_writer.files[TRACE_FILE]) {
        (void)fputc('[', g_writer.files[TRACE_FILE]);
    }
}

int mp_writer_start(const MoTechProfilerConfig *config, MpRing *rings) {
    Writer *w = &g_writer;
    memset(w, 0, sizeof *w);
    w->product = strdup(config->product);
    w->budget_ns = config->budget_ns;
    w->trace_first = config->trace_first;
    w->trace_frames = config->trace_frames;
    w->started_ns = mp_now_ns();
    w->verbosity = config->verbosity;
    w->threads = config->threads;
    w->rings = rings;
    if (w->verbosity == MOTECH_PROFILER_NORMAL) {
        w->held_capacity = (size_t)config->threads * config->spans;
        w->held = (MpSpan *)calloc(w->held_capacity, sizeof(MpSpan));
    }
    bool roomy = w->held || w->held_capacity == 0;
    int rc = w->product && roomy ? open_files(config) : MOTECH_ERR_NOMEM;
    if (rc == MOTECH_OK) {
        write_started(config);
        rc = pthread_create(&w->thread, nullptr, run, nullptr) == 0 ? MOTECH_OK : MOTECH_ERR_NOMEM;
    }
    if (rc != MOTECH_OK) {
        close_files(true);
    }
    return rc;
}

/** Ends the writer thread after a last look at the rings. */
static void join(void) {
    atomic_store(&g_writer.ending, true);
    if (pthread_join(g_writer.thread, nullptr) != 0) {
        mp_fail(MOTECH_ERR_IO);
    }
}

void mp_writer_stop(void) {
    join();
    Writer *w = &g_writer;
    FILE *out = w->files[SPANS_FILE];
    const uint64_t run_ns = mp_now_ns() - w->started_ns;
    mp_write_report(w->files[CALLS_FILE], w->product, run_ns);
    mp_write_calls(out, w->product);
    begin_line(out, "Completed");
    write_duration(out, run_ns);
    (void)fprintf(out, ",\"Frames\":%" PRIu64 ",\"Lost\":%" PRIu64 "}\n", mp_frame_count(),
                  mp_lost());
    mp_write_metrics(w->files[METRICS_FILE], w->product);
    if (w->files[TRACE_FILE]) {
        end_trace();
    }
    close_files(false);
}

void mp_writer_abort(void) {
    join();
    close_files(true);
}
