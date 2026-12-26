#include <string.h>

#include "gd_clean.h"
#include "gd_text.h"

/** Rule id for a missing docblock. */
static const char *const RULE_UNDOCUMENTED = "clean.undocumented";

/** Rule id for a docblock that restates the name or disagrees with the signature. */
static const char *const RULE_DOC_SIGNATURE = "clean.doc-signature";

/** Fewest words a first sentence needs, and the widths of the docblock delimiters and tag. */
enum { GD_MIN_INTENT_WORDS = 3, GD_DOC_OPEN = 3, GD_DOC_CLOSE = 2, GD_PARAM_TAG = 6 };

void gd_judge_undocumented(const GdCleanFile *file, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    for (size_t i = 0; i < parsed->funcs.count; i++) {
        const GdFunc *fn = gd_vec_at(&parsed->funcs, i);
        if (!fn->documented && !gd_list_has(file->declared, fn->name)) {
            GdSite site = {.rule = RULE_UNDOCUMENTED, .path = parsed->path, .line = fn->line};
            gd_report(out, site, "function \"%s\" has no docblock", fn->name);
        }
    }
    for (size_t i = 0; i < parsed->aggs.count; i++) {
        const GdAggregate *agg = gd_vec_at(&parsed->aggs, i);
        if (!agg->documented) {
            GdSite site = {.rule = RULE_UNDOCUMENTED, .path = parsed->path, .line = agg->line};
            gd_report(out, site, "%s \"%s\" has no docblock", agg->kind,
                      agg->name[0] != '\0' ? agg->name : "(anonymous)");
        }
    }
}

/** Reduces a comment line to its text by dropping the leading star and the blanks around it. */
static GdSpan gd_doc_line_text(GdSpan line) {
    line = gd_span_trim(line);
    if (line.len > 0 && line.ptr[0] == '*') {
        line.ptr++;
        line.len--;
    }
    return gd_span_trim(line);
}

/** Appends the first paragraph of a docblock to a buffer, stopping at the first tag. */
static void gd_doc_paragraph(const char *raw, size_t begin, size_t end, GdBuf *out) {
    if (end - begin < GD_DOC_OPEN + GD_DOC_CLOSE) {
        return;
    }
    const char *body = raw + begin + GD_DOC_OPEN;
    size_t len = end - begin - GD_DOC_OPEN - GD_DOC_CLOSE;
    size_t pos = 0;
    GdSpan line;
    while (gd_next_line(body, len, &pos, &line)) {
        GdSpan text = gd_doc_line_text(line);
        if (text.len > 0 && text.ptr[0] == '@') {
            return;
        }
        if (text.len == 0 && out->len > 0) {
            return;
        }
        if (text.len > 0) {
            gd_buf_puts(out, out->len > 0 ? " " : "");
            gd_buf_add(out, text.ptr, text.len);
        }
    }
}

/** Cuts a paragraph after its first full stop that is followed by a blank or the end. */
static size_t gd_sentence_end(const GdBuf *paragraph) {
    for (size_t i = 0; i < paragraph->len; i++) {
        bool stop = paragraph->data[i] == '.';
        bool ends = i + 1 == paragraph->len || paragraph->data[i + 1] == ' ';
        if (stop && ends) {
            return i;
        }
    }
    return paragraph->len;
}

/** Appends the lower case letters and digits of a text to a buffer. */
static void gd_squash(const char *text, size_t len, GdBuf *out) {
    for (size_t i = 0; i < len; i++) {
        char ch = text[i];
        if (ch >= 'A' && ch <= 'Z') {
            ch = (char)(ch - 'A' + 'a');
        }
        if (gd_is_word(ch) && ch != '_') {
            gd_buf_add(out, &ch, 1);
        }
    }
}

/** Counts the words of a text. */
static int gd_word_count(const char *text, size_t len) {
    int words = 0;
    bool inside = false;
    for (size_t i = 0; i < len; i++) {
        bool blank = gd_is_space(text[i]);
        words += (!blank && !inside) ? 1 : 0;
        inside = !blank;
    }
    return words;
}

