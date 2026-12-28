#include "gd_parse.h"

#include <stdlib.h>
#include <string.h>

#include "gd_code.h"

/** Cursor over the top level of one file while it is parsed. */
typedef struct GdScan {
    GdParsed *out;
    size_t seg_start;
    size_t header_off;
    size_t body_start;
    int depth;
    int transparent;
} GdScan;

/** Words that look like a call but are never a function name. */
static const char *const GD_NOT_NAMES[] = {"if",     "for",    "while",   "switch",
                                           "return", "sizeof", "alignof", "defined"};

/** Reads the next token of a header: a whole word or one other character. */
static bool gd_next_token(GdSpan text, size_t *pos, GdSpan *token) {
    size_t i = *pos;
    while (i < text.len && gd_is_space(text.ptr[i])) {
        i++;
    }
    if (i >= text.len) {
        *pos = text.len;
        return false;
    }
    size_t end = i + 1;
    if (gd_is_word(text.ptr[i])) {
        while (end < text.len && gd_is_word(text.ptr[end])) {
            end++;
        }
    }
    token->ptr = text.ptr + i;
    token->len = end - i;
    *pos = end;
    return true;
}

/** True when the token is one of the aggregate keywords. */
static bool gd_is_aggregate_word(GdSpan token) {
    bool record =
        gd_span_is(token, "struct") || gd_span_is(token, "union") || gd_span_is(token, "enum");
    return record || gd_span_is(token, "class");
}

/** Decides whether a header after the last aggregate keyword is a bare name or a base clause. */
static bool gd_aggregate_tail(GdSpan header, size_t pos, GdAggregate *agg) {
    GdSpan token;
    if (!gd_next_token(header, &pos, &token)) {
        return true;
    }
    if (gd_is_word(token.ptr[0])) {
        size_t n = token.len < sizeof agg->name - 1 ? token.len : sizeof agg->name - 1;
        memcpy(agg->name, token.ptr, n);
        agg->name[n] = '\0';
        if (!gd_next_token(header, &pos, &token)) {
            return true;
        }
    }
    return token.ptr[0] == ':';
}

/** Classifies a header that opens an aggregate, filling its kind and name. */
static bool gd_classify_header(GdSpan header, GdAggregate *agg) {
    size_t pos = 0;
    size_t after = 0;
    GdSpan token;
    GdSpan keyword = {.ptr = nullptr, .len = 0};
    while (gd_next_token(header, &pos, &token)) {
        if (gd_is_aggregate_word(token)) {
            keyword = token;
            after = pos;
        }
    }
    if (keyword.ptr == nullptr) {
        return false;
    }
    memset(agg->name, 0, sizeof agg->name);
    memset(agg->kind, 0, sizeof agg->kind);
    memcpy(agg->kind, keyword.ptr, keyword.len);
    return gd_aggregate_tail(header, after, agg);
}

/** Drops leading double bracket attributes, which may hold parentheses of their own. */
static GdSpan gd_skip_attributes(GdSpan header) {
    header = gd_span_trim(header);
    while (gd_span_starts(header, "[[")) {
        size_t end = gd_find_text(header, "]]");
        if (end == header.len) {
            break;
        }
        header = gd_span_trim((GdSpan){.ptr = header.ptr + end + 2, .len = header.len - end - 2});
    }
    return header;
}

/** Drops leading attributes and template clauses, whose defaults hold a sign of their own. */
static GdSpan gd_skip_templates(GdSpan header) {
    header = gd_skip_attributes(header);
    size_t end = gd_template_end(header.ptr, header.len, 0);
    while (header.len > 0 && end > 0) {
        header = gd_skip_attributes((GdSpan){.ptr = header.ptr + end, .len = header.len - end});
        end = gd_template_end(header.ptr, header.len, 0);
    }
    return header;
}

