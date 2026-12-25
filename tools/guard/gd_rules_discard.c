#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_text.h"

/** Rule id for a result that reports an error or a cut and is thrown away by a void cast. */
static const char *const RULE_DISCARD = "clean.no-void-error-discard";

/** The calls whose result says that something failed or did not fit, sorted by name. */
static const char *const GD_CHECKED_CALLS[] = {
    "fclose", "fflush", "fgetpos", "fread",  "freopen", "fscanf",  "fseek",    "fsetpos",
    "ftell",  "fwrite", "mkstemp", "remove", "rename",  "scanf",   "setvbuf",  "snprintf",
    "sscanf", "strtod", "strtof",  "strtol", "strtoll", "strtoul", "strtoull", "vsnprintf"};

/** Moves past white space and the backslashes that continue a macro line. */
static size_t gd_skip_blank(GdSpan code, size_t at) {
    while (at < code.len && (gd_is_space(code.ptr[at]) || code.ptr[at] == '\\')) {
        at++;
    }
    return at;
}

/** Moves past the token when it is next in the code. */
static bool gd_take(GdSpan code, size_t *at, const char *token) {
    size_t from = gd_skip_blank(code, *at);
    size_t len = strlen(token);
    if (from + len > code.len || memcmp(code.ptr + from, token, len) != 0) {
        return false;
    }
    *at = from + len;
    return true;
}

/** Moves back over the token when it ends just before the position. */
static bool gd_take_back(GdSpan code, size_t *at, const char *token) {
    size_t end = *at;
    while (end > 0 && (gd_is_space(code.ptr[end - 1]) || code.ptr[end - 1] == '\\')) {
        end--;
    }
    size_t len = strlen(token);
    if (end < len || memcmp(code.ptr + end - len, token, len) != 0) {
        return false;
    }
    *at = end - len;
    return true;
}

/** Reads the identifier that is next in the code, which may be empty. */
static GdSpan gd_take_name(GdSpan code, size_t *at) {
    size_t from = gd_skip_blank(code, *at);
    size_t end = from;
    while (end < code.len && gd_is_word(code.ptr[end])) {
        end++;
    }
    *at = end;
    return (GdSpan){.ptr = code.ptr + from, .len = end - from};
}

/** Returns where the operand starts when the word void at this place is a cast, else zero. */
static size_t gd_cast_operand(GdSpan code, size_t word) {
    size_t before = word;
    size_t after = word + strlen("void");
    if (gd_take_back(code, &before, "(")) {
        return gd_take(code, &after, ")") ? after : 0;
    }
    bool named = gd_take_back(code, &before, "<") && gd_take_back(code, &before, "static_cast") &&
                 (before == 0 || !gd_is_word(code.ptr[before - 1]));
    return named && gd_take(code, &after, ">") && gd_take(code, &after, "(") ? after : 0;
}

/** Returns the checked call that starts the operand, through parens and std, or null. */
static const char *gd_discarded_call(GdSpan code, size_t at) {
    size_t open = 0;
    while (gd_take(code, &at, "(")) {
        open++;
    }
    (void)gd_take(code, &at, "::");
    GdSpan name = gd_take_name(code, &at);
    if (gd_span_is(name, "std") && gd_take(code, &at, "::")) {
        name = gd_take_name(code, &at);
    }
    while (open > 0 && gd_take(code, &at, ")")) {
        open--;
    }
    if (!gd_take(code, &at, "(")) {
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
    char *text = gd_strip_comments(parsed->raw, parsed->len);
    gd_blank_literals(text, parsed->len);
    GdSpan code = {.ptr = text, .len = parsed->len};
    size_t from = 0;
    while (from < code.len) {
        GdSpan rest = {.ptr = code.ptr + from, .len = code.len - from};
        size_t found = gd_find_word(rest, "void");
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
