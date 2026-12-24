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
        if (gd_next_number(rest, &next, &divisor) &&
            (gd_token_with(divisor, "60.", true) || gd_span_is(divisor, "60"))) {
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
        if (!gd_is_word(text.ptr[i]) || (i > 0 && gd_is_word(text.ptr[i - 1]))) {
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

/** Returns the end of the statement that holds offset from, the next semicolon or the end. */
static size_t gd_statement_end(GdSpan text, size_t from) {
    while (from < text.len && text.ptr[from] != ';') {
        from++;
    }
    return from;
}

/** Matches a clamp call and a retrace word in one statement, in either order. */
static bool gd_retrace_clamp(GdSpan lower, GdSpan *match) {
    size_t paren = gd_find_clamp(lower, 0);
    size_t word = gd_find_text(lower, GD_RETRACE);
    if (paren < lower.len && word < lower.len) {
        bool after = word > paren && word < gd_statement_end(lower, paren);
        bool before = word < paren && gd_statement_end(lower, word) > paren;
        if (after || before) {
            *match = (GdSpan){.ptr = lower.ptr + (word < paren ? word : paren), .len = 1};
            return true;
        }
    }
    return false;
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
        bool starts =
            gd_span_starts((GdSpan){.ptr = lower.ptr + i, .len = lower.len - i}, GD_RETRACE) &&
            (i == 0 || !gd_is_word(lower.ptr[i - 1]));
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
        if (!gd_is_digit(lower.ptr[i])) {
            continue;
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
        size_t at = gd_find_text(lower, names[i]);
        if (at < lower.len && (at == 0 || !gd_is_word(lower.ptr[at - 1]))) {
            *match = (GdSpan){.ptr = lower.ptr + at, .len = strlen(names[i])};
            return true;
        }
    }
    return false;
}

/** Matches every form of a retrace floor clamp. */
static bool gd_match_retrace(GdSpan line, GdSpan lower, GdSpan *match) {
    (void)line;
    return gd_retrace_clamp(lower, match) || gd_retrace_compare(lower, match) ||
           gd_compare_retrace(lower, match) || gd_retrace_floor(lower, match);
}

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
    {GD_FAMILY_HZ, gd_match_retrace,
     "bare VI retrace floor clamp, pace by engine alpha not by a retrace count"},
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

/** Scans the lines of one file for bare timing and resolution numbers. */
static void gd_timing_file(const GdFile *file, GdVec *out) {
    char *code = gd_strip_comments(file->text, file->len);
    gd_blank_literals(code, file->len);
    char *lower = gd_lower(code, file->len);
    size_t pos = 0;
    GdSpan line;
    int number = 0;
    while (gd_next_line(code, file->len, &pos, &line)) {
        number++;
        GdSpan low = {.ptr = lower + (line.ptr - code), .len = line.len};
        bool wanted = gd_line_interesting(low);
        for (size_t i = 0; wanted && i < sizeof GD_TIMING_RULES / sizeof GD_TIMING_RULES[0]; i++) {
            GdSpan match;
            if (GD_TIMING_RULES[i].match(line, low, &match)) {
                const char *rule = GD_FAMILY_IDS[GD_TIMING_RULES[i].family];
                gd_report(out, (GdSite){.rule = rule, .path = file->path, .line = number},
                          "\"%.*s\": %s", (int)match.len, match.ptr, GD_TIMING_RULES[i].advice);
                break;
            }
        }
    }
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
