/* The sums and the report lines of the Pareto report. */
#include "pareto.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* One sample line, cut out of the text. A performance line takes less than half of it. */
typedef struct Line {
    char text[512];
} Line;

/* The sums while the lines are read. */
typedef struct Reading {
    ParetoWindow window;
    double picture_ms; /* the mean of each second times its pictures */
    double hz;
    double start_main, start_all, end_main, end_all;
    bool started, ended;
} Reading;

/* Reads a number at the start of text. Returns the text behind it, or nullptr without a number. */
static const char *number_at(const char *text, double *out) {
    while (*text == ' ')
        text++;
    if (*text < '0' || *text > '9')
        return nullptr;
    char *end = nullptr;
    errno = 0;
    *out = strtod(text, &end);
    return errno == 0 ? end : nullptr;
}

/* Reads the number behind a key such as " ms_avg=". */
static bool keyed(const char *line, const char *key, double *out) {
    const char *at = strstr(line, key);
    return at != nullptr && number_at(at + strlen(key), out) != nullptr;
}

/* Adds one performance line. */
static const char *add_second(Reading *reading, const char *line, double min_passes) {
    double pictures = 0, average = 0, p99 = 0, longest = 0, passes = 0, peak = 0;
    const bool whole = keyed(line, " pictures=", &pictures) && keyed(line, " ms_avg=", &average) &&
                       keyed(line, " ms_p99=", &p99) && keyed(line, " ms_max=", &longest) &&
                       keyed(line, " passes=", &passes) && keyed(line, " peak_mib=", &peak);
    if (!whole || pictures < 1)
        return "a performance line lacks a number";
    if (passes < min_passes)
        return "the program left the level inside the window";
    ParetoWindow *window = &reading->window;
    window->seconds++;
    window->pictures += (unsigned long long)pictures;
    reading->picture_ms += average * pictures;
    window->p99_ms = p99 > window->p99_ms ? p99 : window->p99_ms;
    window->max_ms = longest > window->max_ms ? longest : window->max_ms;
    window->peak_mib = peak > window->peak_mib ? peak : window->peak_mib;
    return nullptr;
}

/* Reads the two numbers of a ticks line. */
static bool two_numbers(const char *text, double *first, double *second) {
    const char *rest = number_at(text, first);
    return rest != nullptr && number_at(rest, second) != nullptr;
}

/* Adds one sample line. A line of another kind is refused. */
static const char *add_line(Reading *reading, const char *line, double min_passes) {
    ParetoWindow *window = &reading->window;
    if (strncmp(line, "perf: ", 6) == 0)
        return add_second(reading, line, min_passes);
    if (strncmp(line, "version ", 8) == 0) {
        /* A version is cut to what the report holds. */
        (void)snprintf(window->version, sizeof window->version, "%.95s", line + 8);
        return nullptr;
    }
    if (strncmp(line, "hz ", 3) == 0)
        return number_at(line + 3, &reading->hz) != nullptr ? nullptr
                                                            : "the hz line is not a number";
    if (strncmp(line, "gpu ", 4) == 0) {
        double percent = 0;
        if (number_at(line + 4, &percent) == nullptr)
            return "a gpu line is not a number";
        window->gpu_percent += percent;
        window->gpu_readings++;
        return nullptr;
    }
    if (strncmp(line, "ticks_start ", 12) == 0) {
        reading->started = two_numbers(line + 12, &reading->start_main, &reading->start_all);
        return reading->started ? nullptr : "the ticks_start line is not two numbers";
    }
    if (strncmp(line, "ticks_end ", 10) == 0) {
        reading->ended = two_numbers(line + 10, &reading->end_main, &reading->end_all);
        return reading->ended ? nullptr : "the ticks_end line is not two numbers";
    }
    return "a sample line is of no known kind";
}

/* Turns the sums into times for each picture. */
static const char *finish(Reading *reading) {
    ParetoWindow *window = &reading->window;
    if (window->seconds == 0)
        return "no performance line";
    if (window->version[0] == '\0')
        return "no version line";
    if (reading->hz <= 0 || !reading->started || !reading->ended)
        return "no processor time";
    if (reading->end_main < reading->start_main || reading->end_all < reading->start_all)
        return "the processor time went back";
    const double per_tick = 1000.0 / reading->hz / (double)window->pictures;
    window->frame_ms = reading->picture_ms / (double)window->pictures;
    window->main_cpu_ms = (reading->end_main - reading->start_main) * per_tick;
    window->cpu_ms = (reading->end_all - reading->start_all) * per_tick;
    /* A tick is coarse, so a little over the wall time is rounding. More is a broken sample. */
    if (window->main_cpu_ms > window->frame_ms * 1.1)
        return "the frame thread used more processor time than passed";
    if (window->main_cpu_ms > window->frame_ms)
        window->main_cpu_ms = window->frame_ms;
    if (window->gpu_readings > 0)
        window->gpu_percent /= (double)window->gpu_readings;
    return nullptr;
}

