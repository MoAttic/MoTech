#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_code.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Rule id of the real I/O check of unit tests. */
static const char *const RULE_IO = "quality.mocked-io";

/** The last part of the name std::filesystem. */
static const char *const GD_FS_NAME = "filesystem";

/** Words that stand between the parameters of a function definition and its body. */
static const char *const GD_BODY_QUALIFIERS[] = {"const", "noexcept", "override", "final"};

/** Functions that reach a real file, socket, clock, process or window system. */
static const char *const GD_IO_CALLS[] = {"fopen",
                                          "freopen",
                                          "fread",
                                          "fwrite",
                                          "open",
                                          "creat",
                                          "read",
                                          "write",
                                          "socket",
                                          "connect",
                                          "bind",
                                          "listen",
                                          "accept",
                                          "send",
                                          "recv",
                                          "sleep",
                                          "usleep",
                                          "nanosleep",
                                          "stat",
                                          "clock_gettime",
                                          "system",
                                          "gettimeofday",
                                          "popen",
                                          "fork",
                                          "execv",
                                          "execvp",
                                          "execve",
                                          "execvpe",
                                          "getenv",
                                          "remove",
                                          "rename",
                                          "opendir",
                                          "mkdir",
                                          "SDL_Init",
                                          "SDL_CreateWindow",
                                          "glfwInit",
                                          "curl_easy_perform",
                                          "SDL_Delay"};

/**
 * Operations of std::filesystem that touch the disk and whose names say so. A call with no
 * qualifier finds them by the type of its argument, in a file that uses the filesystem.
 */
static const char *const GD_FS_DISTINCT[] = {"exists",
                                             "equivalent",
                                             "is_block_file",
                                             "is_character_file",
                                             "is_directory",
                                             "is_empty",
                                             "is_fifo",
                                             "is_other",
                                             "is_regular_file",
                                             "is_socket",
                                             "is_symlink",
                                             "create_directory",
                                             "create_directories",
                                             "create_directory_symlink",
                                             "create_hard_link",
                                             "create_symlink",
                                             "copy_file",
                                             "copy_symlink",
                                             "read_symlink",
                                             "remove_all",
                                             "resize_file",
                                             "file_size",
                                             "hard_link_count",
                                             "last_write_time",
                                             "symlink_status",
                                             "canonical",
                                             "weakly_canonical"};

/**
 * Operations with common names, so they count only with a std::filesystem qualifier or under a
 * using directive. The unqualified remove and rename are already in GD_IO_CALLS.
 */
static const char *const GD_FS_COMMON[] = {
    "absolute", "copy",   "current_path", "permissions", "proximate",          "relative",
    "remove",   "rename", "space",        "status",      "temp_directory_path"};

/** Types of std::filesystem that read the disk when they are made. */
static const char *const GD_FS_WALKERS[] = {"directory_entry", "directory_iterator",
                                            "recursive_directory_iterator"};

/** C++ names that reach a real file, clock or thread. */
static const char *const GD_IO_NAMES[] = {"std::ifstream",
                                          "std::ofstream",
                                          "std::fstream",
                                          "std::this_thread::sleep_for",
                                          "std::chrono::system_clock",
                                          "std::chrono::steady_clock"};

/** Headers whose whole purpose is real I/O. <filesystem> also holds the pure path type. */
static const char *const GD_IO_HEADERS[] = {"fstream", "sys/socket.h", "netinet/in.h", "dirent.h"};

/** Words that may stand before a call, so it is no declaration of a variable. */
static const char *const GD_CALL_LEADERS[] = {"return",   "else",      "do",       "throw",
                                              "co_await", "co_return", "co_yield", "case"};

#define GD_COUNT(list) (sizeof(list) / sizeof((list)[0]))

/** What one test file says about the names it uses. Spans borrow from texts that outlive it. */
typedef struct GdIoFile {
    GdSpan code;
    GdVec aliases;
    GdVec helpers;
    bool uses_fs;
    bool opens_fs;
} GdIoFile;

/** How a name is qualified where it stands. */
typedef enum GdScope { GD_SCOPE_NONE, GD_SCOPE_MEMBER, GD_SCOPE_REAL, GD_SCOPE_OTHER } GdScope;

/** True when the span equals one of the names. */
static bool gd_listed(GdSpan word, const char *const *names, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (gd_span_is(word, names[i])) {
            return true;
        }
    }
    return false;
}

