#include "tiny.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "motech/safety.h"
#include "pixels.h"

static constexpr double NS_A_MS = 1e6;
static constexpr double NS_A_SECOND = 1e9;
static constexpr double BYTES_A_MIB = 1024.0 * 1024.0;

/* Orders frame times, the longest first. */
static int longer_first(const void *a, const void *b) {
    const uint64_t left = *(const uint64_t *)a;
    const uint64_t right = *(const uint64_t *)b;
    return (left < right) - (left > right);
}

/* The rate of the first frames of a list. */
static double rate_of(const uint64_t *frame_ns, size_t count) {
    uint64_t total = 0;
    for (size_t i = 0; i < count; i++) {
        total += frame_ns[i];
    }
    return total == 0 ? 0.0 : (double)count * NS_A_SECOND / (double)total;
}

/* The time that a share of the frames, in percent, does not go over. */
static double share_ms(const uint64_t *sorted, size_t count, size_t percent) {
    const size_t at = count * percent / 100u;
    const size_t index = at < count ? at : count - 1u;
    return (double)sorted[count - 1u - index] / NS_A_MS;
}

bool motech_tiny_sum(uint64_t *frame_ns, size_t count, MoTechTinyNumbers *out) {
    if (frame_ns == nullptr || out == nullptr || count == 0) {
        return false;
    }
    qsort(frame_ns, count, sizeof *frame_ns, longer_first);
    *out = (MoTechTinyNumbers){.frames = count,
                               .least_fps = rate_of(frame_ns, 1),
                               .average_fps = rate_of(frame_ns, count),
                               .low_fps = rate_of(frame_ns, (count + 99u) / 100u),
                               .p50_ms = share_ms(frame_ns, count, 50),
                               .p95_ms = share_ms(frame_ns, count, 95),
                               .p99_ms = share_ms(frame_ns, count, 99)};
    return true;
}

/* What a run works with. */
typedef struct Work {
    const MoTechTinyRun *run;
    const MoTechTinyHost *host;
    const MoTechTinyScene *scene;
    uint64_t *frame_ns;
    const uint32_t *pixels; /* of the last picture */
    double read_ns;         /* what a read of the clock takes */
    uint64_t cpu;           /* processor time of the measured frames */
    uint64_t gpu;           /* GPU time of the measured frames */
    MoTechTinyStages stages;
} Work;

/* Measures a read of the clock. */
static double time_read(const MoTechTinyHost *host) {
    constexpr size_t READS = 1024;
    const uint64_t start = host->now_ns();
    for (size_t i = 1; i < READS; i++) {
        (void)host->now_ns();
    }
    const uint64_t spent = host->now_ns() - start;
    return (double)spent / (double)READS;
}

/* Takes the reads of the clock out of the stages. A read also holds up the work around it, so the
 * stages are then brought down to the processor time of the frames when they go over it. */
static void fit_stages(const Work *work, MoTechTinyNumbers *out) {
    double total = 0.0;
    out->stage_count = work->run->stage_count;
    for (size_t i = 0; i < out->stage_count; i++) {
        const double reads = work->read_ns * (double)work->stages.reads[i];
        out->stage_ms[i] = fmax((double)work->stages.ns[i] - reads, 0.0);
        total += out->stage_ms[i];
    }
    const double scale = total > (double)work->cpu ? (double)work->cpu / total : 1.0;
    for (size_t i = 0; i < out->stage_count; i++) {
        out->stage_ms[i] *= scale / (double)out->frames / NS_A_MS;
    }
}

/* Keeps what a measured frame took. */
static void keep_frame(Work *work, uint32_t frame, uint64_t drawn) {
    const MoTechTinyScene *scene = work->scene;
    const uint64_t spent = scene->frame_ns != nullptr ? scene->frame_ns(scene->self) : drawn;
    work->frame_ns[frame - work->run->warm] = spent > 0 ? spent : 1u;
    if (scene->gpu_ns != nullptr) {
        work->gpu += scene->gpu_ns(scene->self);
    }
    if (work->run->stage_count > 0) {
        scene->add_stages(scene->self, &work->stages);
    }
}

/* Draws one frame, times it and keeps its times when it is past the warm ones. */
static bool draw_frame(Work *work, uint32_t frame) {
    const uint64_t cpu_start = work->host->cpu_ns();
    const uint64_t start = work->host->now_ns();
    work->pixels = work->scene->draw(work->scene->self, frame);
    if (work->pixels == nullptr) {
        return false;
    }
    const uint64_t drawn = work->host->now_ns() - start;
    if (frame >= work->run->warm) {
        work->cpu += work->host->cpu_ns() - cpu_start;
        keep_frame(work, frame, drawn);
    }
    return true;
}

/* Reads what the host and the renderer can tell beside the times of the frames. */
static void read_extras(const Work *work, MoTechTinyNumbers *out) {
    const MoTechTinyHost *host = work->host;
    out->has_gpu = work->scene->gpu_ns != nullptr;
    out->gpu_ms = (double)work->gpu / (double)out->frames / NS_A_MS;
    out->has_peak = host->peak_bytes != nullptr;
    if (out->has_peak) {
        const uint64_t peak = host->peak_bytes();
        out->peak_mib = (double)peak / BYTES_A_MIB;
    }
    out->has_load = host->load != nullptr;
    if (out->has_load) {
        out->load = host->load();
    }
    out->cpu_budget_ms = work->run->cpu_budget_ms;
    out->within_budget = out->cpu_budget_ms > 0.0 && out->cpu_ms <= out->cpu_budget_ms;
}

