#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_code.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Size bounds of public headers and library sources, in lines. */
enum { GD_MAX_HEADER_LINES = 400, GD_MAX_SOURCE_LINES = 1050 };

/** Compiler extension words that are banned in strict ISO C23. */
static const char *const GD_EXTENSION_WORDS[] = {"__attribute__", "__extension__", "__inline__"};

/** Row of the one extension word that the attribute_allow files of the config may use. */
enum { GD_ATTRIBUTE_ROW = 0 };

/** Words that mark unfinished work. */
static const char *const GD_PLACEHOLDERS[] = {"TODO", "FIXME", "XXX", "HACK"};

/** Headers that tie code to one operating system. */
static const char *const GD_OS_HEADERS[] = {"unistd.h", "strings.h", "pthread.h",
                                            "dlfcn.h",  "fcntl.h",   "dirent.h",
                                            "ftw.h",    "windows.h", "winsock2.h"};

/** Folders of OS headers whose every header is forbidden. */
static const char *const GD_OS_FOLDERS[] = {"sys/", "mach/", "android/"};

/** Platform macros whose conditional use is forbidden. */
static const char *const GD_PLATFORMS[] = {"_WIN32",      "_WIN64",   "__linux__", "__APPLE__",
                                           "__ANDROID__", "__unix__", "__posix__"};

/** Words that open a statement and so never start an exported function definition. */
static const char *const GD_STATEMENT_WORDS[] = {"static", "typedef", "return", "if",
                                                 "while",  "for",     "switch"};

/** Rule id of the header guard check. */
static const char *const RULE_GUARD = "c23.header-guard";

/** Rule id of the stdio leak check. */
static const char *const RULE_STDIO = "c23.no-stdio-leak";

/** Rule id of the banned call check. */
static const char *const RULE_BANNED = "c23.banned-api";

/** Rule id of the banned include check. */
static const char *const RULE_BANNED_INCLUDE = "c23.banned-include";

/** Rule id of the compiler extension check. */
static const char *const RULE_EXTENSION = "c23.no-compiler-ext";

/** Rule id of the OS header check. */
static const char *const RULE_OS_HEADER = "os.agnostic-core";

/** Rule id of the platform conditional check. */
static const char *const RULE_OS_IFDEF = "os.no-platform-ifdef";

/** Rule id of the placeholder check. */
static const char *const RULE_PLACEHOLDER = "c23.no-todo-placeholder";

/** Rule id of the warning suppression check. */
static const char *const RULE_SUPPRESS = "c23.no-warning-suppression";

/** Rule id of the symbol prefix check. */
static const char *const RULE_PREFIX = "api.symbol-prefix";

/** Rule id of the public header size bound. */
static const char *const RULE_SIZE_HEADER = "size.header-bound";

/** Rule id of the library source size bound. */
static const char *const RULE_SIZE_SOURCE = "size.source-bound";

/** Everything the line checks need to know about the file being scanned. */
typedef struct GdUnit {
    const GdFile *file;
    const GdConfig *cfg;
    bool is_header;
    bool is_source;
    bool os_free;
    bool fprintf_ok;
    bool attribute_ok;
    bool cpp;
} GdUnit;

/** Returns the listed name that the word between start and end calls, or null. */
static const char *gd_called_name(GdSpan code, size_t start, size_t end, const GdVec *names) {
    size_t at = end;
    while (at < code.len && gd_is_blank(code.ptr[at])) {
        at++;
    }
    if (at >= code.len || code.ptr[at] != '(') {
        return nullptr;
    }
    GdSpan word = {.ptr = code.ptr + start, .len = end - start};
    for (size_t n = 0; n < names->count; n++) {
        if (gd_span_is(word, gd_list_get(names, n))) {
            return gd_list_get(names, n);
        }
    }
    return nullptr;
}

