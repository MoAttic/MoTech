/* motech:cartridge-boundary this file names bare rates, pixel sizes and aspects on purpose */
#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_paths.h"
#include "gd_text.h"

/** A matcher reads one line, plus its lower case form, and returns the matched text if any. */
typedef bool (*GdTimingFn)(GdSpan line, GdSpan lower, GdSpan *match);

/** One timing rule: its id, its matcher and the advice that goes with a hit. */
typedef struct GdTimingRule {
    int family;
    GdTimingFn match;
    const char *advice;
} GdTimingRule;

/** Pixel sizes that are refused as bare numbers. */
static const char *const GD_RESOLUTIONS[] = {"284", "222", "320",  "240", "480",
                                             "360", "640", "1920", "1080"};

/** Words that name a clamp of a value. */
static const char *const GD_CLAMPS[] = {"max", "min", "fmax", "fmaxf", "fmin", "fminf"};

/** The word that marks a vertical retrace count. */
static const char *const GD_RETRACE = "retrace";

/** Comparison operators, longest first. */
static const char *const GD_COMPARES[] = {"<=", ">=", "<", ">"};

/** True when the tail is made of digits, or of zeros only, and then one optional float suffix. */
static bool gd_tail_ok(GdSpan tail, bool zeros_only) {
    size_t i = 0;
    while (i < tail.len && (zeros_only ? tail.ptr[i] == '0' : gd_is_digit(tail.ptr[i]))) {
        i++;
    }
    if (i < tail.len && strchr("fFlL", tail.ptr[i]) != nullptr) {
        i++;
    }
    return i == tail.len;
}

/** True when the token is the prefix followed by an acceptable tail. */
static bool gd_token_with(GdSpan token, const char *prefix, bool zeros_only) {
    size_t plen = strlen(prefix);
    return gd_span_starts(token, prefix) &&
           gd_tail_ok((GdSpan){.ptr = token.ptr + plen, .len = token.len - plen}, zeros_only);
}

/** Matches a bare tick rate of thirty or sixty. */
static bool gd_match_rate(GdSpan line, GdSpan lower, GdSpan *match) {
    size_t pos = 0;
    GdSpan token;
    (void)lower;
    while (gd_next_number(line, &pos, &token)) {
        if (gd_token_with(token, "30.", true) || gd_token_with(token, "60.", true)) {
            *match = token;
            return true;
        }
    }
    return false;
}

/** True for a divisor that spells sixty. */
static bool gd_is_sixty(GdSpan divisor) {
    return gd_token_with(divisor, "60.", true) || gd_span_is(divisor, "60");
}

/** Matches the bare frame time written as one thousand over sixty. */
static bool gd_match_frame_ratio(GdSpan line, GdSpan lower, GdSpan *match) {
    size_t pos = 0;
    GdSpan token;
    (void)lower;
    while (gd_next_number(line, &pos, &token)) {
        if (!gd_token_with(token, "1000.", true)) {
            continue;
        }
        size_t at = pos;
        while (at < line.len && gd_is_space(line.ptr[at])) {
            at++;
        }
        if (at >= line.len || line.ptr[at] != '/') {
            continue;
        }
        GdSpan rest = {.ptr = line.ptr + at + 1, .len = line.len - at - 1};
        size_t next = 0;
        GdSpan divisor;
        bool numbered = gd_next_number(rest, &next, &divisor);
        if (numbered && gd_is_sixty(divisor)) {
            *match = token;
            return true;
        }
    }
    return false;
}

/** Matches a bare frame time in milliseconds for thirty or sixty hertz. */
static bool gd_match_frame_time(GdSpan line, GdSpan lower, GdSpan *match) {
    size_t pos = 0;
    GdSpan token;
    (void)lower;
    while (gd_next_number(line, &pos, &token)) {
        if (gd_token_with(token, "16.66", false) || gd_token_with(token, "33.33", false)) {
            *match = token;
            return true;
        }
    }
    return false;
}

