#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_code.h"

/** Rule id for memory that is used before its pointer was tested for null. */
static const char *const RULE_ALLOC = "safety.unchecked-allocation";

/** The calls of the C library that return null when memory is out. */
static const char *const GD_ALLOCATORS[] = {"aligned_alloc", "calloc", "malloc", "realloc",
                                            "reallocarray",  "strdup", "strndup"};

/** What follows a pointer that is being tested. */
static const char *const GD_TESTS_AFTER[] = {"&&", "||", "?", "==", "!="};

/** What one place in the code does with the pointer. */
typedef enum GdPointerUse { GD_USE_NONE, GD_USE_SAFE, GD_USE_COPY, GD_USE_BLIND } GdPointerUse;

/** True when the word is one of the allocators. */
static bool gd_is_allocator(GdSpan word) {
    for (size_t i = 0; i < sizeof GD_ALLOCATORS / sizeof GD_ALLOCATORS[0]; i++) {
        if (gd_span_is(word, GD_ALLOCATORS[i])) {
            return true;
        }
    }
    return false;
}

/** Returns the start of the statement that holds the position. */
static size_t gd_statement_start(GdSpan code, size_t at) {
    while (at > 0 && strchr(";{}", code.ptr[at - 1]) == nullptr) {
        at--;
    }
    return at;
}

/** Returns the position after the statement that holds the position. */
static size_t gd_statement_end(GdSpan code, size_t at) {
    while (at < code.len && code.ptr[at] != ';') {
        at++;
    }
    return at;
}

/** Returns where the last plain assignment sign lies between two positions, or the second one. */
static size_t gd_assignment(GdSpan code, size_t from, size_t to) {
    for (size_t i = to; i > from + 1; i--) {
        size_t at = i - 1;
        bool compares = strchr("=!<>", code.ptr[at - 1]) != nullptr || code.ptr[at + 1] == '=';
        if (code.ptr[at] == '=' && !compares) {
            return at;
        }
    }
    return to;
}

/** Moves back over an index in brackets that ends at the position. */
static size_t gd_index_start(GdSpan code, size_t end) {
    int depth = 0;
    for (size_t i = end; i > 0; i--) {
        depth += code.ptr[i - 1] == ']' ? 1 : 0;
        depth -= code.ptr[i - 1] == '[' ? 1 : 0;
        if (depth == 0) {
            return i - 1;
        }
    }
    return end;
}

/** Moves back over one name and the indexes behind it. */
static size_t gd_name_start(GdSpan code, size_t at) {
    while (at > 0 && code.ptr[at - 1] == ']') {
        at = gd_index_start(code, at);
    }
    while (at > 0 && gd_is_word(code.ptr[at - 1])) {
        at--;
    }
    return at;
}

/** Returns the length of the field access that ends before the position, zero when none does. */
static size_t gd_access_len(GdSpan code, size_t at) {
    if (at > 1 && code.ptr[at - 1] == '>' && code.ptr[at - 2] == '-') {
        return 2;
    }
    return at > 0 && code.ptr[at - 1] == '.' ? 1 : 0;
}

/** Reads the variable, field or element that ends before the position, such as peer->rows[i]. */
static GdSpan gd_place_before(GdSpan code, size_t end) {
    while (end > 0 && gd_is_space(code.ptr[end - 1])) {
        end--;
    }
    size_t at = gd_name_start(code, end);
    size_t access = gd_access_len(code, at);
    while (access > 0) {
        at = gd_name_start(code, at - access);
        access = gd_access_len(code, at);
    }
    return (GdSpan){.ptr = code.ptr + at, .len = end - at};
}

/** Widens a place that a statement writes through a pointer, so *out is not taken for out. */
static GdSpan gd_through_pointer(GdSpan code, size_t start, GdSpan place) {
    size_t at = (size_t)(place.ptr - code.ptr);
    size_t first = gd_code_skip_blank(code, start);
    if (first >= at || code.ptr[first] != '*' || strspn(code.ptr + first, "*") != at - first) {
        return place;
    }
    return (GdSpan){.ptr = code.ptr + first, .len = place.len + at - first};
}