/** Returns the first name of the list that the line calls, or null. */
static const char *gd_first_call(GdSpan code, const GdVec *names) {
    size_t i = 0;
    while (i < code.len) {
        if (!gd_is_word(code.ptr[i])) {
            i++;
            continue;
        }
        size_t end = i;
        while (end < code.len && gd_is_word(code.ptr[end])) {
            end++;
        }
        const char *hit = gd_called_name(code, i, end, names);
        if (hit != nullptr) {
            return hit;
        }
        i = end;
    }
    return nullptr;
}

/** True when the line is a pragma directive that begins with the given text. */
static bool gd_is_pragma(GdSpan code, const char *what) {
    GdSpan word;
    GdSpan rest;
    return gd_directive(code, &word, &rest) && gd_span_is(word, "pragma") &&
           gd_span_starts(rest, what);
}

/** True when the line is a directive that renumbers the lines the compiler reports. */
static bool gd_is_line_directive(GdSpan code) {
    GdSpan word;
    GdSpan rest;
    return gd_directive(code, &word, &rest) && gd_span_is(word, "line");
}

/** Checks the banned calls and the compiler extensions of one code line. */
static void gd_unit_bans(const GdUnit *unit, GdSpan code, int line, GdVec *out) {
    const char *hit = gd_first_call(code, gd_cfg_list(unit->cfg, GD_KEY_BANNED_CALLS));
    GdSite banned = {.rule = RULE_BANNED, .path = unit->file->path, .line = line};
    GdSite extension = {.rule = RULE_EXTENSION, .path = unit->file->path, .line = line};
    if (hit != nullptr) {
        gd_report(out, banned, "Unsafe legacy C function \"%s()\" is banned", hit);
    }
    for (size_t i = 0; i < sizeof GD_EXTENSION_WORDS / sizeof GD_EXTENSION_WORDS[0]; i++) {
        bool allowed = i == GD_ATTRIBUTE_ROW && unit->attribute_ok;
        if (!allowed && gd_find_word(code, GD_EXTENSION_WORDS[i]) < code.len) {
            gd_report(out, extension, "Compiler extension \"%s\" is banned in strict ISO C23",
                      GD_EXTENSION_WORDS[i]);
        }
    }
    if (!unit->cpp && gd_is_pragma(code, "once")) {
        gd_report(out, extension,
                  "Compiler extension \"#pragma once\" is banned in strict ISO C23");
    }
    if (gd_is_line_directive(code)) {
        gd_report(out, extension, "Directive \"#line\" hides the real place of code and is banned");
    }
}

/** Checks the stdio leak rule of one code line of a library source. */
static void gd_unit_stdio(const GdUnit *unit, GdSpan code, int line, GdVec *out) {
    GdSite site = {.rule = RULE_STDIO, .path = unit->file->path, .line = line};
    if (gd_first_call(code, gd_cfg_list(unit->cfg, GD_KEY_STDIO_CALLS)) != nullptr) {
        gd_report(out, site, "library code must route diagnostics through the log seam, not stdio");
    }
    if (!unit->fprintf_ok && gd_find_call(code, "fprintf") < code.len) {
        gd_report(out, site, "only the configured default sink may call fprintf");
    }
}

/** Reads an identifier at pos and returns the position after it, or pos when none starts there. */
static size_t gd_read_ident(GdSpan text, size_t pos, GdSpan *ident) {
    size_t end = pos;
    *ident = (GdSpan){.ptr = text.ptr + pos, .len = 0};
    if (end < text.len && gd_is_digit(text.ptr[end])) {
        return pos;
    }
    while (end < text.len && gd_is_word(text.ptr[end])) {
        end++;
    }
    ident->len = end - pos;
    return end;
}

/** True for a blank, and for a pointer star when stars is set. */
static bool gd_in_run(char ch, bool stars) {
    bool star = stars && ch == '*';
    return gd_is_blank(ch) || star;
}

/** True for a word that stands before the type name of a declaration. */
static bool gd_is_type_lead(GdSpan ident) {
    bool tagged = gd_span_is(ident, "struct") || gd_span_is(ident, "enum");
    return gd_span_is(ident, "const") || tagged;
}

