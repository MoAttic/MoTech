#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_text.h"

/** Rule id for reads of the process environment. */
static const char *const RULE_ENV = "clean.env-forbidden";

/** Rule id for comments that hold disabled code. */
static const char *const RULE_COMMENTED = "clean.commented-code";

/** Verbs that, joined with the word env, name the calls that touch the process environment. */
static const char *const GD_ENV_VERBS[] = {"get", "secure_get", "set", "put", "unset", "clear"};

/** True when a line of code reaches the process environment. */
static bool gd_line_reads_env(GdSpan line) {
    if (gd_find_text(line, "env") == line.len) {
        return false;
    }
    for (size_t i = 0; i < sizeof GD_ENV_VERBS / sizeof GD_ENV_VERBS[0]; i++) {
        char call[GD_NAME_CAP];
        int written = snprintf(call, sizeof call, "%senv", GD_ENV_VERBS[i]);
        if (written < 0 || (size_t)written >= sizeof call) {
            abort();
        }
        if (gd_find_call(line, call) < line.len) {
            return true;
        }
    }
    return gd_find_word(line, "environ") < line.len;
}

void gd_judge_env(const GdCleanFile *file, GdVec *out) {
    if (file->env_allowed) {
        return;
    }
    const GdParsed *parsed = file->parsed;
    size_t pos = 0;
    GdSpan line;
    while (gd_next_line(parsed->code, parsed->len, &pos, &line)) {
        if (gd_line_reads_env(line)) {
            size_t at = (size_t)(line.ptr - parsed->code);
            GdSite site = {
                .rule = RULE_ENV, .path = parsed->path, .line = gd_lines_of(&parsed->lines, at)};
            gd_report(out, site, "the process environment is read only in the host adapter");
        }
    }
}

/** True for a byte that opens, closes or leads a comment line. */
static bool gd_is_comment_mark(char ch) {
    return ch == '/' || ch == '*';
}

/** Reduces one comment line to its text without comment markers. */
static GdSpan gd_comment_text(GdSpan line) {
    line = gd_span_trim(line);
    while (line.len > 0 && gd_is_comment_mark(line.ptr[0])) {
        line.ptr++;
        line.len--;
    }
    while (line.len > 0 && gd_is_comment_mark(line.ptr[line.len - 1])) {
        line.len--;
    }
    return gd_span_trim(line);
}

/** True when a comment line reads like a statement or a directive of code. */
static bool gd_looks_like_code(GdSpan text) {
    if (text.len == 0) {
        return false;
    }
    char last = text.ptr[text.len - 1];
    if (gd_span_is(text, "{") || gd_span_is(text, "}")) {
        return true;
    }
    if (gd_span_starts(text, "#include") || gd_span_starts(text, "#define")) {
        return true;
    }
    bool opens_call = last == '{' && memchr(text.ptr, '(', text.len) != nullptr;
    return last == ';' || opens_call;
}

/** True when any line of a comment looks like code. */
static bool gd_comment_has_code(const char *raw, const GdComment *comment) {
    const char *body = raw + comment->begin;
    size_t len = comment->end - comment->begin;
    size_t pos = 0;
    GdSpan line;
    while (gd_next_line(body, len, &pos, &line)) {
        if (gd_looks_like_code(gd_comment_text(line))) {
            return true;
        }
    }
    return false;
}

void gd_judge_commented_code(const GdCleanFile *file, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    size_t pos = 0;
    GdComment comment;
    while (gd_next_comment(parsed->raw, parsed->len, &pos, &comment)) {
        if (!comment.doc && gd_comment_has_code(parsed->raw, &comment)) {
            GdSite site = {.rule = RULE_COMMENTED,
                           .path = parsed->path,
                           .line = gd_lines_of(&parsed->lines, comment.begin)};
            gd_report(out, site, "a comment holds disabled code, delete it");
        }
    }
}
