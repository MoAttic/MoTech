#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_code.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Rule id of the strict warning check. */
static const char *const RULE_WARNINGS = "quality.warnings";

/** Rule id of the clang-tidy config check. */
static const char *const RULE_TIDY = "quality.clang-tidy";

/** Rule id of the sanitizer check. */
static const char *const RULE_SANITIZERS = "quality.sanitizers";

/** Rule id of the real I/O check of unit tests. */
static const char *const RULE_IO = "quality.mocked-io";

/** Rule id of the pure C header check. */
static const char *const RULE_HEADER = "quality.c23-header";

/** Rule id of the scripting language check. */
static const char *const RULE_STRAY = "quality.stray-language";

/** The root build file, where a finding about the whole build points. */
static const char *const GD_ROOT_CMAKE = "CMakeLists.txt";

/** The preset file of CMake. */
static const char *const GD_PRESETS = "CMakePresets.json";

/** The clang-tidy config file. */
static const char *const GD_TIDY_FILE = ".clang-tidy";

/** The folder of the CI workflows. */
static const char *const GD_WORKFLOWS = ".github/workflows";

/** The warning switches that GCC and Clang need together. */
static const char *const GD_GCC_FLAGS[] = {"-Wall", "-Wextra", "-Wpedantic", "-Werror"};

/** Number of GCC warning switches. */
static const size_t GD_GCC_FLAG_COUNT = sizeof GD_GCC_FLAGS / sizeof GD_GCC_FLAGS[0];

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

/** C++ names that reach a real file, clock or thread. */
static const char *const GD_IO_NAMES[] = {"std::ifstream",
                                          "std::ofstream",
                                          "std::fstream",
                                          "std::filesystem",
                                          "std::this_thread::sleep_for",
                                          "std::chrono::system_clock",
                                          "std::chrono::steady_clock"};

/** Headers whose whole purpose is real I/O. */
static const char *const GD_IO_HEADERS[] = {"fstream", "filesystem", "sys/socket.h", "netinet/in.h",
                                            "dirent.h"};

/** Extensions of headers that only C++ has. */
static const char *const GD_CPP_HEADERS[] = {".hpp", ".hh", ".hxx", ".h++"};

/** Extensions of scripting languages that a native tree does not hold. */
static const char *const GD_SCRIPTS[] = {".py", ".js",  ".mjs", ".cjs", ".ts",  ".rb",
                                         ".pl", ".lua", ".php", ".ps1", ".bat", ".cmd"};

/** True when the span equals one of the names. */
static bool gd_one_of(GdSpan word, const char *const *names, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (gd_span_is(word, names[i])) {
            return true;
        }
    }
    return false;
}

/** True when a text holds the piece anywhere. */
static bool gd_holds(GdSpan text, const char *piece) {
    return gd_find_text(text, piece) < text.len;
}

/** Appends one CMake file to the build text, without its comments, or a preset file as it is. */
static bool gd_add_build_file(const GdFile *file, GdBuf *text) {
    if (strcmp(gd_basename(file->path), GD_PRESETS) == 0) {
        gd_buf_add(text, file->text, file->len);
    } else if (gd_is_cmake(file->path)) {
        char *code = gd_strip_cmake_comments(file->text, file->len);
        gd_buf_add(text, code, file->len);
        free(code);
    } else {
        return false;
    }
    gd_buf_puts(text, "\n");
    return true;
}

/** Reports the warning switches that no build file of the tree turns on. */
static void gd_report_flags(GdSpan build, GdVec *out) {
    GdBuf missing = {.data = nullptr, .len = 0, .cap = 0};
    for (size_t i = 0; i < GD_GCC_FLAG_COUNT; i++) {
        if (!gd_holds(build, GD_GCC_FLAGS[i])) {
            gd_buf_addf(&missing, " %s", GD_GCC_FLAGS[i]);
        }
    }
    bool msvc = gd_holds(build, "/W4") && gd_holds(build, "/WX");
    if (missing.len > 0 && !msvc) {
        gd_report(out, (GdSite){.rule = RULE_WARNINGS, .path = GD_ROOT_CMAKE, .line = 0},
                  "strict warnings are not on, missing%s", missing.data);
    }
    gd_buf_free(&missing);
}

