#include "internal.h"

#include <inttypes.h>
#include <string.h>

constexpr uint64_t NS_PER_SECOND = 1000000000;

/** The names of the counters, in the order of MoTechProfileCounter. */
static const char *const COUNTER_NAMES[MOTECH_PROFILE_COUNTER_COUNT] = {
    "motech_gpu_draws",
    "motech_gpu_vertices",
    "motech_gpu_indices",
    "motech_gpu_passes",
    "motech_gpu_clears",
    "motech_gpu_copies",
    "motech_gpu_readbacks",
    "motech_gpu_pipeline_changes",
    "motech_gpu_pipeline_creates",
    "motech_gpu_texture_binds",
    "motech_gpu_target_binds",
    "motech_gpu_uniform_bytes",
    "motech_gpu_vertex_bytes",
    "motech_gpu_texture_bytes",
    "motech_gpu_shader_creates",
    "motech_gpu_cold_compiles",
    "motech_gpu_warm_compiles",
    "motech_gpu_cold_compile_nanoseconds",
    "motech_gpu_warm_compile_nanoseconds"};

/** Ends a sample with nanoseconds as exact seconds. */
static void write_seconds(FILE *out, uint64_t ns) {
    (void)fprintf(out, " %" PRIu64 ".%09" PRIu64 "\n", ns / NS_PER_SECOND, ns % NS_PER_SECOND);
}

/** Opens a sample with the labels of a site and leaves the braces open. */
static void begin_site(FILE *out, const char *name, const MoTechProfileSite *site) {
    (void)fprintf(out, "%s{zone=\"", name);
    mp_write_text(out, site->name);
    (void)fprintf(out, "\",owner=\"%s\",site=\"", mp_tag_name(site->tag));
    mp_write_text(out, mp_base_name(site->file));
    (void)fprintf(out, ":%" PRIu32 "\"", site->line);
}

/** The rows of the sites, one for each set of labels. */
static MpSiteTotals g_series[MP_SITES];