/** Tells why the first sentence of a docblock fails to state intent, or returns null. */
static const char *gd_intent_problem(const char *raw, GdSpan block, const char *name) {
    GdBuf paragraph = {.data = nullptr, .len = 0, .cap = 0};
    size_t begin = (size_t)(block.ptr - raw);
    gd_doc_paragraph(raw, begin, begin + block.len, &paragraph);
    size_t cut = gd_sentence_end(&paragraph);
    const char *problem = nullptr;
    if (paragraph.len == 0 || gd_word_count(paragraph.data, cut) < GD_MIN_INTENT_WORDS) {
        problem = "first sentence is too short to state an intent";
    } else {
        GdBuf said = {.data = nullptr, .len = 0, .cap = 0};
        GdBuf named = {.data = nullptr, .len = 0, .cap = 0};
        gd_squash(paragraph.data, cut, &said);
        gd_squash(name, strlen(name), &named);
        if (named.len > 0 && said.len == named.len &&
            memcmp(said.data, named.data, said.len) == 0) {
            problem = "first sentence only restates the name";
        }
        gd_buf_free(&said);
        gd_buf_free(&named);
    }
    gd_buf_free(&paragraph);
    return problem;
}

/** Tells whether an at param tag names something that is not in the signature. */
static bool gd_param_mismatch(const GdParsed *parsed, const GdFunc *fn, size_t begin, size_t end,
                              char *bad) {
    GdSpan header = {.ptr = parsed->code + fn->head_off, .len = fn->body_off - fn->head_off};
    const char *body = parsed->raw + begin;
    size_t pos = 0;
    GdSpan line;
    while (gd_next_line(body, end - begin, &pos, &line)) {
        GdSpan text = gd_doc_line_text(line);
        if (!gd_span_starts(text, "@param")) {
            continue;
        }
        GdSpan rest =
            gd_span_trim((GdSpan){.ptr = text.ptr + GD_PARAM_TAG, .len = text.len - GD_PARAM_TAG});
        size_t way = gd_span_starts(rest, "[") ? gd_find_text(rest, "]") : rest.len;
        if (way < rest.len) { /* a direction such as [in] comes before the name */
            rest = gd_span_trim((GdSpan){.ptr = rest.ptr + way + 1, .len = rest.len - way - 1});
        }
        size_t n = 0;
        while (n < rest.len && gd_is_word(rest.ptr[n])) {
            n++;
        }
        char name[GD_NAME_CAP];
        size_t take = n < sizeof name - 1 ? n : sizeof name - 1;
        memcpy(name, rest.ptr, take);
        name[take] = '\0';
        if (n > 0 && gd_find_word(header, name) == header.len) {
            gd_copy(bad, GD_NAME_CAP, name);
            return true;
        }
    }
    return false;
}

/** Judges the docblocks of the functions of a file. */
static void gd_judge_function_docs(const GdCleanFile *file, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    for (size_t i = 0; i < parsed->funcs.count; i++) {
        const GdFunc *fn = gd_vec_at(&parsed->funcs, i);
        if (!fn->documented) {
            continue;
        }
        GdSite site = {.rule = RULE_DOC_SIGNATURE, .path = parsed->path, .line = fn->line};
        GdSpan block = {.ptr = parsed->raw + fn->doc_begin, .len = fn->doc_end - fn->doc_begin};
        const char *problem = gd_intent_problem(parsed->raw, block, fn->name);
        char bad[GD_NAME_CAP];
        if (problem != nullptr) {
            gd_report(out, site, "\"%s\" docblock %s", fn->name, problem);
        } else if (gd_param_mismatch(parsed, fn, fn->doc_begin, fn->doc_end, bad)) {
            gd_report(out, site, "\"%s\" docblock names parameter \"%s\" that the signature lacks",
                      fn->name, bad);
        }
    }
}

void gd_judge_doc_signature(const GdCleanFile *file, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    gd_judge_function_docs(file, out);
    for (size_t i = 0; i < parsed->aggs.count; i++) {
        const GdAggregate *agg = gd_vec_at(&parsed->aggs, i);
        if (!agg->documented) {
            continue;
        }
        GdSpan block = {.ptr = parsed->raw + agg->doc_begin, .len = agg->doc_end - agg->doc_begin};
        const char *problem = gd_intent_problem(parsed->raw, block, agg->name);
        if (problem != nullptr) {
            GdSite site = {.rule = RULE_DOC_SIGNATURE, .path = parsed->path, .line = agg->line};
            gd_report(out, site, "%s \"%s\" docblock %s", agg->kind, agg->name, problem);
        }
    }
}