/** True when the list of spans holds the same text. */
static bool gd_has_span(const GdVec *spans, GdSpan word) {
    for (size_t i = 0; i < spans->count; i++) {
        const GdSpan *item = gd_vec_at(spans, i);
        if (item->len == word.len && memcmp(item->ptr, word.ptr, word.len) == 0) {
            return true;
        }
    }
    return false;
}

/** Appends one span to a list of spans. */
static void gd_push_span(GdVec *spans, GdSpan word) {
    GdSpan *slot = gd_vec_push(spans);
    *slot = word;
}

/** Reads the next identifier at or after the position and moves past it. */
static bool gd_next_word(GdSpan code, size_t *at, GdSpan *word) {
    size_t from = *at;
    while (from < code.len && !gd_is_word(code.ptr[from])) {
        from++;
    }
    size_t end = from;
    while (end < code.len && gd_is_word(code.ptr[end])) {
        end++;
    }
    *at = end;
    *word = (GdSpan){.ptr = code.ptr + from, .len = end - from};
    return end > from;
}

/** Takes std::filesystem, with or without a leading scope, when it is next. */
static bool gd_take_fs(GdSpan code, size_t *at) {
    size_t from = *at;
    gd_code_take(code, &from, "::");
    if (!gd_span_is(gd_code_take_word(code, &from), "std") || !gd_code_take(code, &from, "::") ||
        !gd_span_is(gd_code_take_word(code, &from), GD_FS_NAME)) {
        return false;
    }
    *at = from;
    return true;
}

/** Records every namespace alias of std::filesystem that a code declares. */
static void gd_add_aliases(GdSpan code, GdVec *aliases) {
    size_t at = 0;
    GdSpan word;
    while (gd_next_word(code, &at, &word)) {
        if (!gd_span_is(word, "namespace")) {
            continue;
        }
        size_t from = at;
        GdSpan name = gd_code_take_word(code, &from);
        bool assigned = name.len > 0 && gd_code_take(code, &from, "=");
        if (assigned && gd_take_fs(code, &from) && !gd_code_take(code, &from, "::")) {
            gd_push_span(aliases, name);
        }
    }
}

/** True when a using directive opens std::filesystem or an alias of it. */
static bool gd_opens_fs(const GdIoFile *io) {
    size_t at = 0;
    GdSpan word;
    while (gd_next_word(io->code, &at, &word)) {
        size_t from = at;
        if (!gd_span_is(word, "using") ||
            !gd_span_is(gd_code_take_word(io->code, &from), "namespace")) {
            continue;
        }
        size_t named = from;
        bool opens = gd_take_fs(io->code, &from) ||
                     gd_has_span(&io->aliases, gd_code_take_word(io->code, &named));
        if (opens) {
            return true;
        }
    }
    return false;
}

/** True when the word before the offset is a type, so the name after it is being declared. */
static bool gd_follows_type(GdSpan code, size_t start) {
    size_t at = start;
    GdSpan word = gd_code_word_before(code, &at);
    return word.len > 0 && !gd_listed(word, GD_CALL_LEADERS, GD_COUNT(GD_CALL_LEADERS));
}

/** Returns the position after the parenthesis that closes the one just passed, or the length. */
static size_t gd_close_paren(GdSpan code, size_t at) {
    int depth = 1;
    while (at < code.len && depth > 0) {
        depth += code.ptr[at] == '(' ? 1 : 0;
        depth -= code.ptr[at] == ')' ? 1 : 0;
        at++;
    }
    return at;
}

/** True when a function body, or a qualifier that leads to one, is next. */
static bool gd_opens_body(GdSpan code, size_t at) {
    size_t from = at;
    if (gd_code_take(code, &from, "{") || gd_code_take(code, &from, "->")) {
        return true;
    }
    GdSpan word = gd_code_take_word(code, &from);
    return gd_listed(word, GD_BODY_QUALIFIERS, GD_COUNT(GD_BODY_QUALIFIERS));
}

/** True when the word at these offsets defines a function or a lambda of the file. */
static bool gd_defines(GdSpan code, size_t start, size_t end) {
    size_t at = end;
    if (gd_code_take(code, &at, "=")) {
        size_t before = start;
        return gd_code_take(code, &at, "[") &&
               gd_span_is(gd_code_word_before(code, &before), "auto");
    }
    if (!gd_code_take(code, &at, "(") || !gd_opens_body(code, gd_close_paren(code, at))) {
        return false;
    }
    size_t back = start;
    bool points = gd_code_take_back(code, &back, "*") || gd_code_take_back(code, &back, "&") ||
                  gd_code_take_back(code, &back, ">");
    return points || gd_follows_type(code, start);
}

