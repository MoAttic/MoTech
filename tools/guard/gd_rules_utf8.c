#include <string.h>

#include "gd_clean.h"
#include "gd_code.h"

/** Rule id for string handling that leaves the UTF-8 passthrough contract. */
static const char *const RULE_UTF8 = "boundary.utf8-passthrough";

/** The type and the two members of the contract. Their names are its own, so a word finds them. */
static const char *const TYPE_NAME = "MoTechUtf8";
static const char *const BYTES_NAME = "utf8_bytes";
static const char *const SIZE_NAME = "utf8_size";

/** Calls that stop at a NUL byte, map a case or class one byte, none of which a view allows. */
static const char *const BYTE_CALLS[] = {
    "strlen",  "strnlen", "strcmp",  "strncmp", "strcasecmp", "strncasecmp", "strcpy",
    "strncpy", "strcat",  "strncat", "strstr",  "strchr",     "strrchr",     "strtok",
    "strdup",  "strndup", "stpcpy",  "toupper", "tolower",    "isalpha",     "isalnum",
    "isupper", "islower", "isprint", "ispunct", "isspace",    "mbstowcs",
};

/** Records one finding at an offset of a file. */
static void report(const GdParsed *parsed, size_t at, const char *what, GdVec *out) {
    int line = gd_lines_of(&parsed->lines, at);
    gd_report(out, (GdSite){.rule = RULE_UTF8, .path = parsed->path, .line = line},
              "%s, use the calls of motech/utf8.h", what);
}

/** True when the code after a member writes it. */
static bool written_after(GdSpan code, size_t at) {
    static const char *const writes[] = {"+=", "-=", "++", "--"};
    for (size_t i = 0; i < sizeof writes / sizeof writes[0]; i++) {
        size_t from = at;
        if (gd_code_take(code, &from, writes[i])) {
            return true;
        }
    }
    return gd_code_take(code, &at, "=") && !gd_code_take(code, &at, "=");
}

/** True when a step or a count stands before the object of the member at the offset. */
static bool written_before(GdSpan code, size_t at) {
    while (gd_code_take_back(code, &at, ".") || gd_code_take_back(code, &at, "->")) {
        (void)gd_code_word_before(code, &at);
    }
    return gd_code_take_back(code, &at, "++") || gd_code_take_back(code, &at, "--");
}

/** Returns the name of the call that holds the offset in its arguments, or an empty span. */
static GdSpan call_around(GdSpan code, size_t at) {
    int depth = 0;
    while (at > 0) {
        char ch = code.ptr[--at];
        if (ch == ';' || ch == '{' || ch == '}') {
            break;
        }
        depth += ch == ')' ? 1 : 0;
        if (ch != '(') {
            continue;
        }
        if (depth > 0) {
            depth--;
            continue;
        }
        size_t before = at;
        GdSpan name = gd_code_word_before(code, &before);
        if (name.len > 0) {
            return name;
        }
    }
    return (GdSpan){.ptr = code.ptr, .len = 0};
}

/** True when the call is one that reads bytes as a C string or as single letters. */
static bool is_byte_call(GdSpan name) {
    for (size_t i = 0; i < sizeof BYTE_CALLS / sizeof BYTE_CALLS[0]; i++) {
        if (gd_span_is(name, BYTE_CALLS[i])) {
            return true;
        }
    }
    return false;
}

/** True when the member at the offset is written. */
static bool is_written(GdSpan code, size_t word, const char *member) {
    return written_after(code, word + strlen(member)) || written_before(code, word);
}

/** Judges one use of the size member. */
static void judge_size(const GdParsed *parsed, GdSpan code, size_t word, GdVec *out) {
    if (is_written(code, word, SIZE_NAME)) {
        report(parsed, word, "a view is written by hand", out);
    }
}

/** Judges one use of the bytes member. */
static void judge_bytes(const GdParsed *parsed, GdSpan code, size_t word, GdVec *out) {
    if (is_written(code, word, BYTES_NAME)) {
        report(parsed, word, "a view is written by hand", out);
    } else if (is_byte_call(call_around(code, word))) {
        report(parsed, word, "the bytes of a view reach a call that reads a C string", out);
    }
}

/** True when a brace list with something in it starts at the offset. */
static bool filled_braces(GdSpan code, size_t at) {
    return gd_code_take(code, &at, "{") && !gd_code_take(code, &at, "}");
}

/** True when the type at the offset heads a compound literal that holds something. */
static bool heads_literal(GdSpan code, size_t word) {
    size_t before = word;
    size_t at = word + strlen(TYPE_NAME);
    return gd_code_take_back(code, &before, "(") && gd_code_take(code, &at, ")") &&
           filled_braces(code, at);
}

/** True when the type at the offset declares a name that braces fill. */
static bool declares_filled(GdSpan code, size_t word) {
    size_t at = word + strlen(TYPE_NAME);
    if (gd_code_take_word(code, &at).len == 0) {
        return false;
    }
    while (gd_code_take(code, &at, "[")) {
        while (at < code.len && !gd_code_take(code, &at, "]")) {
            at++;
        }
    }
    return gd_code_take(code, &at, "=") && filled_braces(code, at);
}

/** Judges one place of the type: a compound literal or an initializer builds a view by hand. */
static void judge_type(const GdParsed *parsed, GdSpan code, size_t word, GdVec *out) {
    if (heads_literal(code, word) || declares_filled(code, word)) {
        report(parsed, word, "a view is built by hand", out);
    }
}

void gd_judge_utf8_passthrough(const GdCleanFile *file, GdVec *out) {
    if (file->utf8_owner) {
        gd_judge_utf8_knowledge(file, out);
        return;
    }
    gd_judge_each_word(file->parsed, TYPE_NAME, judge_type, out);
    gd_judge_each_word(file->parsed, BYTES_NAME, judge_bytes, out);
    gd_judge_each_word(file->parsed, SIZE_NAME, judge_size, out);
}
