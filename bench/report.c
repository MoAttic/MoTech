#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "bench.h"

/** The version of the report. A reader refuses one it does not know. */
constexpr int SCHEMA = 2;
constexpr size_t TEXT = 256;

/** Prints a text as a JSON string. */
static void print_text(const char *text) {
    (void)putchar('"');
    for (const char *c = text; *c; c++) {
        if ((unsigned char)*c < ' ') {
            continue;
        }
        if (*c == '"' || *c == '\\') {
            (void)putchar('\\');
        }
        (void)putchar(*c);
    }
    (void)putchar('"');
}

/** Prints a line of /proc as a JSON string, or null when the machine has none. */
static void print_proc(const char *path, const char *key) {
    char text[TEXT];
    if (bench_proc_line(path, key, text, sizeof text)) {
        print_text(text);
    } else {
        (void)printf("null");
    }
}

void bench_report_begin(bool smoke, const char *commit) {
    (void)printf("{\n  \"schema\": %d,\n  \"mode\": \"%s\",\n  \"commit\": ", SCHEMA,
                 smoke ? "smoke" : "bench");
    print_text(commit);
    (void)printf(",\n  \"compiler\": ");
    print_text(__VERSION__);
    (void)printf(",\n  \"build_type\": ");
    print_text(MOTECH_BENCH_BUILD_TYPE);
    (void)printf(",\n  \"bounds_traps\": %s,\n  \"cpu\": ", MOTECH_BENCH_TRAPS ? "true" : "false");
    print_proc("/proc/cpuinfo", "model name");
    (void)printf(",\n  \"cpus\": %ld,\n  \"load_average\": ", sysconf(_SC_NPROCESSORS_ONLN));
    print_proc("/proc/loadavg", "");
    (void)printf(",\n  \"loads\": [");
}

/** Prints the frame budget of a load and its verdict, or null for both when it has no target. */
static void print_budget(const BenchResult *result) {
    if (result->load->budget_hz == 0) {
        (void)printf("     \"budget_us\": null, \"budget\": null,\n");
        return;
    }
    (void)printf("     \"budget_us\": %.3f, \"budget\": \"%s\",\n", result->budget_us,
                 result->within_budget ? "pass" : "fail");
}

void bench_report_result(const BenchResult *result, bool first) {
    const BenchLoad *load = result->load;
    (void)printf("%s\n    {\"name\": \"%s\", \"threads\": %" PRIu32 ", \"steps\": %" PRIu32
                 ", \"rounds\": %" PRIu32 ",\n",
                 first ? "" : ",", load->name, load->threads, result->steps, result->rounds);
    (void)printf("     \"mean_us\": %.3f, \"p50_us\": %.3f, \"p95_us\": %.3f, \"worst_us\": %.3f, "
                 "\"cpu_us\": %.3f,\n",
                 result->mean_us, result->p50_us, result->p95_us, result->worst_us, result->cpu_us);
    print_budget(result);
    (void)printf("     \"rss_before_kib\": %" PRIu64 ", \"rss_peak_kib\": %" PRIu64
                 ", \"digest\": \"%016" PRIx64 "\",\n     \"counters\": {",
                 result->rss_before_kib, result->rss_peak_kib, result->facts.digest);
    for (size_t i = 0; i < BENCH_COUNTERS && result->facts.counters[i].name; i++) {
        (void)printf("%s\"%s\": %" PRIu64, i == 0 ? "" : ", ", result->facts.counters[i].name,
                     result->facts.counters[i].value);
    }
    (void)printf("}}");
}

void bench_report_end(void) {
    (void)printf("\n  ]\n}\n");
}