/** True when two texts are written alike. */
static bool same_text(const char *a, const char *b) {
    while (*a && *b && mp_printed(*a) == mp_printed(*b)) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

/** True when two sites write the same labels, as one zone of an inline function in two units. */
static bool same_labels(const MoTechProfileSite *a, const MoTechProfileSite *b) {
    bool owned = a->line == b->line && strcmp(mp_tag_name(a->tag), mp_tag_name(b->tag)) == 0;
    return owned && same_text(a->name, b->name) &&
           same_text(mp_base_name(a->file), mp_base_name(b->file));
}

/** Adds one total to another. */
static void sum_into(_Atomic uint64_t *into, const _Atomic uint64_t *from) {
    atomic_fetch_add(into, atomic_load(from));
}

/** Keeps the larger of two values. */
static void larger_into(_Atomic uint64_t *into, const _Atomic uint64_t *from) {
    uint64_t value = atomic_load(from);
    if (value > atomic_load(into)) {
        atomic_store(into, value);
    }
}

/** Folds a row into a series. A gauge takes the larger value, since sites may share an arena. */
static void fold(MpSiteTotals *into, const MpSiteTotals *from) {
    sum_into(&into->count, &from->count);
    sum_into(&into->wall_ns, &from->wall_ns);
    sum_into(&into->self_ns, &from->self_ns);
    sum_into(&into->cpu_ns, &from->cpu_ns);
    larger_into(&into->max_ns, &from->max_ns);
    for (uint32_t i = 0; i <= MP_BUCKETS; i++) {
        sum_into(&into->buckets[i], &from->buckets[i]);
    }
    sum_into(&into->reports, &from->reports);
    larger_into(&into->used, &from->used);
    larger_into(&into->peak, &from->peak);
    larger_into(&into->capacity, &from->capacity);
    sum_into(&into->passes, &from->passes);
    sum_into(&into->gpu_ns, &from->gpu_ns);
    larger_into(&into->gpu_max_ns, &from->gpu_max_ns);
}

/** Builds the series from the rows of the run, in the order of the rows. */
static void merge_sites(void) {
    const MpSiteTotals *rows = mp_sites();
    uint32_t series = 0;
    memset(g_series, 0, sizeof g_series);
    for (uint32_t i = 0; i < MP_SITES; i++) {
        const MoTechProfileSite *site = atomic_load(&rows[i].site);
        if (!site) {
            continue;
        }
        uint32_t at = 0;
        while (at < series && !same_labels(atomic_load(&g_series[at].site), site)) {
            at++;
        }
        if (at == series) {
            atomic_store(&g_series[series++].site, site);
        }
        fold(&g_series[at], &rows[i]);
    }
}

/** One duration total of every zone. */
typedef struct ZoneMetric {
    const char *family;
    const char *sample;
    const char *type;
    size_t count; /* the total that is 0 for a site without this metric */
    size_t offset;
} ZoneMetric;

/** The metric type of a total that only rises. */
static const char COUNTER_TYPE[] = "counter";
/** The metric type of a value that stands for itself. */
static const char GAUGE_TYPE[] = "gauge";

/** The duration totals, each in a family of its own. */
static const ZoneMetric ZONE_METRICS[] = {
    {"motech_zone_self_seconds", "motech_zone_self_seconds_total", COUNTER_TYPE,
     offsetof(MpSiteTotals, count), offsetof(MpSiteTotals, self_ns)},
    {"motech_zone_cpu_seconds", "motech_zone_cpu_seconds_total", COUNTER_TYPE,
     offsetof(MpSiteTotals, count), offsetof(MpSiteTotals, cpu_ns)},
    {"motech_zone_max_seconds", "motech_zone_max_seconds", GAUGE_TYPE,
     offsetof(MpSiteTotals, count), offsetof(MpSiteTotals, max_ns)},
    {"motech_gpu_pass_seconds", "motech_gpu_pass_seconds_total", COUNTER_TYPE,
     offsetof(MpSiteTotals, passes), offsetof(MpSiteTotals, gpu_ns)},
    {"motech_gpu_pass_max_seconds", "motech_gpu_pass_max_seconds", GAUGE_TYPE,
     offsetof(MpSiteTotals, passes), offsetof(MpSiteTotals, gpu_max_ns)}};

/** Reads one total of a row. */
static uint64_t total_at(const MpSiteTotals *row, size_t offset) {
    const char *bytes = (const char *)row;
    return atomic_load((const _Atomic uint64_t *)(const void *)(bytes + offset));
}

/** Writes the histogram of one zone. */
static void write_histogram(FILE *out, const MoTechProfileSite *site, const MpSiteTotals *row) {
    uint64_t below = 0;
    for (uint32_t i = 0; i < MP_BUCKETS; i++) {
        below += atomic_load(&row->buckets[i]);
        begin_site(out, "motech_zone_seconds_bucket", site);
        (void)fprintf(out, ",le=\"%.6f\"} %" PRIu64 "\n",
                      (double)(MP_FIRST_BOUND_NS << i) / (double)NS_PER_SECOND, below);
    }
    begin_site(out, "motech_zone_seconds_bucket", site);
    (void)fprintf(out, ",le=\"+Inf\"} %" PRIu64 "\n", atomic_load(&row->count));
    begin_site(out, "motech_zone_seconds_sum", site);
    (void)fputc('}', out);
    write_seconds(out, atomic_load(&row->wall_ns));
    begin_site(out, "motech_zone_seconds_count", site);
    (void)fprintf(out, "} %" PRIu64 "\n", atomic_load(&row->count));
}

/** Writes the durations of every zone. */
static void write_zones(FILE *out) {
    const MpSiteTotals *rows = g_series;
    (void)fputs("# TYPE motech_zone_seconds histogram\n", out);
    for (uint32_t i = 0; i < MP_SITES; i++) {
        const MoTechProfileSite *site = atomic_load(&rows[i].site);
        if (site && atomic_load(&rows[i].count) > 0) {
            write_histogram(out, site, &rows[i]);
        }
    }
    for (size_t m = 0; m < sizeof ZONE_METRICS / sizeof ZONE_METRICS[0]; m++) {
        const ZoneMetric *metric = &ZONE_METRICS[m];
        (void)fprintf(out, "# TYPE %s %s\n", metric->family, metric->type);
        for (uint32_t i = 0; i < MP_SITES; i++) {
            const MoTechProfileSite *site = atomic_load(&rows[i].site);
            if (site && total_at(&rows[i], metric->count) > 0) {
                begin_site(out, metric->sample, site);
                (void)fputc('}', out);
                write_seconds(out, total_at(&rows[i], metric->offset));
            }
        }
    }
}

/** Writes one gauge of every arena. */
static void write_arenas(FILE *out, const char *name, size_t offset) {
    const MpSiteTotals *rows = g_series;
    (void)fprintf(out, "# TYPE %s gauge\n", name);
    for (uint32_t i = 0; i < MP_SITES; i++) {
        const MoTechProfileSite *site = atomic_load(&rows[i].site);
        if (site && atomic_load(&rows[i].reports) > 0) {
            begin_site(out, name, site);
            (void)fprintf(out, "} %" PRIu64 "\n", total_at(&rows[i], offset));
        }
    }
}

/** One total of the heap of every owner. */
static void write_heap(FILE *out, const char *family, bool sums, size_t offset) {
    const MpHeapTotals *heap = mp_heap_totals();
    (void)fprintf(out, "# TYPE %s %s\n", family, sums ? "counter" : "gauge");
    for (uint32_t tag = 0; tag < MOTECH_PROFILE_TAG_COUNT; tag++) {
        const char *row = (const char *)&heap->tags[tag];
        (void)fprintf(out, "%s%s{owner=\"%s\"} %" PRIu64 "\n", family, sums ? "_total" : "",
                      mp_tag_name(tag),
                      atomic_load((const _Atomic uint64_t *)(const void *)(row + offset)));
    }
}

/** Writes one counter without labels. */
static void write_counter(FILE *out, const char *family, uint64_t value) {
    (void)fprintf(out, "# TYPE %s counter\n%s_total %" PRIu64 "\n", family, family, value);
}

/** Writes what the threads waited for each other. */
static void write_lock_counters(FILE *out) {
    const MpLock *rows = mp_locks();
    uint64_t waits = 0;
    uint64_t handoffs = 0;
    for (uint32_t i = 0; i < MP_LOCKS; i++) {
        waits += atomic_load(&rows[i].waits);
        handoffs += atomic_load(&rows[i].handoffs);
    }
    write_counter(out, "motech_lock_free", mp_free_locks());
    write_counter(out, "motech_lock_waits", waits);
    write_counter(out, "motech_handoffs", handoffs);
}

void mp_write_metrics(FILE *out, const char *product) {
    const MpHeapTotals *heap = mp_heap_totals();
    (void)fputs("# TYPE target info\ntarget_info{service_name=\"", out);
    mp_write_text(out, product);
    (void)fputs("\"} 1\n", out);
    write_counter(out, "motech_frames", mp_frame_count());
    for (uint32_t i = 0; i < MOTECH_PROFILE_COUNTER_COUNT; i++) {
        write_counter(out, COUNTER_NAMES[i], mp_counter(i));
    }
    write_lock_counters(out);
    merge_sites();
    write_zones(out);
    write_arenas(out, "motech_arena_used_bytes", offsetof(MpSiteTotals, used));
    write_arenas(out, "motech_arena_peak_bytes", offsetof(MpSiteTotals, peak));
    write_arenas(out, "motech_arena_capacity_bytes", offsetof(MpSiteTotals, capacity));
    write_heap(out, "motech_heap_live_bytes", false, offsetof(MpHeapTag, live_bytes));
    write_heap(out, "motech_heap_peak_bytes", false, offsetof(MpHeapTag, peak_bytes));
    write_heap(out, "motech_heap_allocations", true, offsetof(MpHeapTag, allocations));
    write_heap(out, "motech_heap_allocated_bytes", true, offsetof(MpHeapTag, allocated_bytes));
    write_heap(out, "motech_heap_frees", true, offsetof(MpHeapTag, frees));
    write_counter(out, "motech_heap_foreign_frees", atomic_load(&heap->foreign_frees));
    write_counter(out, "motech_heap_reused", atomic_load(&heap->reused));
    write_counter(out, "motech_heap_lost", atomic_load(&heap->lost));
    write_counter(out, "motech_profiler_lost", mp_lost());
    (void)fputs("# EOF\n", out);
}