/** Counts the blanks, and the pointer stars when stars is set, that start at pos. */
static size_t gd_blank_run(GdSpan text, size_t pos, bool stars) {
    size_t at = pos;
    while (at < text.len && gd_in_run(text.ptr[at], stars)) {
        at++;
    }
    return at - pos;
}

/** Reads the type words of a declaration and leaves pos right after them. */
static bool gd_read_type(GdSpan line, size_t *pos) {
    GdSpan ident;
    *pos = gd_read_ident(line, *pos, &ident);
    while (ident.len > 0 && gd_is_type_lead(ident)) {
        size_t gap = gd_blank_run(line, *pos, false);
        if (gap == 0) {
            break;
        }
        *pos = gd_read_ident(line, *pos + gap, &ident);
    }
    return ident.len > 0;
}

/** Finds the name of a function defined at the start of a line, if the line starts one. */
static bool gd_exported_name(GdSpan line, GdSpan *name) {
    size_t pos = 0;
    if (!gd_read_type(line, &pos)) {
        return false;
    }
    size_t gap = gd_blank_run(line, pos, true);
    if (gap == 0) {
        return false;
    }
    pos = gd_read_ident(line, pos + gap, name);
    pos += gd_blank_run(line, pos, false);
    return name->len > 0 && pos < line.len && line.ptr[pos] == '(';
}

/** True when a line starts with one of the words that are never an exported function. */
static bool gd_starts_statement(GdSpan line) {
    size_t end = 0;
    while (end < line.len && !gd_is_space(line.ptr[end])) {
        end++;
    }
    GdSpan first = {.ptr = line.ptr, .len = end};
    for (size_t i = 0; i < sizeof GD_STATEMENT_WORDS / sizeof GD_STATEMENT_WORDS[0]; i++) {
        if (gd_span_is(first, GD_STATEMENT_WORDS[i])) {
            return true;
        }
    }
    return false;
}

/** Checks that an exported function of a library source carries the symbol prefix. */
static void gd_unit_prefix(const GdUnit *unit, GdSpan code, int line, GdVec *out) {
    const char *prefix = gd_cfg_one(unit->cfg, GD_KEY_SYMBOL_PREFIX);
    if (code.len == 0 || strchr(" \t#}{", code.ptr[0]) != nullptr ||
        !gd_ends_with(unit->file->path, ".c")) {
        return;
    }
    GdSpan name;
    if (!gd_exported_name(code, &name) || gd_starts_statement(code) ||
        gd_span_starts(name, prefix)) {
        return;
    }
    gd_report(out, (GdSite){.rule = RULE_PREFIX, .path = unit->file->path, .line = line},
              "Exported function \"%.*s\" must start with \"%s\" or be static", (int)name.len,
              name.ptr, prefix);
}

/** True when a header include names an OS specific header. */
static bool gd_is_os_header(GdSpan name) {
    for (size_t i = 0; i < sizeof GD_OS_HEADERS / sizeof GD_OS_HEADERS[0]; i++) {
        if (gd_span_is(name, GD_OS_HEADERS[i])) {
            return true;
        }
    }
    for (size_t i = 0; i < sizeof GD_OS_FOLDERS / sizeof GD_OS_FOLDERS[0]; i++) {
        if (gd_span_starts(name, GD_OS_FOLDERS[i])) {
            return true;
        }
    }
    return false;
}

/** Reads the name inside angle brackets at the start of text, or an empty span. */
static GdSpan gd_angle_name(GdSpan text) {
    GdSpan name = {.ptr = text.ptr + 1, .len = 0};
    if (text.len < 2 || text.ptr[0] != '<') {
        return (GdSpan){.ptr = text.ptr, .len = 0};
    }
    while (1 + name.len < text.len && text.ptr[1 + name.len] != '>') {
        name.len++;
    }
    return name;
}