void gd_check_warnings(const GdCtx *ctx, GdVec *out) {
    GdBuf build = {.data = nullptr, .len = 0, .cap = 0};
    bool any = false;
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        any = gd_add_build_file(gd_tree_at(ctx->tree, i), &build) || any;
    }
    if (any) {
        gd_report_flags((GdSpan){.ptr = build.data, .len = build.len}, out);
    } else {
        gd_report(out, (GdSite){.rule = RULE_WARNINGS, .path = GD_ROOT_CMAKE, .line = 0},
                  "no CMake file to hold the strict warnings");
    }
    gd_buf_free(&build);
}

/** Finds the value that follows a key at the start of a line, past blanks and line breaks. */
static GdSpan gd_yaml_value(const GdFile *file, const char *key) {
    size_t pos = 0;
    GdSpan line;
    while (gd_next_line(file->text, file->len, &pos, &line)) {
        if (gd_span_starts(line, key)) {
            const char *from = line.ptr + strlen(key);
            size_t left = file->len - (size_t)(from - file->text);
            return gd_span_trim((GdSpan){.ptr = from, .len = left});
        }
    }
    return (GdSpan){.ptr = file->text, .len = 0};
}

/** True when the value turns every warning into an error, quoted or not. */
static bool gd_is_every_warning(GdSpan value) {
    size_t at = 0;
    if (value.len > 0 && strchr("'\"", value.ptr[0]) != nullptr) {
        at = 1;
    }
    return at < value.len && value.ptr[at] == '*';
}

void gd_check_tidy_config(const GdCtx *ctx, GdVec *out) {
    GdSite site = {.rule = RULE_TIDY, .path = GD_TIDY_FILE, .line = 0};
    const GdFile *file = gd_tree_find(ctx->tree, GD_TIDY_FILE);
    if (file == nullptr) {
        gd_report(out, site, "the clang-tidy config is missing");
        return;
    }
    if (gd_yaml_value(file, "Checks:").len == 0) {
        gd_report(out, site, "no Checks are named");
    }
    if (!gd_is_every_warning(gd_yaml_value(file, "WarningsAsErrors:"))) {
        gd_report(out, site, "WarningsAsErrors must be '*'");
    }
}

/** True when the word after an offset holds the needle, up to a quote or a blank. */
static bool gd_token_holds(GdSpan text, size_t from, const char *needle) {
    size_t end = from;
    while (end < text.len && !gd_is_space(text.ptr[end]) && text.ptr[end] != '"') {
        end++;
    }
    return gd_holds((GdSpan){.ptr = text.ptr + from, .len = end - from}, needle);
}

/** True when some place of the text has the flag and its token holds the needle. */
static bool gd_flag_names(GdSpan text, const char *flag, const char *needle) {
    size_t from = 0;
    while (from < text.len) {
        GdSpan rest = {.ptr = text.ptr + from, .len = text.len - from};
        size_t at = gd_find_text(rest, flag);
        if (at == rest.len) {
            return false;
        }
        from += at + strlen(flag);
        while (from < text.len && gd_is_blank(text.ptr[from])) {
            from++;
        }
        if (gd_token_holds(text, from, needle)) {
            return true;
        }
    }
    return false;
}

/** A workflow line: the column of its content and the content without a comment. */
typedef struct GdYamlLine {
    size_t column;
    GdSpan text;
} GdYamlLine;

/** The key of a job matrix that a line stands under. */
typedef enum GdAxis { GD_AXIS_OTHER, GD_AXIS_PRESET, GD_AXIS_INCLUDE } GdAxis;

/** What one job has shown so far. A column of 0 means none. */
typedef struct GdJob {
    size_t matrix;
    size_t child;
    GdAxis axis;
    bool declares;
    bool reads;
} GdJob;

/** The matrix key that lists presets. */
static const char *const GD_PRESET_AXIS = "preset:";

/** The words that a sanitizer preset has in its name. */
static const char *const GD_SANITIZER_NAMES[] = {"asan", "ubsan", "sanitiz"};

/** Number of sanitizer words. */
static const size_t GD_SANITIZER_NAME_COUNT =
    sizeof GD_SANITIZER_NAMES / sizeof GD_SANITIZER_NAMES[0];

