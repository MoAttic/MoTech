#include "gd_tidy.h"

#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_text.h"

/** Rule id for a clang-tidy report that cannot be trusted. */
static const char *const RULE_REPORT = "tidy.report-invalid";

/** Name that findings about the report itself carry in place of a path. */
static const char *const GD_REPORT = "clang-tidy report";

/** Start of the baseline rules whose findings only the analyzer makes. */
static const char *const GD_ANALYZER_RULES = "tidy.clang-analyzer-";

/** The modes of a run and what each of them covers. */
static const struct {
    const char *name;
    bool full;
    bool analyzer;
} GD_TIDY_MODES[] = {{"fast", false, false}, {"changed", false, true}, {"full", true, true}};

/** Gives the text after the first word of a line when that word is the wanted one. */
static bool gd_line_after(GdSpan line, const char *word, GdSpan *rest) {
    size_t len = strlen(word);
    if (!gd_span_starts(line, word) || line.len <= len || line.ptr[len] != ' ') {
        return false;
    }
    *rest = gd_span_trim((GdSpan){.ptr = line.ptr + len, .len = line.len - len});
    return true;
}

/** Copies a span into a string of a fixed capacity. */
static void gd_span_copy(char *out, size_t cap, GdSpan span) {
    size_t len = span.len < cap - 1 ? span.len : cap - 1;
    memcpy(out, span.ptr, len);
    out[len] = '\0';
}

/** Reads a positive number that ends at a colon and moves past it, or returns zero. */
static int gd_take_place(GdSpan line, size_t *pos) {
    enum { GD_TENS = 10, GD_PLACE_LIMIT = 100000000 };
    int value = 0;
    size_t at = *pos;
    while (at < line.len && gd_is_digit(line.ptr[at]) && value < GD_PLACE_LIMIT) {
        value = value * GD_TENS + (line.ptr[at] - '0');
        at++;
    }
    if (at == *pos || at >= line.len || line.ptr[at] != ':') {
        return 0;
    }
    *pos = at + 1;
    return value;
}

/** Finds the path, the line and the column that a finding of clang-tidy starts with. */
static bool gd_tidy_place(GdSpan line, GdFinding *item, GdSpan *rest) {
    for (size_t i = 1; i < line.len; i++) {
        size_t at = i + 1;
        if (line.ptr[i] != ':') {
            continue;
        }
        int number = gd_take_place(line, &at);
        int column = number > 0 ? gd_take_place(line, &at) : 0;
        if (column > 0) {
            gd_span_copy(item->path, sizeof item->path, (GdSpan){.ptr = line.ptr, .len = i});
            item->line = number;
            *rest = gd_span_trim((GdSpan){.ptr = line.ptr + at, .len = line.len - at});
            return true;
        }
    }
    return false;
}

/** Reads the check in the brackets at the end of a finding, the first when it lists several. */
static bool gd_tidy_rule(GdSpan message, GdFinding *item) {
    if (message.len == 0 || message.ptr[message.len - 1] != ']') {
        return false;
    }
    size_t open = message.len - 1;
    while (open > 0 && message.ptr[open] != '[') {
        open--;
    }
    size_t end = open + 1;
    while (message.ptr[end] != ']' && message.ptr[end] != ',') {
        end++;
    }
    GdBuf rule = {.data = nullptr, .len = 0, .cap = 0};
    gd_buf_addf(&rule, "%s%.*s", GD_TIDY_FAMILY, (int)(end - open - 1), message.ptr + open + 1);
    gd_copy(item->rule, sizeof item->rule, rule.data);
    gd_buf_free(&rule);
    gd_span_copy(item->message, sizeof item->message,
                 gd_span_trim((GdSpan){.ptr = message.ptr, .len = open}));
    return end > open + 1;
}

