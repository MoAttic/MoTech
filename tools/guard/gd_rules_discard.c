#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_code.h"

/** Rule id for a result that reports an error or a cut and is thrown away by a void cast. */
static const char *const RULE_DISCARD = "clean.no-void-error-discard";

/** The calls whose result says that something failed or did not fit, sorted by name. */
static const char *const GD_CHECKED_CALLS[] = {
    "fclose", "fflush", "fgetpos", "fread",  "freopen", "fscanf",  "fseek",    "fsetpos",
    "ftell",  "fwrite", "mkstemp", "remove", "rename",  "scanf",   "setvbuf",  "snprintf",
    "sscanf", "strtod", "strtof",  "strtol", "strtoll", "strtoul", "strtoull", "vsnprintf"};

/** The cast target that throws a result away. */
static const char *const GD_VOID = "void";

/** The other words that can make up the type of a cast, besides the names that end in _t. */
static const char *const GD_TYPE_WORDS[] = {"bool",  "char",   "const",    "double",  "enum",
                                            "float", "int",    "long",     "short",   "signed",
                                            "std",   "struct", "unsigned", "volatile"};

/** True when the word can stand inside the parentheses of a cast. */
static bool gd_is_type_word(GdSpan word) {
    if (gd_span_is(word, GD_VOID)) {
        return true;
    }
    for (size_t i = 0; i < sizeof GD_TYPE_WORDS / sizeof GD_TYPE_WORDS[0]; i++) {
        if (gd_span_is(word, GD_TYPE_WORDS[i])) {
            return true;
        }
    }
    return word.len > 2 && memcmp(word.ptr + word.len - 2, "_t", 2) == 0;
}

/** Moves past a cast such as (size_t) or (const char *) when one is next. */
static bool gd_take_c_cast(GdSpan code, size_t *at) {
    size_t from = *at;
    if (!gd_code_take(code, &from, "(")) {
        return false;
    }
    size_t words = 0;
    while (true) {
        if (gd_code_take(code, &from, "::") || gd_code_take(code, &from, "*")) {
            continue;
        }
        GdSpan name = gd_code_take_word(code, &from);
        if (name.len == 0) {
            break;
        }
        if (!gd_is_type_word(name)) {
            return false;
        }
        words++;
    }
    if (words == 0 || !gd_code_take(code, &from, ")")) {
        return false;
    }
    *at = from;
    return true;
}

/** Moves past static_cast<T>( when it is next, leaving its operand. */
static bool gd_take_named_cast(GdSpan code, size_t *at) {
    size_t from = *at;
    GdSpan name = gd_code_take_word(code, &from);
    if (!gd_span_is(name, "static_cast") || !gd_code_take(code, &from, "<")) {
        return false;
    }
    size_t depth = 1;
    for (; from < code.len && depth > 0; from++) {
        depth += code.ptr[from] == '<';
        depth -= code.ptr[from] == '>';
    }
    if (depth != 0 || !gd_code_take(code, &from, "(")) {
        return false;
    }
    *at = from;
    return true;
}

/** Returns where the operand starts when the word void at this place is a cast, else zero. */
static size_t gd_cast_operand(GdSpan code, size_t word) {
    size_t before = word;
    size_t after = word + strlen(GD_VOID);
    if (gd_code_take_back(code, &before, "(")) {
        return gd_code_take(code, &after, ")") ? after : 0;
    }
    bool named =
        gd_code_take_back(code, &before, "<") && gd_code_take_back(code, &before, "static_cast");
    bool glued = before > 0 && gd_is_word(code.ptr[before - 1]);
    named = named && !glued;
    return named && gd_code_take(code, &after, ">") && gd_code_take(code, &after, "(") ? after : 0;
}

/**
 * Returns the checked call that starts the operand, through casts, parentheses and std, or null.
 */
static const char *gd_discarded_call(GdSpan code, size_t at) {
    size_t open = 0;
    while (true) {
        if (gd_take_c_cast(code, &at) || gd_take_named_cast(code, &at)) {
            continue;
        }
        if (!gd_code_take(code, &at, "(")) {
            break;
        }
        open++;
    }
    (void)gd_code_take(code, &at, "::");
    GdSpan name = gd_code_take_word(code, &at);
    if (gd_span_is(name, "std") && gd_code_take(code, &at, "::")) {
        name = gd_code_take_word(code, &at);
    }
    while (open > 0 && gd_code_take(code, &at, ")")) {
        open--;
    }
    if (!gd_code_take(code, &at, "(")) {
        return nullptr;
    }
    for (size_t i = 0; i < sizeof GD_CHECKED_CALLS / sizeof GD_CHECKED_CALLS[0]; i++) {
        if (gd_span_is(name, GD_CHECKED_CALLS[i])) {
            return GD_CHECKED_CALLS[i];
        }
    }
    return nullptr;
}

void gd_judge_void_discard(const GdCleanFile *file, GdVec *out) {
    const GdParsed *parsed = file->parsed;
    char *text = gd_strip_code(parsed->raw, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    size_t from = 0;
    while (from < code.len) {
        GdSpan rest = {.ptr = code.ptr + from, .len = code.len - from};
        size_t found = gd_find_word(rest, GD_VOID);
        if (found == rest.len) {
            break;
        }
        size_t word = from + found;
        from = word + 1;
        size_t operand = gd_cast_operand(code, word);
        const char *call = operand != 0 ? gd_discarded_call(code, operand) : nullptr;
        if (call != nullptr) {
            GdSite site = {.rule = RULE_DISCARD,
                           .path = parsed->path,
                           .line = gd_lines_of(&parsed->lines, word)};
            gd_report(out, site,
                      "%s reports an error or a cut, check it instead of casting it away", call);
        }
    }
    free(text);
}