/** Returns where the place is named next as a whole, or the end of the code. */
static size_t gd_next_mention(GdSpan code, size_t from, GdSpan place) {
    for (size_t at = from; at + place.len <= code.len; at++) {
        if (memcmp(code.ptr + at, place.ptr, place.len) != 0) {
            continue;
        }
        size_t end = at + place.len;
        bool glued = at > 0 && gd_is_word(code.ptr[at - 1]);
        bool dotted = at > 0 && code.ptr[at - 1] == '.';
        bool arrowed = at > 1 && memcmp(code.ptr + at - 2, "->", 2) == 0;
        bool inside = glued || dotted || arrowed;
        bool closed = end == code.len || !gd_is_word(code.ptr[end]);
        if (!inside && closed) {
            return at;
        }
    }
    return code.len;
}

/** True for the name of a macro, which holds a capital and no small letter. */
static bool gd_is_macro_name(GdSpan word) {
    bool capital = false;
    for (size_t i = 0; i < word.len; i++) {
        if (word.ptr[i] >= 'a' && word.ptr[i] <= 'z') {
            return false;
        }
        bool upper = word.ptr[i] >= 'A' && word.ptr[i] <= 'Z';
        capital = capital || upper;
    }
    return capital;
}

/** Judges a pointer that stands alone in parentheses, by the word before them. */
static GdPointerUse gd_alone_in(GdSpan word) {
    if (gd_span_is(word, "free")) {
        return GD_USE_NONE;
    }
    bool tests = gd_span_is(word, "if") || gd_span_is(word, "while") || gd_is_macro_name(word);
    return tests ? GD_USE_SAFE : GD_USE_BLIND;
}

/** True when the code reads through the pointer that is named from one position to another. */
static bool gd_reads_through(GdSpan code, size_t begin, size_t end) {
    size_t next = end;
    size_t before = begin;
    bool reached = gd_code_take(code, &next, "->") || gd_code_take(code, &next, "[") ||
                   gd_code_take(code, &next, ".");
    return reached || gd_code_take_back(code, &before, "*");
}

/** True when the pointer that starts at the position is only measured by sizeof. */
static bool gd_is_measured(GdSpan code, size_t begin) {
    size_t before = begin;
    while (gd_code_take_back(code, &before, "*") || gd_code_take_back(code, &before, "(")) {
    }
    return gd_span_is(gd_code_word_before(code, &before), "sizeof");
}

/** True when what starts at the position is the argument of a call that takes null as well. */
static bool gd_goes_to(GdSpan code, size_t begin, const char *call) {
    size_t before = begin;
    return gd_code_take_back(code, &before, "(") &&
           gd_span_is(gd_code_word_before(code, &before), call);
}

/** Widens a named pointer over parentheses that only group it, so (*out)[0] shows its index. */
static void gd_widen_group(GdSpan code, size_t *begin, size_t *end) {
    size_t open = *begin;
    size_t close = *end;
    while (gd_code_take_back(code, &open, "(") && gd_code_take(code, &close, ")")) {
        size_t before = open;
        if (gd_code_word_before(code, &before).len > 0) {
            return;
        }
        *begin = open;
        *end = close;
    }
}

/** True when the pointer named between the positions is tested there or takes a new value. */
static bool gd_is_checked(GdSpan code, size_t begin, size_t end) {
    size_t next = end;
    for (size_t i = 0; i < sizeof GD_TESTS_AFTER / sizeof GD_TESTS_AFTER[0]; i++) {
        if (gd_code_take(code, &next, GD_TESTS_AFTER[i])) {
            return true;
        }
    }
    size_t before = begin;
    bool tested = gd_code_take_back(code, &before, "!") || gd_code_take_back(code, &before, "&&") ||
                  gd_code_take_back(code, &before, "||");
    return tested || gd_code_take(code, &next, "=");
}

/** Judges what the code does with the pointer that is named from one position to another. */
static GdPointerUse gd_use_at(GdSpan code, size_t begin, size_t end) {
    gd_widen_group(code, &begin, &end);
    if (gd_is_measured(code, begin) || gd_goes_to(code, begin, "realloc")) {
        return GD_USE_NONE;
    }
    if (gd_reads_through(code, begin, end)) {
        return GD_USE_BLIND;
    }
    if (gd_is_checked(code, begin, end)) {
        return GD_USE_SAFE;
    }
    size_t next = end;
    size_t before = begin;
    if (gd_code_take_back(code, &before, "(") && gd_code_take(code, &next, ")")) {
        return gd_alone_in(gd_code_word_before(code, &before));
    }
    before = begin;
    if (!gd_code_take(code, &next, ";")) {
        return GD_USE_BLIND;
    }
    if (gd_code_take_back(code, &before, "=")) {
        return GD_USE_COPY;
    }
    return gd_span_is(gd_code_word_before(code, &before), "return") ? GD_USE_SAFE : GD_USE_BLIND;
}