/** Checks a platform conditional directive and reports the first platform it names. */
static void gd_unit_platform(const GdUnit *unit, GdSpan rest, int line, GdVec *out) {
    for (size_t i = 0; i < sizeof GD_PLATFORMS / sizeof GD_PLATFORMS[0]; i++) {
        if (gd_find_text(rest, GD_PLATFORMS[i]) < rest.len) {
            gd_report(out, (GdSite){.rule = RULE_OS_IFDEF, .path = unit->file->path, .line = line},
                      "Platform conditional (%s) is forbidden in OS agnostic core",
                      GD_PLATFORMS[i]);
            return;
        }
    }
}

/** Checks the OS isolation rules of one raw line. */
static void gd_unit_os(const GdUnit *unit, GdSpan raw, int line, GdVec *out) {
    GdSpan word;
    GdSpan rest;
    if (unit->os_free || !gd_directive(raw, &word, &rest)) {
        return;
    }
    if (gd_span_is(word, "include")) {
        GdSpan name = gd_angle_name(rest);
        if (name.len > 0 && gd_is_os_header(name)) {
            gd_report(out, (GdSite){.rule = RULE_OS_HEADER, .path = unit->file->path, .line = line},
                      "OS specific header <%.*s> is forbidden, inject a host seam", (int)name.len,
                      name.ptr);
        }
        return;
    }
    bool opens = gd_span_is(word, "if") || gd_span_is(word, "ifdef") || gd_span_is(word, "ifndef");
    if (opens || gd_span_is(word, "elif")) {
        gd_unit_platform(unit, rest, line, out);
    }
}

/** Checks one raw line for an include of a header the config bans. */
static void gd_unit_include(const GdUnit *unit, GdSpan raw, int line, GdVec *out) {
    GdSpan word;
    GdSpan rest;
    if (!gd_directive(raw, &word, &rest) || !gd_span_is(word, "include")) {
        return;
    }
    GdSpan name = gd_angle_name(rest);
    const GdVec *banned = gd_cfg_list(unit->cfg, GD_KEY_BANNED_INCLUDES);
    for (size_t i = 0; i < banned->count; i++) {
        if (gd_span_is(name, gd_list_get(banned, i))) {
            gd_report(out,
                      (GdSite){.rule = RULE_BANNED_INCLUDE, .path = unit->file->path, .line = line},
                      "Header <%s> is banned", gd_list_get(banned, i));
        }
    }
}

/** Checks one raw line for an unfinished work marker. */
static void gd_unit_placeholder(const GdUnit *unit, GdSpan raw, int line, GdVec *out) {
    for (size_t i = 0; i < sizeof GD_PLACEHOLDERS / sizeof GD_PLACEHOLDERS[0]; i++) {
        if (gd_find_word(raw, GD_PLACEHOLDERS[i]) < raw.len) {
            gd_report(out,
                      (GdSite){.rule = RULE_PLACEHOLDER, .path = unit->file->path, .line = line},
                      "Unfinished placeholder \"%s\" is forbidden", GD_PLACEHOLDERS[i]);
            return;
        }
    }
}

/** True when a line holds a capital letter that starts an unfinished work marker. */
static bool gd_may_mark(GdSpan raw) {
    bool marked = memchr(raw.ptr, 'T', raw.len) != nullptr ||
                  memchr(raw.ptr, 'F', raw.len) != nullptr ||
                  memchr(raw.ptr, 'X', raw.len) != nullptr;
    return marked || memchr(raw.ptr, 'H', raw.len) != nullptr;
}

/** Walks the lines of a file, giving each check the code view and the raw view of one line. */
static void gd_unit_lines(const GdUnit *unit, GdVec *out) {
    const GdFile *file = unit->file;
    char *code = gd_strip_comments(file->text, file->len);
    size_t pos = 0;
    GdSpan line;
    int number = 0;
    while (gd_next_line(code, file->len, &pos, &line)) {
        number++;
        GdSpan raw = {.ptr = file->text + (line.ptr - code), .len = line.len};
        bool call = memchr(line.ptr, '(', line.len) != nullptr;
        bool hash = memchr(line.ptr, '#', line.len) != nullptr;
        if (call || hash || memchr(line.ptr, '_', line.len) != nullptr) {
            gd_unit_bans(unit, line, number, out);
        }
        if (unit->is_source && call) {
            gd_unit_stdio(unit, line, number, out);
            gd_unit_prefix(unit, line, number, out);
        }
        if (hash) {
            gd_unit_os(unit, raw, number, out);
            gd_unit_include(unit, raw, number, out);
        }
        if (gd_may_mark(raw)) {
            gd_unit_placeholder(unit, raw, number, out);
        }
    }
    free(code);
}

