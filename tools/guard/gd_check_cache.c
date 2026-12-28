#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_code.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Rule id of the ThinLTO cache check. */
static const char *const RULE_THINLTO = "cache.thinlto";

/** Rule id of the third party LTO check. */
static const char *const RULE_NO_LTO = "cache.third-party-lto";

/** Rule id of the precompiled header check. */
static const char *const RULE_PCH = "cache.pch";

/** Rule id of the revision check. */
static const char *const RULE_REVISION = "cache.revision";

/** Rule id of the offline dependency check. */
static const char *const RULE_OFFLINE = "cache.offline";

/** The root build file, where a finding about the whole build points. */
static const char *const GD_ROOT_CMAKE = "CMakeLists.txt";

/** The folder of the build modules. */
static const char *const GD_CMAKE_DIR = "cmake";

/** The ThinLTO switches a build needs, with the policy that caps the cache. */
static const char *const GD_THINLTO_FLAGS[] = {"--thinlto-cache-dir=", "cache_size_bytes=2g",
                                               "--thinlto-jobs="};

/** Lines before and after a fetch that must turn precompiled headers off and back on. */
enum { GD_PCH_BEFORE = 3, GD_PCH_AFTER = 2 };

/** True for a build file of the cache rules: the root file and the modules of cmake/. */
static bool gd_is_cache_file(const char *path) {
    if (strcmp(path, GD_ROOT_CMAKE) == 0) {
        return true;
    }
    char dir[GD_PATH_CAP];
    gd_dirname(path, dir, sizeof dir);
    return strcmp(dir, GD_CMAKE_DIR) == 0 && gd_ends_with(path, ".cmake");
}

/** Joins the build files of the tree without their comments. The caller frees the buffer. */
static GdBuf gd_cache_text(const GdTree *tree) {
    GdBuf text = {.data = nullptr, .len = 0, .cap = 0};
    gd_buf_puts(&text, "");
    for (size_t i = 0; i < tree->files.count; i++) {
        const GdFile *file = gd_tree_at(tree, i);
        if (gd_is_cache_file(file->path)) {
            char *code = gd_strip_cmake_comments(file->text, file->len);
            gd_buf_add(&text, code, file->len);
            gd_buf_puts(&text, "\n");
            free(code);
        }
    }
    return text;
}

/** True when a span holds the piece anywhere. */
static bool gd_holds(GdSpan text, const char *piece) {
    return gd_find_text(text, piece) < text.len;
}

/** A finding about the build as a whole. */
static GdSite gd_build_site(const char *rule) {
    return (GdSite){.rule = rule, .path = GD_ROOT_CMAKE, .line = 0};
}

void gd_check_thinlto(const GdCtx *ctx, GdVec *out) {
    GdBuf build = gd_cache_text(ctx->tree);
    GdSpan text = {.ptr = build.data, .len = build.len};
    for (size_t i = 0; i < sizeof GD_THINLTO_FLAGS / sizeof GD_THINLTO_FLAGS[0]; i++) {
        if (!gd_holds(text, GD_THINLTO_FLAGS[i])) {
            gd_report(out, gd_build_site(RULE_THINLTO), "ThinLTO needs %s", GD_THINLTO_FLAGS[i]);
        }
    }
    gd_buf_free(&build);
}

void gd_check_third_party_lto(const GdCtx *ctx, GdVec *out) {
    GdBuf build = gd_cache_text(ctx->tree);
    if (!gd_holds((GdSpan){.ptr = build.data, .len = build.len}, "-fno-lto")) {
        gd_report(out, gd_build_site(RULE_NO_LTO),
                  "heavy third party static deps build with -fno-lto");
    }
    gd_buf_free(&build);
}