/** True when the word is a name that the rule reads as a call. */
static bool gd_is_watched(GdSpan word) {
    return gd_listed(word, GD_IO_CALLS, GD_COUNT(GD_IO_CALLS)) ||
           gd_listed(word, GD_FS_DISTINCT, GD_COUNT(GD_FS_DISTINCT)) ||
           gd_listed(word, GD_FS_COMMON, GD_COUNT(GD_FS_COMMON));
}

/** Records the helpers of the file that share a name with a real call. */
static void gd_add_helpers(GdIoFile *io) {
    size_t at = 0;
    GdSpan word;
    while (gd_next_word(io->code, &at, &word)) {
        size_t start = (size_t)(word.ptr - io->code.ptr);
        if (gd_is_watched(word) && gd_defines(io->code, start, at)) {
            gd_push_span(&io->helpers, word);
        }
    }
}

/** True when the qualifier that ends at the offset is std::filesystem or an alias of it. */
static bool gd_fs_qualified(const GdIoFile *io, size_t at) {
    GdSpan name = gd_code_word_before(io->code, &at);
    if (gd_span_is(name, GD_FS_NAME)) {
        return gd_code_take_back(io->code, &at, "::") &&
               gd_span_is(gd_code_word_before(io->code, &at), "std");
    }
    return gd_has_span(&io->aliases, name);
}

/** Names the scope of the word that starts at the offset, leaving filesystem ones aside. */
static GdScope gd_scope_of(GdSpan code, size_t start) {
    size_t at = start;
    if (gd_code_take_back(code, &at, ".") || gd_code_take_back(code, &at, "->")) {
        return GD_SCOPE_MEMBER;
    }
    if (!gd_code_take_back(code, &at, "::")) {
        return GD_SCOPE_NONE;
    }
    GdSpan name = gd_code_word_before(code, &at);
    return name.len == 0 || gd_span_is(name, "std") ? GD_SCOPE_REAL : GD_SCOPE_OTHER;
}

/** True when a call without a qualifier reaches a real function and no helper of the file. */
static bool gd_bare_is_real(const GdIoFile *io, GdSpan word, size_t start) {
    if (gd_has_span(&io->helpers, word)) {
        return false;
    }
    if (gd_listed(word, GD_IO_CALLS, GD_COUNT(GD_IO_CALLS))) {
        return true;
    }
    bool found = io->uses_fs && gd_listed(word, GD_FS_DISTINCT, GD_COUNT(GD_FS_DISTINCT));
    if (io->opens_fs) {
        found = gd_is_watched(word);
    }
    return found && !gd_follows_type(io->code, start);
}

/** True when the word at these offsets is a real I/O use. */
static bool gd_is_real_use(const GdIoFile *io, GdSpan word, size_t start, size_t end) {
    bool walker = gd_listed(word, GD_FS_WALKERS, GD_COUNT(GD_FS_WALKERS));
    size_t at = start;
    if (gd_code_take_back(io->code, &at, "::") && gd_fs_qualified(io, at)) {
        return walker || gd_is_watched(word);
    }
    GdScope scope = gd_scope_of(io->code, start);
    if (walker) {
        return io->opens_fs && scope == GD_SCOPE_NONE;
    }
    size_t after = end;
    if (!gd_code_take(io->code, &after, "(")) {
        return false;
    }
    if (scope == GD_SCOPE_REAL) {
        return gd_listed(word, GD_IO_CALLS, GD_COUNT(GD_IO_CALLS));
    }
    return scope == GD_SCOPE_NONE && gd_bare_is_real(io, word, start);
}

/** Reports a real I/O use at a line of the code of one test. */
static void gd_report_io(const GdFile *file, int line, GdSpan what, GdVec *out) {
    gd_report(out, (GdSite){.rule = RULE_IO, .path = file->path, .line = line},
              "%.*s is real I/O, mock it", (int)what.len, what.ptr);
}