/** Matches a bare pixel size. */
static bool gd_match_resolution(GdSpan line, GdSpan lower, GdSpan *match) {
    size_t pos = 0;
    GdSpan token;
    (void)lower;
    while (gd_next_number(line, &pos, &token)) {
        for (size_t i = 0; i < sizeof GD_RESOLUTIONS / sizeof GD_RESOLUTIONS[0]; i++) {
            if (gd_span_is(token, GD_RESOLUTIONS[i])) {
                *match = token;
                return true;
            }
        }
    }
    return false;
}

/** Matches a bare aspect ratio. */
static bool gd_match_aspect(GdSpan line, GdSpan lower, GdSpan *match) {
    size_t pos = 0;
    GdSpan token;
    (void)lower;
    while (gd_next_number(line, &pos, &token)) {
        if (gd_token_with(token, "1.333", false) || gd_token_with(token, "1.777", false) ||
            gd_token_with(token, "2.666", false)) {
            *match = token;
            return true;
        }
    }
    return false;
}

/** True when the word names a clamp of a value. */
static bool gd_is_clamp_word(GdSpan word) {
    bool clamp = gd_span_starts(word, "clamp");
    for (size_t c = 0; !clamp && c < sizeof GD_CLAMPS / sizeof GD_CLAMPS[0]; c++) {
        clamp = gd_span_is(word, GD_CLAMPS[c]);
    }
    return clamp;
}

/** Skips blanks from pos and returns the new position. */
static size_t gd_skip_space(GdSpan text, size_t pos) {
    while (pos < text.len && gd_is_space(text.ptr[pos])) {
        pos++;
    }
    return pos;
}

/** Finds the next call of a clamp function at or after from, and returns the offset of its paren.
 */
static size_t gd_find_clamp(GdSpan text, size_t from) {
    size_t i = from;
    while (i < text.len) {
        bool inside_word = i > 0 && gd_is_word(text.ptr[i - 1]);
        if (!gd_is_word(text.ptr[i]) || inside_word) {
            i++;
            continue;
        }
        size_t end = i;
        while (end < text.len && gd_is_word(text.ptr[end])) {
            end++;
        }
        size_t at = gd_skip_space(text, end);
        if (gd_is_clamp_word((GdSpan){.ptr = text.ptr + i, .len = end - i}) && at < text.len &&
            text.ptr[at] == '(') {
            return at;
        }
        i = end;
    }
    return text.len;
}

/** Matches a clamp call and a retrace word in one statement, in either order. */
static bool gd_retrace_clamp(GdSpan statement, GdSpan *match) {
    size_t word = gd_find_text(statement, GD_RETRACE);
    if (word == statement.len || gd_find_clamp(statement, 0) == statement.len) {
        return false;
    }
    *match = (GdSpan){.ptr = statement.ptr + word, .len = strlen(GD_RETRACE)};
    return true;
}

/** Reads a comparison operator at pos and returns its width, or zero. */
static size_t gd_compare_at(GdSpan text, size_t pos) {
    for (size_t i = 0; i < sizeof GD_COMPARES / sizeof GD_COMPARES[0]; i++) {
        size_t width = strlen(GD_COMPARES[i]);
        if (pos + width <= text.len && memcmp(text.ptr + pos, GD_COMPARES[i], width) == 0) {
            return width;
        }
    }
    return 0;
}

/** Matches a retrace word compared with a number, in either order. */
static bool gd_retrace_compare(GdSpan lower, GdSpan *match) {
    for (size_t i = 0; i < lower.len; i++) {
        bool opens = i == 0 || !gd_is_word(lower.ptr[i - 1]);
        bool starts =
            gd_span_starts((GdSpan){.ptr = lower.ptr + i, .len = lower.len - i}, GD_RETRACE) &&
            opens;
        size_t at = i;
        while (starts && at < lower.len && gd_is_word(lower.ptr[at])) {
            at++;
        }
        at = gd_skip_space(lower, at);
        size_t width = starts ? gd_compare_at(lower, at) : 0;
        at = gd_skip_space(lower, at + width);
        if (width > 0 && at < lower.len && gd_is_digit(lower.ptr[at])) {
            *match = (GdSpan){.ptr = lower.ptr + i, .len = at - i + 1};
            return true;
        }
    }
    return false;
}