/** Builds the guard macro a public header must use, from the prefix and the file stem. */
static void gd_guard_name(const GdUnit *unit, GdBuf *want) {
    char stem[GD_NAME_CAP];
    gd_stem(unit->file->path, stem, sizeof stem);
    gd_buf_puts(want, gd_cfg_one(unit->cfg, GD_KEY_GUARD_PREFIX));
    for (size_t i = 0; stem[i] != '\0'; i++) {
        char up = (stem[i] >= 'a' && stem[i] <= 'z') ? (char)(stem[i] - 'a' + 'A') : stem[i];
        gd_buf_add(want, &up, 1);
    }
    gd_buf_puts(want, "_H");
}

/** True when the first two lines of a file are the guard pair for the macro. */
static bool gd_has_guard_pair(const GdFile *file, const char *macro) {
    size_t pos = 0;
    GdSpan first;
    GdSpan second;
    if (!gd_next_line(file->text, file->len, &pos, &first) ||
        !gd_next_line(file->text, file->len, &pos, &second)) {
        return false;
    }
    GdBuf want = {.data = nullptr, .len = 0, .cap = 0};
    gd_buf_addf(&want, "#ifndef %s", macro);
    bool ok = gd_span_is(gd_span_trim(first), want.data);
    want.len = 0;
    gd_buf_addf(&want, "#define %s", macro);
    ok = ok && gd_span_is(gd_span_trim(second), want.data);
    gd_buf_free(&want);
    return ok;
}

/** Checks the guard macro pair and the line bound of one public header. */
static void gd_unit_header(const GdUnit *unit, GdVec *out) {
    const GdFile *file = unit->file;
    GdBuf macro = {.data = nullptr, .len = 0, .cap = 0};
    gd_guard_name(unit, &macro);
    if (!gd_has_guard_pair(file, macro.data)) {
        gd_report(out, (GdSite){.rule = RULE_GUARD, .path = file->path, .line = 1},
                  "Public header must start with #ifndef %s and #define %s", macro.data,
                  macro.data);
    }
    int lines = gd_count_lines(file->text, file->len);
    if (lines > GD_MAX_HEADER_LINES) {
        gd_report(out, (GdSite){.rule = RULE_SIZE_HEADER, .path = file->path, .line = lines},
                  "Public header has %d lines (limit %d)", lines, GD_MAX_HEADER_LINES);
    }
    gd_buf_free(&macro);
}

/** Checks the line bound of one library source. */
static void gd_unit_source_size(const GdUnit *unit, GdVec *out) {
    int lines = gd_count_lines(unit->file->text, unit->file->len);
    if (lines > GD_MAX_SOURCE_LINES) {
        gd_report(out, (GdSite){.rule = RULE_SIZE_SOURCE, .path = unit->file->path, .line = lines},
                  "Source file has %d lines (limit %d)", lines, GD_MAX_SOURCE_LINES);
    }
}

/** True when some place of the line starts a word with the marker, as its longer forms do. */
static bool gd_starts_a_word(GdSpan raw, const char *marker) {
    size_t from = 0;
    while (from < raw.len) {
        GdSpan rest = {.ptr = raw.ptr + from, .len = raw.len - from};
        size_t at = gd_find_text(rest, marker);
        if (at == rest.len) {
            return false;
        }
        if (from + at == 0 || !gd_is_word(raw.ptr[from + at - 1])) {
            return true;
        }
        from += at + 1;
    }
    return false;
}

