#include "gd_code.h"

#include <string.h>

char *gd_strip_code(const char *text, size_t len) {
    char *code = gd_strip_comments(text, len);
    gd_blank_literals(code, len);
    return code;
}

/** True for a byte that separates tokens in code, a macro line continuation included. */
static bool gd_is_gap(char ch) {
    return gd_is_space(ch) || ch == '\\';
}

bool gd_next_identifier(GdSpan code, size_t *pos, GdSpan *word) {
    size_t begin = *pos;
    while (begin < code.len && !gd_is_word(code.ptr[begin])) {
        begin++;
    }
    size_t end = begin;
    while (end < code.len && gd_is_word(code.ptr[end])) {
        end++;
    }
    *pos = end;
    *word = (GdSpan){.ptr = code.ptr + begin, .len = end - begin};
    return end > begin;
}

size_t gd_code_skip_blank(GdSpan code, size_t at) {
    while (at < code.len && gd_is_gap(code.ptr[at])) {
        at++;
    }
    return at;
}

bool gd_code_take(GdSpan code, size_t *at, const char *token) {
    size_t from = gd_code_skip_blank(code, *at);
    size_t len = strlen(token);
    if (from + len > code.len || memcmp(code.ptr + from, token, len) != 0) {
        return false;
    }
    *at = from + len;
    return true;
}

/** Returns where the last token before the position ends. */
static size_t gd_token_end_before(GdSpan code, size_t at) {
    while (at > 0 && gd_is_gap(code.ptr[at - 1])) {
        at--;
    }
    return at;
}

bool gd_code_take_back(GdSpan code, size_t *at, const char *token) {
    size_t end = gd_token_end_before(code, *at);
    size_t len = strlen(token);
    if (end < len || memcmp(code.ptr + end - len, token, len) != 0) {
        return false;
    }
    *at = end - len;
    return true;
}

GdSpan gd_code_take_word(GdSpan code, size_t *at) {
    size_t from = gd_code_skip_blank(code, *at);
    size_t end = from;
    while (end < code.len && gd_is_word(code.ptr[end])) {
        end++;
    }
    *at = end;
    return (GdSpan){.ptr = code.ptr + from, .len = end - from};
}

GdSpan gd_code_word_before(GdSpan code, size_t *at) {
    size_t end = gd_token_end_before(code, *at);
    size_t from = end;
    while (from > 0 && gd_is_word(code.ptr[from - 1])) {
        from--;
    }
    *at = from;
    return (GdSpan){.ptr = code.ptr + from, .len = end - from};
}

/** The marks of motech/safety.h that wrap a type. */
static const char *const GD_NULL_MARKS[] = {"MOTECH_NULLABLE", "MOTECH_NONNULL"};

size_t gd_null_mark_end(GdSpan code, size_t at) {
    size_t from = at;
    GdSpan word = gd_code_take_word(code, &from);
    bool marks = gd_span_is(word, GD_NULL_MARKS[0]) || gd_span_is(word, GD_NULL_MARKS[1]);
    if (!marks || !gd_code_take(code, &from, "(")) {
        return at;
    }
    int depth = 1;
    while (from < code.len && depth > 0) {
        depth += code.ptr[from] == '(' ? 1 : 0;
        depth -= code.ptr[from] == ')' ? 1 : 0;
        from++;
    }
    return depth == 0 ? from : at;
}

/**
 * Returns where a CMake bracket comment that starts at the hash ends, or zero when the hash
 * starts a line comment.
 */
static size_t gd_bracket_end(const char *text, size_t len, size_t hash) {
    size_t at = hash + 1;
    if (at >= len || text[at] != '[') {
        return 0;
    }
    size_t level = 0;
    for (at++; at < len && text[at] == '='; at++) {
        level++;
    }
    if (at >= len || text[at] != '[') {
        return 0;
    }
    for (at++; at + level + 1 < len; at++) {
        if (text[at] == ']' && text[at + level + 1] == ']' && strspn(text + at + 1, "=") >= level) {
            return at + level + 2;
        }
    }
    return len;
}

/** Returns where the comment that starts at the hash ends. */
static size_t gd_cmake_comment_end(const char *text, size_t len, size_t hash) {
    size_t end = gd_bracket_end(text, len, hash);
    if (end != 0) {
        return end;
    }
    for (end = hash; end < len && text[end] != '\n'; end++) {
    }
    return end;
}

/** Blanks a run of bytes and keeps its line breaks, so line numbers hold. */
static void gd_blank_run(char *code, size_t from, size_t end) {
    for (size_t i = from; i < end; i++) {
        code[i] = code[i] == '\n' ? '\n' : ' ';
    }
}

char *gd_strip_cmake_comments(const char *text, size_t len) {
    char *code = gd_xalloc(len + 1);
    memcpy(code, text, len);
    code[len] = '\0';
    bool quoted = false;
    size_t i = 0;
    while (i < len) {
        if (code[i] == '\\') {
            i += 2;
        } else if (code[i] == '"') {
            quoted = !quoted;
            i++;
        } else if (code[i] == '#' && !quoted) {
            size_t end = gd_cmake_comment_end(code, len, i);
            gd_blank_run(code, i, end);
            i = end;
        } else {
            i++;
        }
    }
    return code;
}

/** True for a byte that ends an argument word, generator expressions and lists included. */
static bool gd_ends_cmake_word(char ch) {
    return gd_is_space(ch) || strchr("()\";:<>", ch) != nullptr;
}

bool gd_next_cmake_word(GdSpan code, size_t *pos, GdSpan *word) {
    size_t at = *pos;
    while (at < code.len && gd_ends_cmake_word(code.ptr[at])) {
        at++;
    }
    size_t end = at;
    while (end < code.len && !gd_ends_cmake_word(code.ptr[end])) {
        end++;
    }
    *pos = end;
    *word = (GdSpan){.ptr = code.ptr + at, .len = end - at};
    return end > at;
}