/** Matches a number compared with a word that holds retrace. */
static bool gd_compare_retrace(GdSpan lower, GdSpan *match) {
    for (size_t i = 0; i < lower.len; i++) {
        size_t first = i;
        while (first > 0 && gd_is_word(lower.ptr[first - 1])) {
            first--;
        }
        if (!gd_is_digit(lower.ptr[i]) || !gd_is_digit(lower.ptr[first])) {
            continue; /* the digits that end a name are no number */
        }
        size_t at = gd_skip_space(lower, i + 1);
        size_t width = gd_compare_at(lower, at);
        at = gd_skip_space(lower, at + width);
        size_t end = at;
        while (width > 0 && end < lower.len && gd_is_word(lower.ptr[end])) {
            end++;
        }
        GdSpan run = {.ptr = lower.ptr + at, .len = end - at};
        if (width > 0 && gd_find_text(run, GD_RETRACE) < run.len) {
            *match = (GdSpan){.ptr = lower.ptr + i, .len = end - i};
            return true;
        }
    }
    return false;
}

/** Matches a floor of the vertical retrace count, by name. */
static bool gd_retrace_floor(GdSpan lower, GdSpan *match) {
    static const char *const names[] = {"vi_floor", "vifloor"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        for (size_t from = 0; from < lower.len; from++) {
            GdSpan rest = {.ptr = lower.ptr + from, .len = lower.len - from};
            bool opens = from == 0 || !gd_is_word(lower.ptr[from - 1]);
            if (opens && gd_span_starts(rest, names[i])) {
                *match = (GdSpan){.ptr = rest.ptr, .len = strlen(names[i])};
                return true;
            }
        }
    }
    return false;
}

/** Matches a retrace floor by name. The forms that span a statement are judged apart. */
static bool gd_match_retrace(GdSpan line, GdSpan lower, GdSpan *match) {
    (void)line;
    return gd_retrace_floor(lower, match);
}

/** The advice for every form of a retrace floor clamp. */
static const char *const GD_RETRACE_ADVICE =
    "bare VI retrace floor clamp, pace by engine alpha not by a retrace count";

/** The timing rule families, which index the table of rule ids. */
enum { GD_FAMILY_HZ, GD_FAMILY_RESOLUTION, GD_FAMILY_ASPECT };

/** Rule ids by family. */
static const char *const GD_FAMILY_IDS[] = {"magic.hz", "magic.resolution", "magic.aspect"};

/** The timing rules in the order they are tried. */
static const GdTimingRule GD_TIMING_RULES[] = {
    {GD_FAMILY_HZ, gd_match_rate,
     "bare tick rate, read the rate from the engine (motech_engine_tick_rate)"},
    {GD_FAMILY_HZ, gd_match_frame_ratio,
     "bare 1000/60 frame time, read the step from the engine (motech_engine_fixed_dt)"},
    {GD_FAMILY_HZ, gd_match_frame_time,
     "bare frame time in milliseconds, read the step from the engine"},
    {GD_FAMILY_HZ, gd_match_retrace, "bare VI retrace floor, pace by engine alpha"},
    {GD_FAMILY_RESOLUTION, gd_match_resolution,
     "bare pixel resolution, derive sizes from the surface (motech/viewport.h)"},
    {GD_FAMILY_ASPECT, gd_match_aspect, "bare aspect ratio, derive it with motech_viewport_aspect"},
};

/** True when a line holds a digit or a retrace word, the only lines any rule can match. */
static bool gd_line_interesting(GdSpan low) {
    for (size_t i = 0; i < low.len; i++) {
        if (gd_is_digit(low.ptr[i])) {
            return true;
        }
    }
    return gd_find_text(low, GD_RETRACE) < low.len || gd_find_text(low, "floor") < low.len;
}