/** True when the pointer kept in the place is tested, or handed on, before anything uses it. */
static bool gd_is_tested(GdSpan code, size_t from, GdSpan place) {
    size_t at = gd_next_mention(code, from, place);
    while (at < code.len) {
        size_t end = at + place.len;
        GdPointerUse use = gd_use_at(code, at, end);
        if (use == GD_USE_SAFE || use == GD_USE_BLIND) {
            return use == GD_USE_SAFE;
        }
        if (use == GD_USE_COPY) {
            size_t start = gd_statement_start(code, at);
            size_t sign = gd_assignment(code, start, at);
            place = gd_through_pointer(code, start, gd_place_before(code, sign));
        }
        at = gd_next_mention(code, end, place);
    }
    /* Nothing names it again. A plain variable then dies unused, but a field lives on untested. */
    return gd_find_text(place, "->") == place.len && memchr(place.ptr, '.', place.len) == nullptr &&
           memchr(place.ptr, '*', place.len) == nullptr;
}

/** True when the result of the allocator call at the position is tested in this function body. */
static bool gd_call_is_checked(GdSpan body, size_t call) {
    size_t start = gd_statement_start(body, call);
    size_t first = start;
    if (gd_span_is(gd_code_take_word(body, &first), "return")) {
        return true;
    }
    size_t sign = gd_assignment(body, start, call);
    if (sign == call) {
        return gd_goes_to(body, call, "free");
    }
    GdSpan place = gd_place_before(body, sign);
    size_t before = (size_t)(place.ptr - body.ptr);
    if (place.len == 0) {
        return false;
    }
    if (gd_code_take_back(body, &before, "(")) {
        return true; /* assigned inside a condition, which the compiler wants compared */
    }
    return gd_is_tested(body, gd_statement_end(body, call), gd_through_pointer(body, start, place));
}

/** Judges every allocator call of one function body. */
static void gd_alloc_body(const GdParsed *parsed, GdSpan body, size_t offset, GdVec *out) {
    size_t at = 0;
    while (at < body.len) {
        if (!gd_is_word(body.ptr[at])) {
            at++;
            continue;
        }
        size_t begin = at;
        GdSpan word = gd_code_take_word(body, &at);
        size_t open = at;
        bool dotted = begin > 0 && body.ptr[begin - 1] == '.';
        bool arrowed = begin > 0 && body.ptr[begin - 1] == '>';
        bool member = dotted || arrowed;
        bool call = !member && gd_is_allocator(word) && gd_code_take(body, &open, "(");
        if (!call || gd_call_is_checked(body, begin)) {
            continue;
        }
        GdSite site = {.rule = RULE_ALLOC,
                       .path = parsed->path,
                       .line = gd_lines_of(&parsed->lines, offset + begin)};
        gd_report(out, site, "%.*s may return null, test the pointer before anything uses it",
                  (int)word.len, word.ptr);
    }
}

/** Returns the length of the block that opens at the start of the code, both braces included. */
static size_t gd_block_len(GdSpan code) {
    int depth = 0;
    for (size_t i = 0; i < code.len; i++) {
        depth += code.ptr[i] == '{' ? 1 : 0;
        depth -= code.ptr[i] == '}' ? 1 : 0;
        if (depth == 0) {
            return i + 1;
        }
    }
    return code.len;
}

void gd_judge_unchecked_allocation(const GdCleanFile *file, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    for (size_t i = 0; i < parsed->funcs.count; i++) {
        const GdFunc *func = gd_vec_at(&parsed->funcs, i);
        GdSpan rest = {.ptr = parsed->code + func->body_off, .len = parsed->len - func->body_off};
        gd_alloc_body(parsed, (GdSpan){.ptr = rest.ptr, .len = gd_block_len(rest)}, func->body_off,
                      out);
    }
}