/** True when a text names a sanitizer. */
static bool gd_names_sanitizer(GdSpan text) {
    for (size_t i = 0; i < GD_SANITIZER_NAME_COUNT; i++) {
        if (gd_holds(text, GD_SANITIZER_NAMES[i])) {
            return true;
        }
    }
    return false;
}

/** True when a comment starts at the offset: a hash at the start or after a blank. */
static bool gd_starts_comment(GdSpan line, size_t at) {
    bool opens = at == 0 || gd_is_blank(line.ptr[at - 1]);
    return line.ptr[at] == '#' && opens;
}

/** Splits off the indent, the list dash and the comment of a line. */
static GdYamlLine gd_yaml_line(GdSpan line) {
    size_t at = 0;
    while (at < line.len && gd_is_blank(line.ptr[at])) {
        at++;
    }
    if (at + 1 < line.len && line.ptr[at] == '-' && gd_is_blank(line.ptr[at + 1])) {
        at += 2;
    }
    size_t end = at;
    while (end < line.len && !gd_starts_comment(line, end)) {
        end++;
    }
    GdSpan text = gd_span_trim((GdSpan){.ptr = line.ptr + at, .len = end - at});
    return (GdYamlLine){.column = at, .text = text};
}

/** Names the matrix key that a direct child of a matrix opens. */
static GdAxis gd_axis_of(GdSpan text) {
    if (gd_span_starts(text, GD_PRESET_AXIS)) {
        return GD_AXIS_PRESET;
    }
    return gd_span_is(text, "include:") ? GD_AXIS_INCLUDE : GD_AXIS_OTHER;
}

/** Reads one line inside a matrix. Only the preset list and included presets declare. */
static void gd_matrix_line(GdJob *job, GdYamlLine line) {
    if (job->child == 0) {
        job->child = line.column;
    }
    if (line.column == job->child) {
        job->axis = gd_axis_of(line.text);
    }
    bool included = job->axis == GD_AXIS_INCLUDE && gd_span_starts(line.text, GD_PRESET_AXIS);
    if (job->axis == GD_AXIS_PRESET || included) {
        job->declares = job->declares || gd_names_sanitizer(line.text);
    }
}

/** Reads one line of a job. */
static void gd_job_line(GdJob *job, GdYamlLine line) {
    job->reads = job->reads || gd_holds(line.text, "matrix.preset");
    if (job->matrix > 0 && line.column > job->matrix) {
        gd_matrix_line(job, line);
        return;
    }
    job->matrix = gd_span_is(line.text, "matrix:") ? line.column : 0;
    job->child = 0;
}

/** True when some job declares a sanitizer preset in its matrix and reads it. */
static bool gd_matrix_sanitizes(GdSpan flow) {
    GdJob job = {.matrix = 0, .child = 0, .axis = GD_AXIS_OTHER, .declares = false, .reads = false};
    const GdJob none = job;
    size_t level = 0;
    size_t pos = 0;
    GdSpan raw;
    while (gd_next_line(flow.ptr, flow.len, &pos, &raw)) {
        GdYamlLine line = gd_yaml_line(raw);
        if (line.text.len == 0) {
            continue;
        }
        if (line.column == 0) {
            level = 0;
        } else if (level == 0) {
            level = line.column;
        }
        if (line.column > level) {
            gd_job_line(&job, line);
        } else if (job.declares && job.reads) {
            return true;
        } else {
            job = none;
        }
    }
    return job.declares && job.reads;
}

/** True when a workflow builds or runs under a sanitizer, by flag, preset or job matrix. */
static bool gd_runs_sanitizer(const GdFile *file) {
    char *low = gd_lower(file->text, file->len);
    GdSpan text = {.ptr = low, .len = file->len};
    bool runs = gd_holds(text, "-fsanitize=") || gd_matrix_sanitizes(text);
    for (size_t i = 0; i < GD_SANITIZER_NAME_COUNT && !runs; i++) {
        runs = gd_flag_names(text, "--preset", GD_SANITIZER_NAMES[i]);
    }
    free(low);
    return runs;
}

/** True when some workflow of the tree runs a sanitizer. */
static bool gd_ci_sanitizes(const GdTree *tree) {
    for (size_t i = 0; i < tree->files.count; i++) {
        const GdFile *file = gd_tree_at(tree, i);
        bool yaml = gd_ends_with(file->path, ".yml") || gd_ends_with(file->path, ".yaml");
        if (yaml && gd_path_in_dir(file->path, GD_WORKFLOWS) && gd_runs_sanitizer(file)) {
            return true;
        }
    }
    return false;
}