/** Ends each preprocessor directive with a semicolon on both sides, so it joins no statement. */
static void gd_fence_directives(char *text, size_t len) {
    size_t pos = 0;
    GdSpan line;
    bool continued = false;
    while (gd_next_line(text, len, &pos, &line)) {
        size_t start = (size_t)(line.ptr - text);
        size_t end = start + line.len;
        GdSpan body = gd_span_trim(line);
        bool opens = !continued && body.len > 0 && body.ptr[0] == '#';
        bool directive = continued || opens;
        continued = directive && body.len > 0 && body.ptr[body.len - 1] == '\\';
        if (opens && start > 0) {
            text[start - 1] = ';';
        }
        if (directive && !continued && end < len) {
            text[end] = ';';
        }
    }
}

/** Marks the lines where a statement, over as many lines as it takes, clamps a retrace count. */
static void gd_retrace_lines(const char *lower, size_t len, const GdLines *lines, bool *hit) {
    char *text = gd_xalloc(len + 1);
    memcpy(text, lower, len + 1);
    gd_fence_directives(text, len);
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        bool ends = i >= len || text[i] == ';' || text[i] == '{';
        if (!ends && text[i] != '}') {
            continue;
        }
        GdSpan statement = {.ptr = text + start, .len = i - start};
        GdSpan match;
        if (gd_retrace_clamp(statement, &match) || gd_retrace_compare(statement, &match) ||
            gd_compare_retrace(statement, &match)) {
            hit[gd_lines_of(lines, (size_t)(match.ptr - text)) - 1] = true;
        }
        start = i + 1;
    }
    free(text);
}

/** Reports the first line rule that a line matches and says whether one did. */
static bool gd_timing_line(GdSpan line, GdSpan low, GdSite site, GdVec *out) {
    if (!gd_line_interesting(low)) {
        return false;
    }
    for (size_t i = 0; i < sizeof GD_TIMING_RULES / sizeof GD_TIMING_RULES[0]; i++) {
        GdSpan match;
        if (GD_TIMING_RULES[i].match(line, low, &match)) {
            site.rule = GD_FAMILY_IDS[GD_TIMING_RULES[i].family];
            gd_report(out, site, "\"%.*s\": %s", (int)match.len, match.ptr,
                      GD_TIMING_RULES[i].advice);
            return true;
        }
    }
    return false;
}

/** Scans one file for bare timing and resolution numbers, one finding per line. */
static void gd_timing_file(const GdFile *file, GdVec *out) {
    char *code = gd_strip_comments(file->text, file->len);
    gd_blank_literals(code, file->len);
    size_t len = gd_drop_separators(code, file->len);
    char *lower = gd_lower(code, len);
    GdLines lines = gd_lines_build(lower, len);
    bool *retrace = gd_xalloc(lines.count * sizeof(bool));
    memset(retrace, 0, lines.count * sizeof(bool));
    gd_retrace_lines(lower, len, &lines, retrace);
    size_t pos = 0;
    GdSpan line;
    GdSite site = {.path = file->path, .line = 0};
    while (gd_next_line(code, len, &pos, &line)) {
        site.line++;
        GdSpan low = {.ptr = lower + (line.ptr - code), .len = line.len};
        if (!gd_timing_line(line, low, site, out) && retrace[site.line - 1]) {
            site.rule = GD_FAMILY_IDS[GD_FAMILY_HZ];
            gd_report(out, site, "\"%s\": %s", GD_RETRACE, GD_RETRACE_ADVICE);
        }
    }
    free(retrace);
    gd_lines_free(&lines);
    free(lower);
    free(code);
}

size_t gd_check_timing(const GdCtx *ctx, GdVec *out) {
    const char *marker = gd_cfg_one(ctx->cfg, GD_KEY_BOUNDARY);
    const GdVec *skip = gd_cfg_list(ctx->cfg, GD_KEY_SKIP_DIRS);
    bool cpp = gd_cfg_cpp(ctx->cfg);
    size_t scanned = 0;
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        bool wanted = gd_is_source_ext(file->path, cpp) && !gd_is_skipped(file->path, skip) &&
                      !gd_is_fixture(file->path);
        GdSpan text = {.ptr = file->text, .len = file->len};
        if (wanted && gd_find_text(text, marker) == text.len) {
            scanned++;
            gd_timing_file(file, out);
        }
    }
    return scanned;
}
