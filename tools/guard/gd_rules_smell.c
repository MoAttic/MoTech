#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_code.h"
#include "gd_paths.h"

/** Rule id for a function prototype declared extern inside a source file. */
static const char *const RULE_EXTERN = "clean.no-local-extern";

/** Rule id for a type whose width differs between LP64 and LLP64. */
static const char *const RULE_LONG = "clean.no-bare-long";

/** Rule id for a cast that reads an object through a pointer of another type. */
static const char *const RULE_PUNNING = "clean.no-pointer-punning";

/** The keyword whose width the portability rule judges. */
static const char *const GD_LONG = "long";

/** The source extensions whose files must not declare prototypes of their own. */
static const char *const GD_UNIT_EXTS[] = {".c", ".cc", ".cpp", ".cxx"};

/** Words that take a parenthesised list of their own and never name a function. */
static const char *const GD_ATTRIBUTE_WORDS[] = {"__attribute__", "__declspec", "__asm__",
                                                 "alignas",       "decltype",   "typeof"};

/** Words that may sit between two long words of one type. */
static const char *const GD_QUALIFIERS[] = {"const", "volatile", "int", "signed", "unsigned"};

/** True when the word is one of the listed words. */
static bool gd_word_in(GdSpan word, const char *const *list, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (gd_span_is(word, list[i])) {
            return true;
        }
    }
    return false;
}

/** Records one finding at a byte offset of the parsed file. */
static void gd_smell_report(const GdParsed *parsed, const char *rule, size_t at,
                            const char *message, GdVec *out) {
    GdSite site = {.rule = rule, .path = parsed->path, .line = gd_lines_of(&parsed->lines, at)};
    gd_report(out, site, "%s", message);
}

/** Moves past a [[ ]] attribute that starts at the position. */
static size_t gd_skip_attribute(GdSpan code, size_t at) {
    GdSpan rest = {.ptr = code.ptr + at, .len = code.len - at};
    size_t end = gd_find_text(rest, "]]");
    return end == rest.len ? code.len : at + end + 2;
}

/** What an open parenthesis says about the declaration that holds it. */
typedef enum GdParen { GD_PAREN_SKIP, GD_PAREN_FUNCTION, GD_PAREN_DATA } GdParen;

/** Judges the open parenthesis at the position of an extern declaration. */
static GdParen gd_paren_kind(GdSpan code, size_t open) {
    size_t after = open + 1;
    bool pointer = gd_code_take(code, &after, "*") || gd_code_take(code, &after, "&");
    if (pointer) {
        while (gd_code_take(code, &after, "*")) {
        }
        GdSpan name = gd_code_take_word(code, &after);
        return name.len > 0 && gd_code_take(code, &after, "(") ? GD_PAREN_FUNCTION : GD_PAREN_DATA;
    }
    size_t before = open;
    GdSpan word = gd_code_word_before(code, &before);
    bool attribute = gd_word_in(word, GD_ATTRIBUTE_WORDS,
                                sizeof GD_ATTRIBUTE_WORDS / sizeof GD_ATTRIBUTE_WORDS[0]);
    return word.len > 0 && !attribute ? GD_PAREN_FUNCTION : GD_PAREN_SKIP;
}

/** True when the declaration that starts at the position is a function prototype. */
static bool gd_is_prototype(GdSpan code, size_t at) {
    int depth = 0;
    GdParen kind = GD_PAREN_SKIP;
    while (at < code.len) {
        char ch = code.ptr[at];
        if (ch == '[' && at + 1 < code.len && code.ptr[at + 1] == '[') {
            at = gd_skip_attribute(code, at);
            continue;
        }
        bool ends = ch == ';' || ch == '{' || ch == '=';
        if (depth == 0 && ends) {
            return ch == ';' && kind == GD_PAREN_FUNCTION;
        }
        if (ch == '(' && depth == 0 && kind == GD_PAREN_SKIP) {
            kind = gd_paren_kind(code, at);
        }
        depth += ch == '(';
        depth -= ch == ')';
        at++;
    }
    return false;
}

/** True when the path names a translation unit and not a header. */
static bool gd_is_unit(const char *path) {
    for (size_t i = 0; i < sizeof GD_UNIT_EXTS / sizeof GD_UNIT_EXTS[0]; i++) {
        if (gd_ends_with(path, GD_UNIT_EXTS[i])) {
            return true;
        }
    }
    return false;
}

/** Judges the declaration after one extern word, past the language of a linkage. */
static void gd_extern_at(const GdParsed *parsed, GdSpan code, size_t word, GdVec *out) {
    size_t at = word + strlen("extern");
    if (gd_code_take(code, &at, "\"")) {
        while (at < code.len && code.ptr[at] != '"') {
            at++;
        }
        at++;
    }
    if (gd_is_prototype(code, at)) {
        gd_smell_report(parsed, RULE_EXTERN, word,
                        "extern prototype in a source file, include the header that declares it",
                        out);
    }
}