/* Draws every frame of a run. */
static bool draw_frames(Work *work, MoTechTinyResult *out) {
    const MoTechTinyRun *run = work->run;
    const size_t pixels = (size_t)run->width * run->height;
    for (uint32_t frame = 0; frame < run->frames; frame++) {
        if (!draw_frame(work, frame)) {
            return false;
        }
        if (frame == 0 || frame + 1u == run->frames) {
            out->pictures = motech_pixels_hash(out->pictures, work->pixels, pixels);
        }
    }
    const size_t count = run->frames - run->warm;
    if (!motech_tiny_sum(work->frame_ns, count, &out->numbers)) {
        return false;
    }
    out->triangles = work->scene->triangles(work->scene->self);
    out->numbers.cpu_ms = (double)work->cpu / (double)count / NS_A_MS;
    fit_stages(work, &out->numbers);
    read_extras(work, &out->numbers);
    return true;
}

static bool host_whole(const MoTechTinyHost *host) {
    return host->now_ns != nullptr && host->cpu_ns != nullptr;
}

static bool scene_whole(const MoTechTinyScene *scene, size_t stage_count) {
    const bool drawn = scene->draw != nullptr && scene->triangles != nullptr;
    return drawn && (stage_count == 0 || scene->add_stages != nullptr);
}

static bool run_accepted(const MoTechTinyRun *run) {
    const bool sized = run->width > 0 && run->height > 0;
    const bool counted = run->frames > run->warm && run->stage_count <= MOTECH_TINY_STAGES_MOST;
    return sized && counted && run->cpu_budget_ms >= 0.0;
}

bool motech_tiny_run(const MoTechTinyRun *run, const MoTechTinyHost *host,
                     const MoTechTinyScene *scene, const MoTechTinySink *sink,
                     MoTechTinyResult *out) {
    if (run == nullptr || host == nullptr || scene == nullptr || out == nullptr) {
        return false;
    }
    *out = (MoTechTinyResult){.pictures = MOTECH_PIXELS_HASH};
    if (!run_accepted(run) || !host_whole(host) || !scene_whole(scene, run->stage_count)) {
        return false;
    }
    Work work = {.run = run, .host = host, .scene = scene};
    work.frame_ns = calloc(run->frames - run->warm, sizeof *work.frame_ns);
    if (work.frame_ns == nullptr) {
        return false;
    }
    if (run->stage_count > 0) {
        work.read_ns = time_read(host);
    }
    bool done = draw_frames(&work, out);
    free(work.frame_ns);
    if (done && sink != nullptr) {
        done = sink->take(sink->self, work.pixels, run->width, run->height);
    }
    return done;
}

/* True when every measured stage has a name. */
static bool stages_named(const MoTechTinyNumbers *numbers, const char *const *names) {
    if (numbers->stage_count > MOTECH_TINY_STAGES_MOST) {
        return false;
    }
    for (size_t i = 0; i < numbers->stage_count; i++) {
        if (names == nullptr || names[i] == nullptr) {
            return false;
        }
    }
    return true;
}

/* A text that grows in a buffer of the caller and remembers that it did not fit. */
typedef struct Text {
    char *at;
    size_t cap, used;
    bool whole;
} Text;

/* Adds a piece to a text, unless an earlier one did not fit. */
[[gnu::format(MOTECH_PRINTF_RULES, 2, 3)]] static void add(Text *text, const char *format, ...) {
    if (!text->whole) {
        return;
    }
    const size_t room = text->cap - text->used;
    va_list values;
    va_start(values, format);
    const int written = vsnprintf(text->at + text->used, room, format, values);
    va_end(values);
    text->whole = written >= 0 && (size_t)written < room;
    if (text->whole) {
        text->used += (size_t)written;
    }
}

/* Adds a number to the line, or that nothing measured it. */
static void add_optional(Text *text, const char *name, bool measured, int digits, double value) {
    if (measured) {
        add(text, " %s=%.*f", name, digits, value);
    } else {
        add(text, " %s=unavailable", name);
    }
}

/* Writes the line of the stages. */
static void report_stages(Text *text, const MoTechTinyNumbers *numbers, const char *const *names) {
    add(text, "stages_ms:");
    for (size_t i = 0; i < numbers->stage_count; i++) {
        add(text, " %s=%.3f", names[i], numbers->stage_ms[i]);
    }
    add(text, "\n");
}

bool motech_tiny_report(const MoTechTinyNumbers *numbers, const char *const *stage_names,
                        char *text, size_t cap) {
    const bool given = numbers != nullptr && text != nullptr && cap > 0;
    if (!given || !stages_named(numbers, stage_names)) {
        return false;
    }
    const MoTechTinyNumbers *n = numbers;
    Text out = {.at = text, .cap = cap, .whole = true};
    add(&out,
        "benchmark: frames=%zu min_fps=%.2f average_fps=%.2f low1_fps=%.2f "
        "frame_ms p50=%.3f p95=%.3f p99=%.3f cpu_ms=%.3f",
        n->frames, n->least_fps, n->average_fps, n->low_fps, n->p50_ms, n->p95_ms, n->p99_ms,
        n->cpu_ms);
    add_optional(&out, "gpu_ms", n->has_gpu, 3, n->gpu_ms);
    add_optional(&out, "peak_ram_mib", n->has_peak, 2, n->peak_mib);
    add_optional(&out, "load", n->has_load, 2, n->load);
    if (n->cpu_budget_ms > 0.0) {
        add(&out, " cpu_budget_ms=%.3f budget=%s", n->cpu_budget_ms,
            n->within_budget ? "pass" : "fail");
    }
    add(&out, "\n");
    if (n->stage_count > 0) {
        report_stages(&out, n, stage_names);
    }
    return out.whole;
}