/** Reports every real use of a watched name in the code of one test. */
static void gd_io_uses(const GdFile *file, const GdIoFile *io, GdVec *out) {
    size_t at = 0;
    size_t counted = 0;
    int line = 1;
    GdSpan word;
    while (gd_next_word(io->code, &at, &word)) {
        size_t start = (size_t)(word.ptr - io->code.ptr);
        for (; counted < start; counted++) {
            line += io->code.ptr[counted] == '\n' ? 1 : 0;
        }
        if (gd_is_real_use(io, word, start, at)) {
            gd_report_io(file, line, word, out);
        }
    }
}

/** Reports the C++ names and headers of real I/O that one line holds. */
static void gd_io_names(const GdFile *file, GdSpan line, int number, GdVec *out) {
    for (size_t i = 0; i < GD_COUNT(GD_IO_NAMES); i++) {
        if (gd_find_text(line, GD_IO_NAMES[i]) < line.len) {
            gd_report_io(file, number, gd_span_of(GD_IO_NAMES[i]), out);
        }
    }
    GdSpan word;
    GdSpan rest;
    if (!gd_directive(line, &word, &rest) || !gd_span_is(word, "include")) {
        return;
    }
    for (size_t i = 0; i < GD_COUNT(GD_IO_HEADERS); i++) {
        size_t len = strlen(GD_IO_HEADERS[i]);
        bool angled = rest.len >= len + 2 && rest.ptr[0] == '<' && rest.ptr[len + 1] == '>';
        if (angled && memcmp(rest.ptr + 1, GD_IO_HEADERS[i], len) == 0) {
            gd_report_io(file, number, gd_span_of(GD_IO_HEADERS[i]), out);
        }
    }
}

/** True for a unit test source: a colocated test, or a test file of a test folder. */
static bool gd_is_unit_test(const char *path) {
    if (!gd_is_source_ext(path, true) || gd_is_header(path)) {
        return false;
    }
    char stem[GD_PATH_CAP];
    gd_stem(path, stem, sizeof stem);
    bool folder = gd_path_in_dir(path, "tests") || gd_path_in_dir(path, "test");
    bool named = folder && gd_starts_with(gd_basename(path), "test_");
    return named || gd_ends_with(stem, "_test");
}

/** Judges one unit test, given the filesystem aliases that the headers of the tree declare. */
static void gd_judge_test(const GdFile *file, const GdVec *shared, GdVec *out) {
    char *code = gd_strip_code(file->text, file->len);
    GdIoFile io = {.code = {.ptr = code, .len = file->len},
                   .aliases = gd_vec_make(sizeof(GdSpan)),
                   .helpers = gd_vec_make(sizeof(GdSpan))};
    for (size_t i = 0; i < shared->count; i++) {
        gd_push_span(&io.aliases, *(const GdSpan *)gd_vec_at(shared, i));
    }
    gd_add_aliases(io.code, &io.aliases);
    io.uses_fs = gd_find_text(io.code, GD_FS_NAME) < io.code.len;
    io.opens_fs = gd_opens_fs(&io);
    gd_add_helpers(&io);
    gd_io_uses(file, &io, out);
    size_t pos = 0;
    GdSpan line;
    int number = 0;
    while (gd_next_line(code, file->len, &pos, &line)) {
        gd_io_names(file, line, ++number, out);
    }
    gd_vec_free(&io.helpers);
    gd_vec_free(&io.aliases);
    free(code);
}

/** Records the filesystem aliases of one header, as spans of the text that the tree keeps. */
static void gd_header_aliases(const GdFile *file, GdVec *shared) {
    char *code = gd_strip_code(file->text, file->len);
    GdVec found = gd_vec_make(sizeof(GdSpan));
    gd_add_aliases((GdSpan){.ptr = code, .len = file->len}, &found);
    for (size_t i = 0; i < found.count; i++) {
        const GdSpan *name = gd_vec_at(&found, i);
        gd_push_span(shared, (GdSpan){.ptr = file->text + (name->ptr - code), .len = name->len});
    }
    gd_vec_free(&found);
    free(code);
}

void gd_check_mocked_io(const GdCtx *ctx, GdVec *out) {
    GdVec shared = gd_vec_make(sizeof(GdSpan));
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_is_header(file->path)) {
            gd_header_aliases(file, &shared);
        }
    }
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_is_unit_test(file->path)) {
            gd_judge_test(file, &shared, out);
        }
    }
    gd_vec_free(&shared);
}