void gd_judge_local_extern(const GdCleanFile *file, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    if (!gd_is_unit(parsed->path)) {
        return;
    }
    char *text = gd_strip_code(parsed->raw, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    size_t from = 0;
    while (from < code.len) {
        GdSpan rest = {.ptr = code.ptr + from, .len = code.len - from};
        size_t found = gd_find_word(rest, "extern");
        if (found == rest.len) {
            break;
        }
        gd_extern_at(parsed, code, from + found, out);
        from += found + 1;
    }
    free(text);
}

/** True when the word makes a neighbouring long part of long long or long double. */
static bool gd_widens(GdSpan word) {
    return gd_span_is(word, GD_LONG) || gd_span_is(word, "double");
}

/** True when the long at the position belongs to long long or long double. */
static bool gd_is_wide_long(GdSpan code, size_t word) {
    size_t after = word + strlen(GD_LONG);
    size_t before = word;
    GdSpan next = gd_code_take_word(code, &after);
    while (gd_word_in(next, GD_QUALIFIERS, sizeof GD_QUALIFIERS / sizeof GD_QUALIFIERS[0])) {
        next = gd_code_take_word(code, &after);
    }
    GdSpan last = gd_code_word_before(code, &before);
    while (gd_word_in(last, GD_QUALIFIERS, sizeof GD_QUALIFIERS / sizeof GD_QUALIFIERS[0])) {
        last = gd_code_word_before(code, &before);
    }
    return gd_widens(next) || gd_widens(last);
}

void gd_judge_bare_long(const GdCleanFile *file, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    char *text = gd_strip_code(parsed->raw, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    size_t from = 0;
    while (from < code.len) {
        GdSpan rest = {.ptr = code.ptr + from, .len = code.len - from};
        size_t found = gd_find_word(rest, GD_LONG);
        if (found == rest.len) {
            break;
        }
        size_t word = from + found;
        if (!gd_is_wide_long(code, word)) {
            gd_smell_report(parsed, RULE_LONG, word,
                            "long differs between LP64 and LLP64, use int32_t, int64_t, uint32_t, "
                            "uint64_t, intptr_t, uintptr_t, size_t or ptrdiff_t",
                            out);
        }
        from = word + 1;
    }
    free(text);
}

/** Moves past a pointer type, type words then stars, when one is next. */
static bool gd_take_pointer_type(GdSpan code, size_t *at) {
    size_t words = 0;
    size_t stars = 0;
    while (true) {
        if (gd_code_take(code, at, "::")) {
            continue;
        }
        if (gd_code_take(code, at, "*")) {
            stars++;
            continue;
        }
        GdSpan name = gd_code_take_word(code, at);
        if (name.len == 0) {
            return words > 0 && stars > 0;
        }
        if (stars > 0 && !gd_span_is(name, "const") && !gd_span_is(name, "volatile")) {
            return false;
        }
        words++;
    }
}

/** True when an address is taken next, through any parentheses. */
static bool gd_takes_address(GdSpan code, size_t at) {
    while (gd_code_take(code, &at, "(")) {
    }
    return gd_code_take(code, &at, "&") && !gd_code_take(code, &at, "&");
}

/** True when a reinterpret_cast to a pointer of an address is next. */
static bool gd_is_named_punning(GdSpan code, size_t at) {
    GdSpan name = gd_code_take_word(code, &at);
    bool typed = gd_span_is(name, "reinterpret_cast") && gd_code_take(code, &at, "<") &&
                 gd_take_pointer_type(code, &at);
    bool cast = typed && gd_code_take(code, &at, ">") && gd_code_take(code, &at, "(");
    return cast && gd_takes_address(code, at);
}

/** True when the dereference star at the position reads an address cast to another type. */
static bool gd_is_punning(GdSpan code, size_t star) {
    size_t at = star + 1;
    if (gd_is_named_punning(code, at)) {
        return true;
    }
    while (gd_code_take(code, &at, "(")) {
        size_t probe = at;
        if (gd_take_pointer_type(code, &probe) && gd_code_take(code, &probe, ")") &&
            gd_takes_address(code, probe)) {
            return true;
        }
    }
    return false;
}

/** Judges the pointer casts of a C or C++ file. */
static void gd_punning_code(const GdParsed *parsed, GdVec *out) {
    char *text = gd_strip_code(parsed->raw, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    for (size_t i = 0; i < code.len; i++) {
        if (code.ptr[i] == '*' && gd_is_punning(code, i)) {
            gd_smell_report(parsed, RULE_PUNNING, i,
                            "pointer cast of an address breaks strict aliasing, copy with memcpy",
                            out);
        }
    }
    free(text);
}

/** Judges a build file that turns the strict aliasing analysis off. */
static void gd_punning_cmake(const GdParsed *parsed, GdVec *out) {
    char *text = gd_strip_cmake_comments(parsed->raw, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    size_t pos = 0;
    GdSpan word;
    while (gd_next_cmake_word(code, &pos, &word)) {
        if (gd_span_starts(word, "-fno-strict-aliasing")) {
            gd_smell_report(parsed, RULE_PUNNING, (size_t)(word.ptr - code.ptr),
                            "-fno-strict-aliasing hides punning, fix the casts instead", out);
        }
    }
    free(text);
}

void gd_judge_pointer_punning(const GdCleanFile *file, GdVec *out) {
    if (file->cmake) {
        gd_punning_cmake(file->parsed, out);
    } else {
        gd_punning_code(file->parsed, out);
    }
}