/** Drops everything up to the last null mark, so the next parenthesis opens the parameters. */
static GdSpan gd_skip_null_marks(GdSpan header) {
    header = gd_skip_attributes(header);
    const char *open = memchr(header.ptr, '(', header.len);
    while (open != nullptr) {
        size_t word = (size_t)(open - header.ptr);
        (void)gd_code_word_before(header, &word);
        size_t end = gd_null_mark_end(header, word);
        if (end == word) {
            break;
        }
        header = (GdSpan){.ptr = header.ptr + end, .len = header.len - end};
        open = memchr(header.ptr, '(', header.len);
    }
    return header;
}

int gd_count_params(GdSpan header) {
    header = gd_skip_null_marks(header);
    const char *open = memchr(header.ptr, '(', header.len);
    if (open == nullptr) {
        return 0;
    }
    int depth = 0;
    int commas = 0;
    size_t start = (size_t)(open - header.ptr);
    size_t end = start;
    for (size_t i = start; i < header.len; i++) {
        if (i != start && depth <= 0) {
            break;
        }
        char ch = header.ptr[i];
        depth += ch == '(' ? 1 : 0;
        depth -= ch == ')' ? 1 : 0;
        commas += (ch == ',' && depth == 1) ? 1 : 0;
        end = i;
    }
    if (end <= start) {
        return 0;
    }
    GdSpan inner = gd_span_trim((GdSpan){.ptr = header.ptr + start + 1, .len = end - start - 1});
    if (inner.len == 0 || gd_span_is(inner, "void")) {
        return 0;
    }
    return commas + 1;
}

void gd_function_name(GdSpan header, char *name, size_t cap) {
    header = gd_skip_null_marks(header);
    const char *open = memchr(header.ptr, '(', header.len);
    size_t end = open != nullptr ? (size_t)(open - header.ptr) : header.len;
    while (end > 0 && !gd_is_word(header.ptr[end - 1])) {
        end--;
    }
    size_t start = end;
    while (start > 0 && gd_is_word(header.ptr[start - 1])) {
        start--;
    }
    size_t len = end - start;
    len = len < cap - 1 ? len : cap - 1;
    memcpy(name, header.ptr + start, len);
    name[len] = '\0';
}

/** Fewest bytes a docblock can have, which is the pair of marks around nothing. */
enum { GD_MIN_DOCBLOCK = 4 };

/** Finds the docblock that ends right before the offset, if one does. */
static bool gd_find_docblock(const char *raw, size_t offset, size_t *begin, size_t *end) {
    size_t stop = offset;
    while (stop > 0 && gd_is_space(raw[stop - 1])) {
        stop--;
    }
    if (stop < GD_MIN_DOCBLOCK || raw[stop - 2] != '*' || raw[stop - 1] != '/') {
        return false;
    }
    for (size_t i = stop - 2; i-- > 0;) {
        if (raw[i] == '/' && raw[i + 1] == '*') {
            *begin = i;
            *end = stop;
            return raw[i + 2] == '*';
        }
    }
    return false;
}

/** Records a function definition whose body closes at index close. */
static void gd_add_function(GdScan *scan, GdSpan header, size_t close) {
    GdParsed *out = scan->out;
    GdFunc *func = gd_vec_push(&out->funcs);
    gd_function_name(header, func->name, sizeof func->name);
    func->line = gd_lines_of(&out->lines, scan->header_off);
    func->end_line = gd_lines_of(&out->lines, close);
    func->params = gd_count_params(header);
    func->metrics = gd_measure_body(out->code + scan->body_start, close - scan->body_start + 1);
    func->head_off = scan->header_off;
    func->body_off = scan->body_start;
    func->end_off = close;
    func->documented =
        gd_find_docblock(out->raw, scan->header_off, &func->doc_begin, &func->doc_end);
    const char *open = memchr(header.ptr, '(', header.len);
    GdSpan before = {.ptr = header.ptr, .len = (size_t)(open - header.ptr)};
    func->is_static = gd_find_word(before, "static") < before.len;
}

/** True when a name is a control keyword and so not a function. */
static bool gd_is_not_name(const char *name) {
    for (size_t i = 0; i < sizeof GD_NOT_NAMES / sizeof GD_NOT_NAMES[0]; i++) {
        if (strcmp(name, GD_NOT_NAMES[i]) == 0) {
            return true;
        }
    }
    return name[0] == '\0';
}

