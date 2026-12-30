#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_code.h"

/** Rule id for an identifier of a port or of original code inside the engine. */
static const char *const RULE_PORT = "boundary.port-identifier";

/** Rule id for a name of a port that only repaints a name of the engine. */
static const char *const RULE_ALIAS = "boundary.engine-alias";

/** Rule id for a definition of a port under a prefix of the engine. */
static const char *const RULE_DEFINITION = "boundary.engine-definition";

/** The directive that defines a macro. */
static const char *const GD_DEFINE = "define";

/** Hexadecimal digits of an address that a disassembler puts at the end of a name. */
enum { GD_ADDRESS_DIGITS = 8 };

/** True for a byte from the first to the last one of a run. */
static bool gd_is_between(char ch, char first, char last) {
    return ch >= first && ch <= last;
}

/** True for a digit or a capital letter, which opens the next part of a camel case name. */
static bool gd_opens_part(char ch) {
    return gd_is_digit(ch) || gd_is_between(ch, 'A', 'Z');
}

/** True when the word starts with the prefix as a part of its own. */
static bool gd_has_prefix(GdSpan word, const char *prefix) {
    size_t len = strlen(prefix);
    if (len == 0 || word.len <= len || !gd_span_starts(word, prefix)) {
        return false;
    }
    return prefix[len - 1] == '_' || gd_opens_part(word.ptr[len]);
}

/** Finds the first listed prefix that the word starts with, or returns null. */
static const char *gd_prefix_of(GdSpan word, const GdVec *prefixes) {
    for (size_t i = 0; i < prefixes->count; i++) {
        const char *prefix = gd_list_get(prefixes, i);
        if (gd_has_prefix(word, prefix)) {
            return prefix;
        }
    }
    return nullptr;
}

/** True for a hexadecimal digit. */
static bool gd_is_hex(char ch) {
    return gd_is_digit(ch) || gd_is_between(ch, 'a', 'f') || gd_is_between(ch, 'A', 'F');
}

/** True when the word ends in an underscore and an address, which starts with 0 or 8. */
static bool gd_ends_in_address(GdSpan word) {
    if (word.len < GD_ADDRESS_DIGITS + 2) {
        return false;
    }
    const char *address = word.ptr + word.len - GD_ADDRESS_DIGITS;
    bool opens = address[0] == '0' || address[0] == '8';
    if (address[-1] != '_' || !opens) {
        return false;
    }
    for (size_t i = 0; i < GD_ADDRESS_DIGITS; i++) {
        if (!gd_is_hex(address[i])) {
            return false;
        }
    }
    return true;
}

/** Makes the site of a rule at an offset of the code. */
static GdSite gd_layer_site(const GdParsed *parsed, const char *rule, size_t offset) {
    return (GdSite){
        .rule = rule, .path = parsed->path, .line = gd_lines_of(&parsed->lines, offset)};
}