void gd_check_offline(const GdCtx *ctx, GdVec *out) {
    GdBuf build = gd_cache_text(ctx->tree);
    GdSpan text = {.ptr = build.data, .len = build.len};
    size_t pos = 0;
    GdSpan word;
    bool named = false;
    bool offline = false;
    while (!offline && gd_next_cmake_word(text, &pos, &word)) {
        offline = named && gd_span_is(word, "ON");
        named = gd_span_is(word, "FETCHCONTENT_FULLY_DISCONNECTED");
    }
    if (!offline) {
        gd_report(out, gd_build_site(RULE_OFFLINE), "FETCHCONTENT_FULLY_DISCONNECTED must be ON");
    }
    gd_buf_free(&build);
}

/** True when a line of the range holds the piece. */
static bool gd_range_holds(const GdVec *lines, size_t from, size_t end, const char *piece) {
    for (size_t i = from; i < end && i < lines->count; i++) {
        if (gd_holds(*(const GdSpan *)gd_vec_at(lines, i), piece)) {
            return true;
        }
    }
    return false;
}

/** Reports every fetch of one file that keeps precompiled headers on. */
static void gd_fetches(const GdFile *file, const GdVec *lines, GdVec *out) {
    for (size_t i = 0; i < lines->count; i++) {
        GdSpan line = gd_span_trim(*(const GdSpan *)gd_vec_at(lines, i));
        if (!gd_span_starts(line, "FetchContent_MakeAvailable(")) {
            continue;
        }
        size_t before = i > GD_PCH_BEFORE ? i - GD_PCH_BEFORE : 0;
        bool off = gd_range_holds(lines, before, i, "CMAKE_DISABLE_PRECOMPILE_HEADERS ON");
        bool back = gd_range_holds(lines, i + 1, i + 1 + GD_PCH_AFTER,
                                   "unset(CMAKE_DISABLE_PRECOMPILE_HEADERS)");
        if (!off || !back) {
            gd_report(out, (GdSite){.rule = RULE_PCH, .path = file->path, .line = (int)i + 1},
                      "FetchContent_MakeAvailable needs precompiled headers off");
        }
    }
}

/** Judges the lines of one CMake file, its comments blanked. */
typedef void (*GdLinesFn)(const GdFile *file, const GdVec *lines, GdVec *out);

/** Hands the lines of every CMake file that the cache rules read to the judge. */
static void gd_each_cache_file(const GdCtx *ctx, GdLinesFn judge, GdVec *out) {
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (!gd_is_cache_file(file->path)) {
            continue;
        }
        char *code = gd_strip_cmake_comments(file->text, file->len);
        GdVec lines = gd_vec_make(sizeof(GdSpan));
        size_t pos = 0;
        GdSpan line;
        while (gd_next_line(code, file->len, &pos, &line)) {
            *(GdSpan *)gd_vec_push(&lines) = line;
        }
        judge(file, &lines, out);
        gd_vec_free(&lines);
        free(code);
    }
}

void gd_check_pch(const GdCtx *ctx, GdVec *out) {
    gd_each_cache_file(ctx, gd_fetches, out);
}

/** True when a line takes a dependency revision from git describe. */
static bool gd_is_described(GdSpan line) {
    GdSpan code = gd_span_trim(line);
    if (!gd_holds(code, "git describe")) {
        return false;
    }
    bool run = gd_span_starts(code, "execute_process(") || gd_span_starts(code, "exec_program(");
    return run || gd_holds(code, "SDL_REVISION");
}

/** Reports every line of one file that takes a revision from git describe. */
static void gd_revisions(const GdFile *file, const GdVec *lines, GdVec *out) {
    for (size_t i = 0; i < lines->count; i++) {
        if (gd_is_described(*(const GdSpan *)gd_vec_at(lines, i))) {
            gd_report(out, (GdSite){.rule = RULE_REVISION, .path = file->path, .line = (int)i + 1},
                      "pin the revision from the release tag, not git describe");
        }
    }
}

void gd_check_revision(const GdCtx *ctx, GdVec *out) {
    gd_each_cache_file(ctx, gd_revisions, out);
}