/** Records the file scope block that just closed as a function or an aggregate. */
static void gd_close_top_level(GdScan *scan, size_t close) {
    GdParsed *out = scan->out;
    GdSpan header = {.ptr = out->code + scan->header_off,
                     .len = scan->body_start - scan->header_off};
    header = gd_skip_templates(header);
    const char *open = memchr(header.ptr, '(', header.len);
    if (open == nullptr) {
        GdAggregate probe;
        memset(&probe, 0, sizeof probe);
        if (gd_classify_header(header, &probe)) {
            GdAggregate *agg = gd_vec_push(&out->aggs);
            *agg = probe;
            agg->line = gd_lines_of(&out->lines, scan->header_off);
            agg->documented =
                gd_find_docblock(out->raw, scan->header_off, &agg->doc_begin, &agg->doc_end);
        }
        return;
    }
    /* A sign before the parenthesis makes an initializer, unless it names an operator. */
    GdSpan before = {.ptr = header.ptr, .len = (size_t)(open - header.ptr)};
    if (memchr(before.ptr, '=', before.len) != nullptr &&
        gd_find_word(before, "operator") == before.len) {
        return;
    }
    char name[GD_NAME_CAP];
    gd_function_name(header, name, sizeof name);
    if (!gd_is_not_name(name)) {
        gd_add_function(scan, header, close);
    }
}

/** True when a brace opens a namespace or a linkage block that adds no scope of its own. */
static bool gd_is_transparent(GdSpan header) {
    header = gd_span_trim(header);
    if (gd_span_starts(header, "namespace") || gd_span_starts(header, "inline namespace")) {
        return true;
    }
    return gd_span_starts(header, "extern") && memchr(header.ptr, '(', header.len) == nullptr;
}

/** Handles an open brace at index i. */
static void gd_on_open(GdScan *scan, size_t i) {
    const char *code = scan->out->code;
    if (scan->depth == 0) {
        GdSpan header = {.ptr = code + scan->seg_start, .len = i - scan->seg_start};
        if (gd_is_transparent(header)) {
            scan->transparent++;
            scan->seg_start = i + 1;
            return;
        }
        size_t first = scan->seg_start;
        while (first < i && gd_is_space(code[first])) {
            first++;
        }
        scan->header_off = first;
        scan->body_start = i;
    }
    scan->depth++;
}

/** Handles a close brace at index i. */
static void gd_on_close(GdScan *scan, size_t i) {
    if (scan->depth == 0) {
        if (scan->transparent > 0) {
            scan->transparent--;
            scan->seg_start = i + 1;
        }
        return;
    }
    scan->depth--;
    if (scan->depth == 0) {
        gd_close_top_level(scan, i);
        scan->seg_start = i + 1;
    }
}

void gd_parse(GdParsed *out, const char *path, const char *raw, size_t len) {
    out->path = path;
    out->raw = raw;
    out->len = len;
    out->strs = gd_strip_comments(raw, len);
    gd_blank_preprocessor(out->strs, len);
    out->code = gd_xalloc(len + 1);
    memcpy(out->code, out->strs, len + 1);
    gd_blank_literals(out->code, len);
    out->lines = gd_lines_build(raw, len);
    out->funcs = gd_vec_make(sizeof(GdFunc));
    out->aggs = gd_vec_make(sizeof(GdAggregate));
    GdScan scan = {
        .out = out, .seg_start = 0, .header_off = 0, .body_start = 0, .depth = 0, .transparent = 0};
    for (size_t i = 0; i < len; i++) {
        char ch = out->code[i];
        if (ch == '{') {
            gd_on_open(&scan, i);
        } else if (ch == '}') {
            gd_on_close(&scan, i);
        } else if (ch == ';' && scan.depth == 0) {
            scan.seg_start = i + 1;
        }
    }
}

void gd_parsed_free(GdParsed *parsed) {
    free(parsed->strs);
    free(parsed->code);
    gd_lines_free(&parsed->lines);
    gd_vec_free(&parsed->funcs);
    gd_vec_free(&parsed->aggs);
}
