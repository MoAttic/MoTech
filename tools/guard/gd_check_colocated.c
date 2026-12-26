#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Rule id for a source with no test beside it. */
static const char *const RULE_MISSING = "test.colocated-missing";

/** Rule id for a test with no unit beside it. */
static const char *const RULE_ORPHAN = "test.colocated-orphan";

/** Rule id for a test that never includes its unit. */
static const char *const RULE_UNLINKED = "test.colocated-unlinked";

/** Rule id for a configured folder that holds no source. */
static const char *const RULE_EMPTY = "test.colocated-empty";

/** The name ending, before the extension, that marks a test. */
static const char *const GD_TEST_SUFFIX = "_test";

/** The extensions that the unit of a test may have, and that its include may name. */
static const char *const GD_UNIT_EXTS[] = {".c",   ".h",   ".cc", ".cpp",
                                           ".cxx", ".hpp", ".hh", ".inl"};

/** Number of unit extensions. */
static const size_t GD_UNIT_EXT_COUNT = sizeof GD_UNIT_EXTS / sizeof GD_UNIT_EXTS[0];

/** A source file taken apart into its folder, stem and extension. */
typedef struct GdUnit {
    char dir[GD_PATH_CAP];
    char stem[GD_PATH_CAP];
    const char *ext;
} GdUnit;

/** Takes the path of a source file apart. */
static GdUnit gd_unit_of(const char *path) {
    GdUnit unit = {.ext = strrchr(gd_basename(path), '.')};
    gd_dirname(path, unit.dir, sizeof unit.dir);
    gd_stem(path, unit.stem, sizeof unit.stem);
    return unit;
}

/** True when the tree holds the file named stem, suffix and extension in the folder of the unit. */
static bool gd_has_sibling(const GdTree *tree, const GdUnit *unit, const char *stem,
                           const char *ext) {
    GdBuf name = {.data = nullptr, .len = 0, .cap = 0};
    gd_buf_addf(&name, "%s%s", stem, ext);
    char path[GD_PATH_CAP];
    gd_join(unit->dir, name.data, path, sizeof path);
    gd_buf_free(&name);
    return gd_tree_find(tree, path) != nullptr;
}

/** True when an include names the unit, by its file name with any unit extension. */
static bool gd_names_unit(GdSpan rest, const char *stem) {
    if (rest.len < 2) {
        return false;
    }
    if (rest.ptr[0] != '"' && rest.ptr[0] != '<') {
        return false;
    }
    char close = rest.ptr[0] == '"' ? '"' : '>';
    const char *end = memchr(rest.ptr + 1, close, rest.len - 1);
    if (end == nullptr) {
        return false;
    }
    const char *name = rest.ptr + 1;
    for (const char *at = name; at < end; at++) {
        name = *at == '/' ? at + 1 : name;
    }
    size_t len = (size_t)(end - name);
    size_t stem_len = strlen(stem);
    if (len <= stem_len || memcmp(name, stem, stem_len) != 0) {
        return false;
    }
    GdSpan ext = {.ptr = name + stem_len, .len = len - stem_len};
    bool found = false;
    for (size_t i = 0; i < GD_UNIT_EXT_COUNT && !found; i++) {
        found = gd_span_is(ext, GD_UNIT_EXTS[i]);
    }
    return found;
}

/** True when some include directive outside the comments of a test names its unit. */
static bool gd_includes_unit(const GdFile *file, const char *stem) {
    char *code = gd_strip_comments(file->text, file->len);
    size_t pos = 0;
    GdSpan line;
    bool found = false;
    while (!found && gd_next_line(code, file->len, &pos, &line)) {
        GdSpan word;
        GdSpan rest;
        found = gd_directive(line, &word, &rest) && gd_span_is(word, "include") &&
                gd_names_unit(rest, stem);
    }
    free(code);
    return found;
}

/** Checks that a test has its unit beside it and includes it. */
static void gd_check_test(const GdCtx *ctx, const GdFile *file, GdUnit unit, GdVec *out) {
    unit.stem[strlen(unit.stem) - strlen(GD_TEST_SUFFIX)] = '\0';
    bool beside = false;
    for (size_t i = 0; i < GD_UNIT_EXT_COUNT && !beside; i++) {
        beside = gd_has_sibling(ctx->tree, &unit, unit.stem, GD_UNIT_EXTS[i]);
    }
    if (!beside) {
        gd_report(out, (GdSite){.rule = RULE_ORPHAN, .path = file->path, .line = 0},
                  "No source or header \"%s\" lies beside this test", unit.stem);
    } else if (!gd_includes_unit(file, unit.stem)) {
        gd_report(out, (GdSite){.rule = RULE_UNLINKED, .path = file->path, .line = 0},
                  "This test never includes its unit \"%s\"", unit.stem);
    }
}

/** Checks that a source has its test beside it, with the same extension. */
static void gd_check_source(const GdCtx *ctx, const GdFile *file, const GdUnit *unit, GdVec *out) {
    GdBuf stem = {.data = nullptr, .len = 0, .cap = 0};
    gd_buf_addf(&stem, "%s%s", unit->stem, GD_TEST_SUFFIX);
    if (!gd_has_sibling(ctx->tree, unit, stem.data, unit->ext)) {
        gd_report(out, (GdSite){.rule = RULE_MISSING, .path = file->path, .line = 0},
                  "No test \"%s%s\" lies beside this source", stem.data, unit->ext);
    }
    gd_buf_free(&stem);
}

/** True for a source file, which a header or an inline file is not. */
static bool gd_is_unit_source(const char *path, bool cpp) {
    bool unit =
        gd_is_source_ext(path, cpp) && !gd_ends_with(path, ".h") && !gd_ends_with(path, ".hpp");
    return unit && !gd_ends_with(path, ".hh") && !gd_ends_with(path, ".inl");
}

/** Checks every source and test of one folder and reports a folder with neither. */
static void gd_check_folder(const GdCtx *ctx, const char *folder, GdVec *out) {
    size_t sources = 0;
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (!gd_path_in_dir(file->path, folder) ||
            !gd_is_unit_source(file->path, gd_cfg_cpp(ctx->cfg))) {
            continue;
        }
        sources++;
        GdUnit unit = gd_unit_of(file->path);
        if (gd_ends_with(unit.stem, GD_TEST_SUFFIX)) {
            gd_check_test(ctx, file, unit, out);
        } else {
            gd_check_source(ctx, file, &unit, out);
        }
    }
    if (sources == 0) {
        gd_report(out, (GdSite){.rule = RULE_EMPTY, .path = folder, .line = 0},
                  "This colocated_dirs folder holds no source file");
    }
}

void gd_check_colocated(const GdCtx *ctx, GdVec *out) {
    const GdVec *folders = gd_cfg_list(ctx->cfg, GD_KEY_COLOCATED_DIRS);
    for (size_t i = 0; i < folders->count; i++) {
        gd_check_folder(ctx, gd_list_get(folders, i), out);
    }
}