/** True when the line holds a warning suppression, naming it in what. */
static bool gd_has_suppression(GdSpan raw, const char **what) {
    if (gd_is_pragma(raw, "GCC diagnostic") || gd_is_pragma(raw, "clang diagnostic")) {
        *what = "#pragma diagnostic";
        return true;
    }
    if (gd_starts_a_word(raw, "NOLINT")) {
        *what = "NOLINT";
        return true;
    }
    return false;
}

/** Checks one file for warning suppressions. */
static void gd_unit_suppress(const GdFile *file, GdVec *out) {
    size_t pos = 0;
    int number = 0;
    GdSpan line;
    while (gd_next_line(file->text, file->len, &pos, &line)) {
        number++;
        const char *what = nullptr;
        if (gd_has_suppression(line, &what)) {
            gd_report(out, (GdSite){.rule = RULE_SUPPRESS, .path = file->path, .line = number},
                      "Warning suppression \"%s\" is forbidden, fix the underlying code", what);
        }
    }
}

/** True when the CMake word switches warnings off or keeps them from failing the build. */
static bool gd_is_cmake_suppression(GdSpan word) {
    return gd_span_is(word, "-w") || gd_span_is(word, "-Wno-error") ||
           gd_span_starts(word, "-Wno-error=");
}

/** Checks one CMake file for switches that suppress warnings. */
static void gd_unit_cmake_suppress(const GdFile *file, GdVec *out) {
    char *text = gd_strip_cmake_comments(file->text, file->len);
    GdSpan code = {.ptr = text, .len = file->len};
    GdLines lines = gd_lines_build(text, file->len);
    size_t pos = 0;
    GdSpan word;
    while (gd_next_cmake_word(code, &pos, &word)) {
        if (gd_is_cmake_suppression(word)) {
            int line = gd_lines_of(&lines, (size_t)(word.ptr - text));
            gd_report(out, (GdSite){.rule = RULE_SUPPRESS, .path = file->path, .line = line},
                      "Warning suppression \"%.*s\" is forbidden, fix the underlying code",
                      (int)word.len, word.ptr);
        }
    }
    gd_lines_free(&lines);
    free(text);
}

/** Describes how one file takes part in the checks, from the config. */
static GdUnit gd_unit_of(const GdFile *file, const GdConfig *cfg) {
    bool cpp = gd_cfg_cpp(cfg);
    GdUnit unit = {.file = file, .cfg = cfg, .cpp = cpp};
    unit.is_header =
        gd_path_under(file->path, gd_cfg_list(cfg, GD_KEY_HEADER_DIRS)) && gd_is_header(file->path);
    unit.is_source = gd_path_under(file->path, gd_cfg_list(cfg, GD_KEY_SOURCE_DIRS)) &&
                     gd_is_source_ext(file->path, cpp);
    unit.os_free = gd_list_has(gd_cfg_list(cfg, GD_KEY_OS_ALLOW), file->path);
    unit.fprintf_ok = gd_list_has(gd_cfg_list(cfg, GD_KEY_STDIO_ALLOW), file->path);
    unit.attribute_ok = gd_list_has(gd_cfg_list(cfg, GD_KEY_ATTRIBUTE_ALLOW), file->path);
    return unit;
}

void gd_check_c23(const GdCtx *ctx, GdVec *out) {
    const GdConfig *cfg = ctx->cfg;
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        GdUnit unit = gd_unit_of(file, cfg);
        if (unit.is_header) {
            gd_unit_header(&unit, out);
        }
        if (unit.is_source) {
            gd_unit_source_size(&unit, out);
        }
        if (unit.is_header || unit.is_source) {
            gd_unit_lines(&unit, out);
        }
        if (gd_path_under(file->path, gd_cfg_list(cfg, GD_KEY_SUPPRESS_DIRS)) &&
            gd_is_source_ext(file->path, unit.cpp)) {
            gd_unit_suppress(file, out);
        }
        if (gd_is_cmake(file->path)) {
            gd_unit_cmake_suppress(file, out);
        }
    }
}