/** Adds a finding once, since every file that includes a header repeats the findings in it. */
static void gd_tidy_add(GdVec *found, const GdFinding *item) {
    for (size_t i = 0; i < found->count; i++) {
        const GdFinding *have = gd_vec_at(found, i);
        bool placed = have->line == item->line && strcmp(have->rule, item->rule) == 0 &&
                      strcmp(have->path, item->path) == 0;
        if (placed && strcmp(have->message, item->message) == 0) {
            return;
        }
    }
    *(GdFinding *)gd_vec_push(found) = *item;
}

/** Reads one line of clang-tidy output. A note, a code excerpt or a count is no finding. */
static void gd_tidy_line(GdSpan line, GdVec *found) {
    GdFinding item = {.line = 0, .debt = 1};
    GdSpan rest;
    GdSpan message;
    if (!gd_tidy_place(line, &item, &rest)) {
        return;
    }
    bool said =
        gd_line_after(rest, "warning:", &message) || gd_line_after(rest, "error:", &message);
    if (said && gd_tidy_rule(message, &item)) {
        gd_tidy_add(found, &item);
    }
}

/** Sets what a run covers from the name of its mode. */
static bool gd_tidy_mode(GdSpan name, GdTidyRun *run) {
    for (size_t i = 0; i < sizeof GD_TIDY_MODES / sizeof GD_TIDY_MODES[0]; i++) {
        if (gd_span_is(name, GD_TIDY_MODES[i].name)) {
            run->full = GD_TIDY_MODES[i].full;
            run->analyzer = GD_TIDY_MODES[i].analyzer;
            return true;
        }
    }
    return false;
}

bool gd_tidy_parse(const char *text, size_t len, GdTidyRun *run, GdVec *out) {
    *run = (GdTidyRun){.files = gd_list_make(), .found = gd_vec_make(sizeof(GdFinding))};
    GdSite site = {.rule = RULE_REPORT, .path = GD_REPORT, .line = 1};
    size_t pos = 0;
    GdSpan line;
    GdSpan rest;
    if (!gd_next_line(text, len, &pos, &line) || !gd_line_after(line, "tidy-run", &rest) ||
        !gd_tidy_mode(rest, run)) {
        gd_report(out, site, "expected tidy-run fast, changed or full");
        return false;
    }
    while (gd_next_line(text, len, &pos, &line)) {
        if (gd_line_after(line, "tidy-file", &rest)) {
            char path[GD_PATH_CAP];
            gd_span_copy(path, sizeof path, rest);
            gd_list_add(&run->files, path);
        } else {
            gd_tidy_line(gd_span_trim(line), &run->found);
        }
    }
    if (run->files.count == 0) {
        gd_report(out, site, "names no checked file");
    }
    return run->files.count > 0;
}

void gd_tidy_free(GdTidyRun *run) {
    gd_list_free(&run->files);
    gd_vec_free(&run->found);
}

/** True when the run would have seen every finding that a baseline line allows. */
static bool gd_tidy_saw(const GdTidyRun *run, const GdBaseEntry *entry) {
    if (run->full) {
        return true;
    }
    bool ran = run->analyzer || !gd_starts_with(entry->rule, GD_ANALYZER_RULES);
    return ran && gd_list_has(&run->files, entry->path);
}

void gd_tidy_check(const GdCtx *ctx, const GdTidyRun *run, GdVec *out) {
    GdVec allowed = gd_vec_make(sizeof(GdBaseEntry));
    if (gd_baseline_load(ctx->tree, ctx->cfg, &allowed, out)) {
        gd_baseline_keep(&allowed, GD_DEBT_TIDY);
        GdVec seen = gd_vec_make(sizeof(GdBaseEntry));
        for (size_t i = 0; i < allowed.count; i++) {
            const GdBaseEntry *entry = gd_vec_at(&allowed, i);
            if (gd_tidy_saw(run, entry)) {
                *(GdBaseEntry *)gd_vec_push(&seen) = *entry;
            }
        }
        gd_baseline_excess(&run->found, &allowed, out);
        gd_baseline_stale(&run->found, &seen, gd_cfg_one(ctx->cfg, GD_KEY_BASELINE), out);
        gd_vec_free(&seen);
    }
    gd_vec_free(&allowed);
}