const char *Pareto_Sum(const char *samples, double min_passes, ParetoWindow *out) {
    Reading reading = {0};
    const char *at = samples;
    while (*at != '\0') {
        const size_t length = strcspn(at, "\n");
        Line line;
        if (length >= sizeof line.text)
            return "a sample line is too long";
        memcpy(line.text, at, length);
        line.text[length] = '\0';
        if (length > 0) {
            const char *refused = add_line(&reading, line.text, min_passes);
            if (refused != nullptr)
                return refused;
        }
        at += length + (at[length] == '\n');
    }
    const char *refused = finish(&reading);
    if (refused == nullptr)
        *out = reading.window;
    return refused;
}

/* Writes a JSON string. */
static bool write_text(FILE *stream, const char *text) {
    bool written = fputc('"', stream) != EOF;
    for (const char *at = text; written && *at != '\0'; at++) {
        const unsigned char c = (unsigned char)*at;
        if (c == '"' || c == '\\')
            written = fprintf(stream, "\\%c", c) > 0;
        else if (c < 0x20)
            written = fprintf(stream, "\\u%04x", c) > 0;
        else
            written = fputc(c, stream) != EOF;
    }
    return written && fputc('"', stream) != EOF;
}

/* Writes a number, or null for one that the target does not have. */
static bool write_optional(FILE *stream, const char *key, bool present, double value) {
    if (!present)
        return fprintf(stream, ",\"%s\":null", key) > 0;
    return fprintf(stream, ",\"%s\":%.4f", key, value) > 0;
}

/* Writes one part of the frame with what it is of the gap. */
static bool write_part(FILE *stream, const char *name, double ms, double frame_ms, double gap_ms) {
    const double share = frame_ms > 0 ? ms / frame_ms : 0;
    const double most = gap_ms > 0 ? (ms < gap_ms ? ms : gap_ms) / gap_ms : 0;
    return fprintf(stream,
                   "{\"name\":\"%s\",\"ms\":%.4f,\"over_ms\":%.4f,\"gap_share_pct\":%.1f,"
                   "\"max_win_pct\":%.1f}",
                   name, ms, share * gap_ms, gap_ms > 0 ? share * 100 : 0, most * 100) > 0;
}

/* Writes the parts of the frame, the larger one first. */
static bool write_parts(FILE *stream, const ParetoWindow *window, double gap_ms) {
    const double busy = window->main_cpu_ms;
    const double off = window->frame_ms - busy;
    const char *busy_name = "frame thread on the processor";
    const char *off_name = "frame thread off the processor: GPU wait, present and pacing";
    const bool busy_first = busy >= off;
    return fputs(",\"contributors\":[", stream) != EOF &&
           write_part(stream, busy_first ? busy_name : off_name, busy_first ? busy : off,
                      window->frame_ms, gap_ms) &&
           fputc(',', stream) != EOF &&
           write_part(stream, busy_first ? off_name : busy_name, busy_first ? off : busy,
                      window->frame_ms, gap_ms) &&
           fputc(']', stream) != EOF;
}

/* Writes the names of the target and the program. */
static bool write_head(FILE *stream, const ParetoTarget *target, const ParetoWindow *window) {
    return fputs("{\"target\":", stream) != EOF && write_text(stream, target->name) &&
           fputs(",\"guest\":", stream) != EOF && write_text(stream, target->guest) &&
           fputs(",\"status\":\"measured\",\"version\":", stream) != EOF &&
           write_text(stream, window->version) &&
           fprintf(stream, ",\"display\":\"%ux%u\",\"seconds\":%zu,\"pictures\":%llu",
                   target->width, target->height, window->seconds, window->pictures) > 0;
}

bool Pareto_Measured(FILE *stream, const ParetoTarget *target, const ParetoWindow *window) {
    const double target_ms = 1000.0 / target->fps;
    const double gap_ms = window->frame_ms > target_ms ? window->frame_ms - target_ms : 0;
    const bool cpu = target->cpu_budget_ms > 0;
    const double cpu_gap = window->cpu_ms - target->cpu_budget_ms;
    return write_head(stream, target, window) &&
           fprintf(stream,
                   ",\"fps\":%.1f,\"frame_ms\":%.4f,\"p99_ms_worst_second\":%.4f,\"max_ms\":%.4f,"
                   "\"cpu_ms_per_picture\":%.4f,\"peak_rss_mib\":%.1f,\"target_ms\":%.4f,"
                   "\"gap_ms\":%.4f,\"target_met\":%s",
                   1000.0 / window->frame_ms, window->frame_ms, window->p99_ms, window->max_ms,
                   window->cpu_ms, window->peak_mib, target_ms, gap_ms,
                   gap_ms > 0 || (cpu && cpu_gap > 0) ? "false" : "true") > 0 &&
           write_optional(stream, "gpu_busy_pct", window->gpu_readings > 0, window->gpu_percent) &&
           write_optional(stream, "cpu_budget_ms", cpu, target->cpu_budget_ms) &&
           write_optional(stream, "cpu_gap_ms", cpu, cpu_gap > 0 ? cpu_gap : 0) &&
           write_parts(stream, window, gap_ms) && fputs("}\n", stream) != EOF;
}

bool Pareto_Blocked(FILE *stream, const char *name, const char *guest, const char *reason) {
    return fputs("{\"target\":", stream) != EOF && write_text(stream, name) &&
           fputs(",\"guest\":", stream) != EOF && write_text(stream, guest) &&
           fputs(",\"status\":\"blocked\",\"reason\":", stream) != EOF &&
           write_text(stream, reason) && fputs("}\n", stream) != EOF;
}