void gd_check_sanitizers(const GdCtx *ctx, GdVec *out) {
    GdSite site = {.rule = RULE_SANITIZERS, .path = GD_PRESETS, .line = 0};
    const GdFile *file = gd_tree_find(ctx->tree, GD_PRESETS);
    GdSpan presets = file != nullptr ? (GdSpan){.ptr = file->text, .len = file->len}
                                     : (GdSpan){.ptr = "", .len = 0};
    if (!gd_flag_names(presets, "fsanitize=", "address")) {
        gd_report(out, site, "no address sanitizer preset");
    }
    if (!gd_flag_names(presets, "fsanitize=", "undefined")) {
        gd_report(out, site, "no undefined behavior sanitizer preset");
    }
    if (!gd_ci_sanitizes(ctx->tree)) {
        site.path = GD_WORKFLOWS;
        gd_report(out, site, "no CI job runs a sanitizer preset");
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

/** Reports a real I/O use at an offset of the code of one test. */
static void gd_report_io(const GdFile *file, int line, GdSpan what, GdVec *out) {
    gd_report(out, (GdSite){.rule = RULE_IO, .path = file->path, .line = line},
              "%.*s is real I/O, mock it", (int)what.len, what.ptr);
}

/** True when the word at these offsets is a call that is no member of an object. */
static bool gd_is_real_call(GdSpan code, size_t start, size_t end) {
    bool member = start > 0 && strchr(".>", code.ptr[start - 1]) != nullptr;
    while (end < code.len && gd_is_space(code.ptr[end])) {
        end++;
    }
    return !member && end < code.len && code.ptr[end] == '(';
}

/** Reports every real call of one line. */
static void gd_io_calls(const GdFile *file, GdSpan line, int number, GdVec *out) {
    size_t i = 0;
    while (i < line.len) {
        if (!gd_is_word(line.ptr[i])) {
            i++;
            continue;
        }
        size_t end = i;
        while (end < line.len && gd_is_word(line.ptr[end])) {
            end++;
        }
        GdSpan word = {.ptr = line.ptr + i, .len = end - i};
        if (gd_one_of(word, GD_IO_CALLS, sizeof GD_IO_CALLS / sizeof GD_IO_CALLS[0]) &&
            gd_is_real_call(line, i, end)) {
            gd_report_io(file, number, word, out);
        }
        i = end;
    }
}

/** Reports the C++ names and headers of real I/O that one line holds. */
static void gd_io_names(const GdFile *file, GdSpan line, int number, GdVec *out) {
    for (size_t i = 0; i < sizeof GD_IO_NAMES / sizeof GD_IO_NAMES[0]; i++) {
        if (gd_holds(line, GD_IO_NAMES[i])) {
            gd_report_io(file, number, gd_span_of(GD_IO_NAMES[i]), out);
        }
    }
    GdSpan word;
    GdSpan rest;
    if (!gd_directive(line, &word, &rest) || !gd_span_is(word, "include")) {
        return;
    }
    for (size_t i = 0; i < sizeof GD_IO_HEADERS / sizeof GD_IO_HEADERS[0]; i++) {
        size_t len = strlen(GD_IO_HEADERS[i]);
        bool angled = rest.len >= len + 2 && rest.ptr[0] == '<' && rest.ptr[len + 1] == '>';
        if (angled && memcmp(rest.ptr + 1, GD_IO_HEADERS[i], len) == 0) {
            gd_report_io(file, number, gd_span_of(GD_IO_HEADERS[i]), out);
        }
    }
}

void gd_check_mocked_io(const GdCtx *ctx, GdVec *out) {
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (!gd_is_unit_test(file->path)) {
            continue;
        }
        char *code = gd_strip_code(file->text, file->len);
        size_t pos = 0;
        GdSpan line;
        int number = 0;
        while (gd_next_line(code, file->len, &pos, &line)) {
            number++;
            gd_io_calls(file, line, number, out);
            gd_io_names(file, line, number, out);
        }
        free(code);
    }
}

/** True when the word is a C++ construct given what follows it on the line. */
static bool gd_is_cpp_word(GdSpan word, GdSpan after) {
    after = gd_span_trim(after);
    if (gd_span_is(word, "__cplusplus") || gd_span_is(word, "namespace")) {
        return true;
    }
    if (gd_span_is(word, "template")) {
        return after.len > 0 && after.ptr[0] == '<';
    }
    if (!gd_span_is(word, "class")) {
        return false;
    }
    size_t name = 0;
    while (name < after.len && gd_is_word(after.ptr[name])) {
        name++;
    }
    GdSpan tail = gd_span_trim((GdSpan){.ptr = after.ptr + name, .len = after.len - name});
    return name > 0 && tail.len > 0 && strchr(":{", tail.ptr[0]) != nullptr;
}

/** Finds the first C++ construct of a line, or an empty span. */
static GdSpan gd_cpp_construct(GdSpan line) {
    size_t i = 0;
    while (i < line.len) {
        if (!gd_is_word(line.ptr[i])) {
            i++;
            continue;
        }
        size_t end = i;
        while (end < line.len && gd_is_word(line.ptr[end])) {
            end++;
        }
        GdSpan word = {.ptr = line.ptr + i, .len = end - i};
        if (gd_is_cpp_word(word, (GdSpan){.ptr = line.ptr + end, .len = line.len - end})) {
            return word;
        }
        i = end;
    }
    return (GdSpan){.ptr = line.ptr, .len = 0};
}

/** True when an include names a C++ header, one in angle brackets with no dot. */
static bool gd_is_cpp_include(GdSpan line) {
    GdSpan word;
    GdSpan rest;
    if (!gd_directive(line, &word, &rest) || !gd_span_is(word, "include")) {
        return false;
    }
    size_t end = 1;
    while (end < rest.len && (gd_is_word(rest.ptr[end]))) {
        end++;
    }
    bool closed = end < rest.len && rest.ptr[end] == '>';
    return closed && end > 1 && rest.ptr[0] == '<';
}

/** Reports the first C++ construct and every C++ include of one C header. */
static void gd_header_lines(const GdFile *file, GdVec *out) {
    char *code = gd_strip_comments(file->text, file->len);
    size_t pos = 0;
    GdSpan line;
    int number = 0;
    bool constructed = false;
    while (gd_next_line(code, file->len, &pos, &line)) {
        number++;
        GdSite site = {.rule = RULE_HEADER, .path = file->path, .line = number};
        GdSpan what = gd_cpp_construct(line);
        if (gd_holds(line, "extern \"C\"")) {
            what = gd_span_of("extern \"C\"");
        }
        if (what.len > 0 && !constructed) {
            constructed = true;
            gd_report(out, site, "C++ construct %.*s in a C23 header", (int)what.len, what.ptr);
        }
        if (gd_is_cpp_include(line)) {
            gd_report(out, site, "%.*s is a C++ header", (int)line.len, line.ptr);
        }
    }
    free(code);
}

/** True when the file has one of the extensions of the list, in any case. */
static bool gd_has_suffix(const char *path, const char *const *exts, size_t count) {
    char *low = gd_lower(path, strlen(path));
    bool found = false;
    for (size_t i = 0; i < count && !found; i++) {
        found = gd_ends_with(low, exts[i]);
    }
    free(low);
    return found;
}

void gd_check_c23_header(const GdCtx *ctx, GdVec *out) {
    if (gd_cfg_cpp(ctx->cfg)) {
        return;
    }
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_has_suffix(file->path, GD_CPP_HEADERS,
                          sizeof GD_CPP_HEADERS / sizeof GD_CPP_HEADERS[0])) {
            gd_report(out, (GdSite){.rule = RULE_HEADER, .path = file->path, .line = 0},
                      "a C++ header in a C23 tree");
        } else if (gd_has_suffix(file->path, (const char *const[]){".h"}, 1)) {
            gd_header_lines(file, out);
        }
    }
}

void gd_check_stray_language(const GdCtx *ctx, GdVec *out) {
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_has_suffix(file->path, GD_SCRIPTS, sizeof GD_SCRIPTS / sizeof GD_SCRIPTS[0])) {
            gd_report(out, (GdSite){.rule = RULE_STRAY, .path = file->path, .line = 0},
                      "a scripting language file has no place in a native repository");
        }
    }
}