void gd_judge_port_identifier(const GdCleanFile *file, GdVec *out) {
    if (!file->engine) {
        return;
    }
    const GdParsed *parsed = file->parsed;
    char *text = file->cmake ? gd_strip_cmake_comments(parsed->raw, parsed->len)
                             : gd_strip_comments(parsed->raw, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    size_t pos = 0;
    GdSpan word;
    while (gd_next_identifier(code, &pos, &word)) {
        const char *prefix = gd_prefix_of(word, file->port_prefixes);
        GdSite site = gd_layer_site(parsed, RULE_PORT, (size_t)(word.ptr - code.ptr));
        if (prefix != nullptr) {
            gd_report(out, site,
                      "\"%.*s\" has the prefix \"%s\" of a port or of original code, land a "
                      "contract that no game shapes",
                      (int)word.len, word.ptr, prefix);
        } else if (gd_ends_in_address(word)) {
            gd_report(out, site, "\"%.*s\" is named after an address of original code",
                      (int)word.len, word.ptr);
        }
    }
    free(text);
}

/** True when two spans hold the same text. */
static bool gd_same(GdSpan left, GdSpan right) {
    return left.len == right.len && memcmp(left.ptr, right.ptr, left.len) == 0;
}

/** The most parameters that a forwarder is compared over. One with more is a clean code finding. */
enum { GD_FORWARD_CAP = 16 };

/** The parameter names of one function or macro in order. */
typedef struct GdNames {
    GdSpan names[GD_FORWARD_CAP];
    size_t count;
} GdNames;

/** Reads the name of one parameter, which is its last word before an array bound. */
static GdSpan gd_param_name(GdSpan param) {
    const char *bound = memchr(param.ptr, '[', param.len);
    size_t at = bound != nullptr ? (size_t)(bound - param.ptr) : param.len;
    return gd_code_word_before(param, &at);
}

/** True when the parameter is an untyped pointer, so its function adapts a callback. */
static bool gd_is_untyped(GdSpan param) {
    return gd_find_word(param, "void") < param.len && memchr(param.ptr, '*', param.len) != nullptr;
}

/** Adds one parameter and returns false when no plain forwarder can have it. */
static bool gd_add_param(GdNames *out, GdSpan param) {
    param = gd_span_trim(param);
    if (param.len == 0 || gd_span_is(param, "void")) {
        return true;
    }
    bool nested = memchr(param.ptr, '(', param.len) != nullptr;
    if (nested || gd_is_untyped(param) || out->count == GD_FORWARD_CAP) {
        return false;
    }
    out->names[out->count] = gd_param_name(param);
    out->count++;
    return true;
}

/** Reads a parameter list whose opening parenthesis is next, and moves past it. */
static bool gd_take_params(GdSpan code, size_t *at, GdNames *out) {
    out->count = 0;
    if (!gd_code_take(code, at, "(")) {
        return false;
    }
    int depth = 1;
    size_t start = *at;
    for (size_t i = *at; i < code.len; i++) {
        char ch = code.ptr[i];
        depth += ch == '(' ? 1 : 0;
        depth -= ch == ')' ? 1 : 0;
        bool comma = ch == ',' && depth == 1;
        if (!comma && depth > 0) {
            continue;
        }
        if (!gd_add_param(out, (GdSpan){.ptr = code.ptr + start, .len = i - start})) {
            return false;
        }
        start = i + 1;
        if (depth == 0) {
            *at = start;
            return true;
        }
    }
    return false;
}

/** Moves past an argument list that hands on exactly the named parameters in their order. */
static bool gd_take_same_args(GdSpan code, size_t *at, const GdNames *names) {
    if (!gd_code_take(code, at, "(")) {
        return false;
    }
    for (size_t i = 0; i < names->count; i++) {
        if (i > 0 && !gd_code_take(code, at, ",")) {
            return false;
        }
        if (!gd_same(gd_code_take_word(code, at), names->names[i])) {
            return false;
        }
    }
    return gd_code_take(code, at, ")");
}

/** Reads a name of the engine that is next, which is empty when another word is. */
static GdSpan gd_take_engine_word(const GdCleanFile *file, GdSpan code, size_t *at) {
    size_t from = *at;
    (void)gd_code_take(code, &from, "::");
    GdSpan word = gd_code_take_word(code, &from);
    if (gd_prefix_of(word, file->engine_prefixes) == nullptr) {
        return (GdSpan){.ptr = word.ptr, .len = 0};
    }
    *at = from;
    return word;
}

/** Reports that a name only stands for a name of the engine. */
static void gd_report_alias(const GdCleanFile *file, GdSpan name, GdSpan engine, GdVec *out) {
    size_t offset = (size_t)(name.ptr - file->code.ptr);
    gd_report(out, gd_layer_site(file->parsed, RULE_ALIAS, offset),
              "\"%.*s\" only renames \"%.*s\" of the engine, use the engine name or add real work",
              (int)name.len, name.ptr, (int)engine.len, engine.ptr);
}

/** True when only blanks stand between the position and the end of the macro. */
static bool gd_macro_ends(GdSpan code, size_t at) {
    while (at < code.len && gd_is_blank(code.ptr[at])) {
        at++;
    }
    return at == code.len || code.ptr[at] == '\n' || code.ptr[at] == '\r';
}

/** Judges the macro whose name is next, which is an alias when it adds nothing to an engine name.
 */
static void gd_judge_macro(const GdCleanFile *file, size_t at, GdVec *out) {
    GdSpan code = file->code;
    GdSpan name = gd_code_take_word(code, &at);
    GdNames params = {.count = 0};
    bool callable = at < code.len && code.ptr[at] == '(';
    if (callable && !gd_take_params(code, &at, &params)) {
        return;
    }
    if (gd_macro_ends(code, at)) {
        return;
    }
    bool wrapped = gd_code_take(code, &at, "(");
    GdSpan engine = gd_take_engine_word(file, code, &at);
    if (engine.len == 0) {
        return;
    }
    bool same = !callable || gd_take_same_args(code, &at, &params);
    bool closed = !wrapped || gd_code_take(code, &at, ")");
    if (same && closed && gd_macro_ends(code, at)) {
        gd_report_alias(file, name, engine, out);
    }
}

/** Moves past the words that may stand between typedef or an equals sign and a type name. */
static void gd_skip_type_words(GdSpan code, size_t *at) {
    static const char *const words[] = {"const", "struct", "union", "enum"};
    size_t i = 0;
    while (i < sizeof words / sizeof words[0]) {
        size_t from = *at;
        bool same = gd_span_is(gd_code_take_word(code, &from), words[i]);
        *at = same ? from : *at;
        i = same ? 0 : i + 1;
    }
}

/** Judges the typedef whose type is next. A forward declaration keeps the name and passes. */
static void gd_judge_typedef(const GdCleanFile *file, size_t at, GdVec *out) {
    gd_skip_type_words(file->code, &at);
    GdSpan engine = gd_take_engine_word(file, file->code, &at);
    if (engine.len == 0) {
        return;
    }
    GdSpan name = gd_code_take_word(file->code, &at);
    bool plain = name.len > 0 && gd_code_take(file->code, &at, ";");
    if (plain && !gd_same(name, engine)) {
        gd_report_alias(file, name, engine, out);
    }
}

/** Judges the C++ alias whose name is next. */
static void gd_judge_using(const GdCleanFile *file, size_t at, GdVec *out) {
    GdSpan name = gd_code_take_word(file->code, &at);
    if (!gd_code_take(file->code, &at, "=")) {
        return;
    }
    gd_skip_type_words(file->code, &at);
    GdSpan engine = gd_take_engine_word(file, file->code, &at);
    if (engine.len > 0 && gd_code_take(file->code, &at, ";")) {
        gd_report_alias(file, name, engine, out);
    }
}

/** Judges the function whose whole body may hand its own parameters to an engine call. */
static void gd_judge_forwarder(const GdCleanFile *file, const GdFunc *func, GdVec *out) {
    GdSpan code = {.ptr = file->code.ptr, .len = func->end_off + 1};
    GdSpan head = {.ptr = code.ptr + func->head_off, .len = func->body_off - func->head_off};
    size_t at = func->head_off + gd_find_call(head, func->name);
    GdSpan name = gd_code_take_word(code, &at);
    GdNames params;
    if (!gd_take_params(code, &at, &params)) {
        return;
    }
    at = func->body_off;
    (void)gd_code_take(code, &at, "{");
    size_t next = at;
    if (gd_span_is(gd_code_take_word(code, &next), "return")) {
        at = next;
    }
    GdSpan engine = gd_take_engine_word(file, code, &at);
    if (engine.len == 0 || !gd_take_same_args(code, &at, &params)) {
        return;
    }
    if (gd_code_take(code, &at, ";") && gd_code_take(code, &at, "}")) {
        gd_report_alias(file, name, engine, out);
    }
}

/** Judges the declaration that a word of the code opens, if it opens one that can be an alias. */
static void gd_judge_opening(const GdCleanFile *file, GdSpan word, GdVec *out) {
    size_t begin = (size_t)(word.ptr - file->code.ptr);
    size_t after = begin + word.len;
    if (gd_span_is(word, GD_DEFINE) && gd_code_take_back(file->code, &begin, "#")) {
        gd_judge_macro(file, after, out);
    } else if (gd_span_is(word, "typedef")) {
        gd_judge_typedef(file, after, out);
    } else if (gd_span_is(word, "using")) {
        gd_judge_using(file, after, out);
    }
}

void gd_judge_engine_alias(const GdCleanFile *file, GdVec *out) {
    if (file->engine) {
        return;
    }
    const GdParsed *parsed = file->parsed;
    char *text = gd_strip_code(parsed->raw, parsed->len);
    GdCleanFile view = *file;
    view.code = (GdSpan){.ptr = text, .len = parsed->len};
    size_t pos = 0;
    GdSpan word;
    while (gd_next_identifier(view.code, &pos, &word)) {
        gd_judge_opening(&view, word, out);
    }
    for (size_t i = 0; i < parsed->funcs.count; i++) {
        gd_judge_forwarder(&view, gd_vec_at(&parsed->funcs, i), out);
    }
    free(text);
}

/** Reports a definition whose name has a prefix of the engine. */
static void gd_judge_defined(const GdCleanFile *file, GdSpan name, int line, GdVec *out) {
    const char *prefix = gd_prefix_of(name, file->engine_prefixes);
    if (prefix != nullptr) {
        GdSite site = {.rule = RULE_DEFINITION, .path = file->parsed->path, .line = line};
        gd_report(out, site,
                  "\"%.*s\" is defined here under the prefix \"%s\" of the engine, name it after "
                  "this port",
                  (int)name.len, name.ptr, prefix);
    }
}

void gd_judge_engine_definition(const GdCleanFile *file, GdVec *out) {
    if (file->engine) {
        return;
    }
    const GdParsed *parsed = file->parsed;
    for (size_t i = 0; i < parsed->funcs.count; i++) {
        const GdFunc *func = gd_vec_at(&parsed->funcs, i);
        gd_judge_defined(file, gd_span_of(func->name), func->line, out);
    }
    for (size_t i = 0; i < parsed->aggs.count; i++) {
        const GdAggregate *agg = gd_vec_at(&parsed->aggs, i);
        gd_judge_defined(file, gd_span_of(agg->name), agg->line, out);
    }
    char *text = gd_strip_code(parsed->raw, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    size_t pos = 0;
    size_t at = 0;
    while (gd_next_whole_word(code, &pos, GD_DEFINE, &at)) {
        size_t hash = at;
        size_t next = at + strlen(GD_DEFINE);
        if (gd_code_take_back(code, &hash, "#")) {
            GdSpan name = gd_code_take_word(code, &next);
            gd_judge_defined(file, name, gd_lines_of(&parsed->lines, at), out);
        }
    }
    free(text);
}
