#include <string.h>

#include "gd_clean.h"
#include "gd_text.h"

/** Rule id for string literals repeated too often. */
static const char *const RULE_REPEATED = "clean.repeated-literal";

/** Rule id for bare numeric literals. */
static const char *const RULE_MAGIC = "clean.magic-number";

/** Widest literal text a message quotes before it cuts the rest. */
enum { GD_QUOTE_LIMIT = 48 };

/** One distinct string literal with how often it occurs and where it first appears. */
typedef struct GdLiteral {
    GdSpan text;
    int count;
    int line;
} GdLiteral;

/** Finds the entry of a literal in the list, or null when it is new. */
static GdLiteral *gd_literal_find(GdVec *seen, GdSpan text) {
    for (size_t i = 0; i < seen->count; i++) {
        GdLiteral *entry = gd_vec_at(seen, i);
        if (entry->text.len == text.len && memcmp(entry->text.ptr, text.ptr, text.len) == 0) {
            return entry;
        }
    }
    return nullptr;
}

/** Counts every string literal of the file that is long enough to matter. */
static void gd_literal_count(const GdParsed *parsed, GdVec *seen) {
    size_t pos = 0;
    GdSpan literal;
    while (gd_next_string(parsed->strs, parsed->len, &pos, &literal)) {
        if (literal.len - 2 < GD_MIN_REPEAT_LENGTH) {
            continue;
        }
        GdLiteral *entry = gd_literal_find(seen, literal);
        if (entry == nullptr) {
            entry = gd_vec_push(seen);
            entry->text = literal;
            entry->line = gd_lines_of(&parsed->lines, (size_t)(literal.ptr - parsed->strs));
        }
        entry->count++;
    }
}

void gd_judge_repeated_literal(const GdCleanFile *file, GdVec *out) {
    GdVec seen = gd_vec_make(sizeof(GdLiteral));
    gd_literal_count(file->parsed, &seen);
    for (size_t i = 0; i < seen.count; i++) {
        const GdLiteral *entry = gd_vec_at(&seen, i);
        if (entry->count > GD_MAX_LITERAL_REPEATS) {
            GdSite site = {.rule = RULE_REPEATED, .path = file->parsed->path, .line = entry->line};
            int shown = (int)(entry->text.len < GD_QUOTE_LIMIT ? entry->text.len : GD_QUOTE_LIMIT);
            gd_report(out, site, "string %.*s repeats %d times, limit %d, name it once", shown,
                      entry->text.ptr, entry->count, GD_MAX_LITERAL_REPEATS);
        }
    }
    gd_vec_free(&seen);
}

/** Literals that name an identity and so never need a constant. */
static const char *const GD_PLAIN_NUMBERS[] = {"0", "1", "2", "0.0", "1.0", "2.0", "0.5"};

/** True when the token is one of the plain numbers once its type suffix is dropped. */
static bool gd_number_is_plain(GdSpan token) {
    while (token.len > 0 && strchr("fFlLuU", token.ptr[token.len - 1]) != nullptr) {
        token.len--;
    }
    for (size_t i = 0; i < sizeof GD_PLAIN_NUMBERS / sizeof GD_PLAIN_NUMBERS[0]; i++) {
        if (gd_span_is(token, GD_PLAIN_NUMBERS[i])) {
            return true;
        }
    }
    return false;
}

/** Cursor of the magic number scan: where the segment starts and which block is exempt. */
typedef struct GdMagicScan {
    const GdParsed *parsed;
    GdVec *out;
    size_t segment;
    int depth;
    int exempt_depth;
} GdMagicScan;

/** Reports every bare number of one statement segment. */
static void gd_magic_segment(const GdMagicScan *scan, size_t end) {
    GdSpan span = {.ptr = scan->parsed->code + scan->segment, .len = end - scan->segment};
    size_t pos = 0;
    GdSpan token;
    while (gd_next_number(span, &pos, &token)) {
        if (gd_number_is_plain(token)) {
            continue;
        }
        size_t at = scan->segment + (size_t)(token.ptr - span.ptr);
        GdSite site = {.rule = RULE_MAGIC,
                       .path = scan->parsed->path,
                       .line = gd_lines_of(&scan->parsed->lines, at)};
        gd_report(scan->out, site, "number %.*s needs a named constant with units in its name",
                  (int)token.len, token.ptr);
    }
}

/** True when a segment declares a named constant, so its numbers are the definition. */
static bool gd_declares_constant(GdSpan segment, int depth) {
    bool fixed = gd_find_word(segment, "constexpr") < segment.len;
    bool file_const = !fixed && depth == 0 && gd_find_word(segment, "const") < segment.len;
    return fixed || file_const;
}

/** True when the header of a brace opens an enum or a constant table. */
static bool gd_opens_constants(GdSpan header) {
    GdSpan text = gd_span_trim(header);
    char last = text.len > 0 ? text.ptr[text.len - 1] : '\0';
    if (last == '=') {
        return gd_find_word(text, "const") < text.len || gd_find_word(text, "constexpr") < text.len;
    }
    /* a function, a condition or a cast that names an enum ends in a parenthesis */
    return last != ')' && gd_find_word(text, "enum") < text.len;
}

/** Handles one segment boundary character at index i of the code. */
static void gd_magic_boundary(GdMagicScan *scan, size_t i) {
    const GdParsed *parsed = scan->parsed;
    GdSpan segment = {.ptr = parsed->code + scan->segment, .len = i - scan->segment};
    char ch = parsed->code[i];
    bool constants = ch == '{' && gd_opens_constants(segment);
    if (scan->exempt_depth < 0 && !constants && !gd_declares_constant(segment, scan->depth)) {
        gd_magic_segment(scan, i);
    }
    if (ch == '{') {
        if (scan->exempt_depth < 0 && constants) {
            scan->exempt_depth = scan->depth;
        }
        scan->depth++;
    } else if (ch == '}') {
        scan->depth--;
        if (scan->exempt_depth == scan->depth) {
            scan->exempt_depth = -1;
        }
    }
    scan->segment = i + 1;
}

void gd_judge_magic_number(const GdCleanFile *file, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    GdMagicScan scan = {.parsed = parsed, .out = out, .segment = 0, .depth = 0, .exempt_depth = -1};
    for (size_t i = 0; i < parsed->len; i++) {
        char ch = parsed->code[i];
        if (ch == ';' || ch == '{' || ch == '}') {
            gd_magic_boundary(&scan, i);
        }
    }
    gd_magic_segment(&scan, parsed->len);
}
