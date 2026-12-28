#include <stdlib.h>
#include <string.h>

#include "gd_docs.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Page bounds, in lines and bytes. */
enum { GD_MAX_DOC_LINES = 150, GD_MAX_DOC_BYTES = 8192 };

/** The bytes of the middle dot character. */
static const char GD_MIDDLE_DOT[] = "\xC2\xB7";

/** Phrases that only the meta page may use to state documentation rules. */
static const char *const GD_META_PHRASES[] = {"add a line on this page", "must be renamed here",
                                              "how to write and maintain", "pages in `docs/` must"};

/** Folders that the generator replaced and that must no longer exist. */
static const char *const GD_LEGACY_DIRS[] = {"Modules", "Source"};

/** Rule id of a leftover legacy folder. */
static const char *const RULE_LEGACY = "docs.legacy-modules-dir";

/** Rule id of a page whose name is not PascalCase. */
static const char *const RULE_PASCAL = "docs.filename-pascal";

/** Rule id of two pages that share a base name. */
static const char *const RULE_UNIQUE = "docs.unique-basename";

/** Rule id of a page over the line bound. */
static const char *const RULE_LINES = "docs.line-bound";

/** Rule id of a page over the byte bound. */
static const char *const RULE_BYTES = "docs.byte-bound";

/** Rule id of a middle dot in a page. */
static const char *const RULE_DOT = "docs.no-middle-dot";

/** Rule id of documentation rules stated outside the meta page. */
static const char *const RULE_META = "docs.meta-authority";

/** Rule id of a link to a page or asset that does not exist. */
static const char *const RULE_DEAD = "docs.dead-link";

/** Rule id of a generated page that is missing. */
static const char *const RULE_MISSING = "docs.missing-generated";

/** Rule id of a generated page that is out of date or left over. */
static const char *const RULE_STALE = "docs.stale-generated";

/** Rule id of an index page without its generated block markers. */
static const char *const RULE_MARKERS = "docs.missing-markers";

/** The sets every page check shares: the pages seen so far and their base names. */
typedef struct GdDocSet {
    GdVec rels;
    GdVec stems;
    GdVec roots;
} GdDocSet;

/** Pushes the first path part of every entry of a list into the roots list. */
static void gd_add_roots(const GdVec *dirs, GdVec *roots) {
    for (size_t i = 0; i < dirs->count; i++) {
        const char *dir = gd_list_get(dirs, i);
        const char *slash = strchr(dir, '/');
        size_t len = slash != nullptr ? (size_t)(slash - dir) : strlen(dir);
        char root[GD_NAME_CAP];
        size_t n = len < sizeof root - 1 ? len : sizeof root - 1;
        memcpy(root, dir, n);
        root[n] = '\0';
        if (!gd_list_has(roots, root)) {
            gd_list_add(roots, root);
        }
    }
}

/** True when a page path relative to the docs folder lies in a generated mirror folder. */
static bool gd_is_mirrored(const char *rel, const GdVec *roots) {
    return strchr(rel, '/') != nullptr && gd_path_under(rel, roots);
}

/** True when the generator owns a page, so one it does not render is a leftover. */
static bool gd_is_owned(const char *rel, const GdVec *roots) {
    return gd_is_mirrored(rel, roots) || gd_path_in_dir(rel, GD_INDEX_DIR);
}

bool gd_docs_is_owned(const GdCtx *ctx, const char *path) {
    const char *docs = gd_cfg_one(ctx->cfg, GD_KEY_DOCS_DIR);
    GdVec roots = gd_list_make();
    gd_add_roots(gd_cfg_list(ctx->cfg, GD_KEY_HEADER_DIRS), &roots);
    gd_add_roots(gd_cfg_list(ctx->cfg, GD_KEY_SOURCE_DIRS), &roots);
    bool inside = gd_path_in_dir(path, docs) && gd_ends_with(path, ".md");
    bool owned = inside && gd_is_owned(path + strlen(docs) + 1, &roots);
    gd_list_free(&roots);
    return owned;
}

/** True when the stem is a capital letter followed by letters and digits only. */
static bool gd_is_pascal(const char *stem) {
    if (stem[0] < 'A' || stem[0] > 'Z') {
        return false;
    }
    for (size_t i = 1; stem[i] != '\0'; i++) {
        if (!gd_is_word(stem[i]) || stem[i] == '_') {
            return false;
        }
    }
    return true;
}

/** Checks the name rules of one page that is not generated. */
static void gd_check_page_name(const GdFile *file, GdDocSet *set, GdVec *out) {
    char stem[GD_NAME_CAP];
    gd_stem(file->path, stem, sizeof stem);
    const char *name = gd_basename(file->path);
    if (strcmp(name, "_Sidebar.md") != 0 && !gd_is_pascal(stem)) {
        gd_report(out, (GdSite){.rule = RULE_PASCAL, .path = file->path, .line = 0},
                  "Doc filename \"%s\" must be PascalCase", name);
    }
    if (gd_list_has(&set->stems, stem)) {
        gd_report(out, (GdSite){.rule = RULE_UNIQUE, .path = file->path, .line = 0},
                  "Duplicate doc basename \"%s\"", stem);
    }
    gd_list_add(&set->stems, stem);
}

/** Checks the size bounds of one page. */
static void gd_check_page_size(const GdFile *file, GdVec *out) {
    int lines = gd_count_lines(file->text, file->len);
    if (lines > GD_MAX_DOC_LINES) {
        gd_report(out, (GdSite){.rule = RULE_LINES, .path = file->path, .line = lines},
                  "Doc page has %d lines (limit %d)", lines, GD_MAX_DOC_LINES);
    }
    if (file->len > GD_MAX_DOC_BYTES) {
        gd_report(out, (GdSite){.rule = RULE_BYTES, .path = file->path, .line = 0},
                  "Doc page is %zu bytes (limit %d)", file->len, GD_MAX_DOC_BYTES);
    }
}

/** Checks the middle dot and the meta authority rules on each line of one page. */
static void gd_check_page_lines(const GdFile *file, GdVec *out) {
    bool is_meta = strcmp(gd_basename(file->path), "Meta.md") == 0;
    char *lower = gd_lower(file->text, file->len);
    size_t pos = 0;
    GdSpan line;
    int number = 0;
    while (gd_next_line(file->text, file->len, &pos, &line)) {
        number++;
        if (gd_find_text(line, GD_MIDDLE_DOT) < line.len) {
            gd_report(out, (GdSite){.rule = RULE_DOT, .path = file->path, .line = number},
                      "Middle dot character is forbidden in docs");
        }
        GdSpan low = {.ptr = lower + (line.ptr - file->text), .len = line.len};
        for (size_t i = 0; !is_meta && i < sizeof GD_META_PHRASES / sizeof GD_META_PHRASES[0];
             i++) {
            if (gd_find_text(low, GD_META_PHRASES[i]) < low.len) {
                gd_report(out, (GdSite){.rule = RULE_META, .path = file->path, .line = number},
                          "Documentation maintenance rules belong only in the meta page");
            }
        }
    }
    free(lower);
}

/** True when a link target points outside the docs folder tree. */
static bool gd_is_external(const char *target) {
    bool web = gd_starts_with(target, "http://") || gd_starts_with(target, "https://");
    return web || gd_starts_with(target, "#") || gd_starts_with(target, "mailto:");
}

/** Finds the bracket that closes the one at open, counting the pairs between, or the length. */
static size_t gd_label_end(GdSpan line, size_t open) {
    int depth = 0;
    for (size_t i = open; i < line.len; i++) {
        depth += line.ptr[i] == '[' ? 1 : 0;
        depth -= line.ptr[i] == ']' ? 1 : 0;
        if (depth == 0) {
            return i;
        }
    }
    return line.len;
}

/**
 * Reads the next markdown link target of a line and moves pos into the link, so a link inside the
 * label, such as a badge image, is read too.
 */
static bool gd_next_link(GdSpan line, size_t *pos, GdSpan *target) {
    for (size_t i = *pos; i < line.len; i++) {
        if (line.ptr[i] != '[') {
            continue;
        }
        size_t close = gd_label_end(line, i);
        bool linked = close > i + 1 && close + 1 < line.len && line.ptr[close + 1] == '(';
        size_t end = close + 2;
        while (linked && end < line.len && line.ptr[end] != ')') {
            end++;
        }
        if (linked && end < line.len && end > close + 2) {
            *target = (GdSpan){.ptr = line.ptr + close + 2, .len = end - close - 2};
            *pos = i + 1;
            return true;
        }
    }
    *pos = line.len;
    return false;
}

/** One page under link checking, with the context and the sets it is judged against. */
typedef struct GdPageUnit {
    const GdCtx *ctx;
    const GdFile *file;
    const GdDocSet *set;
} GdPageUnit;

/** Reports a link to a picture that the docs folder does not hold. */
static void gd_check_asset(const GdPageUnit *unit, const char *text, GdSite site,
                           const char *resolved, GdVec *out) {
    char asset[GD_PATH_CAP];
    gd_join(gd_cfg_one(unit->ctx->cfg, GD_KEY_DOCS_DIR), resolved, asset, sizeof asset);
    if (gd_tree_find(unit->ctx->tree, asset) == nullptr) {
        gd_report(out, site, "Missing asset link \"%s\"", text);
    }
}

/** Checks one link target found in a page. */
static void gd_check_link_target(const GdPageUnit *unit, GdSpan target, int number, GdVec *out) {
    const GdCtx *ctx = unit->ctx;
    const GdFile *file = unit->file;
    const GdDocSet *set = unit->set;
    char text[GD_PATH_CAP];
    size_t n = target.len < sizeof text - 1 ? target.len : sizeof text - 1;
    memcpy(text, target.ptr, n);
    text[n] = '\0';
    char *hash = strchr(text, '#');
    if (hash != nullptr) {
        *hash = '\0';
    }
    if (gd_is_external(text) || text[0] == '\0') {
        return;
    }
    GdSite site = {.rule = RULE_DEAD, .path = file->path, .line = number};
    if (hash == nullptr && target.len > n) {
        gd_report(out, site, "Link target is longer than %zu bytes", sizeof text - 1);
        return;
    }
    const char *docs = gd_cfg_one(ctx->cfg, GD_KEY_DOCS_DIR);
    char here[GD_PATH_CAP];
    char joined[GD_PATH_CAP];
    char resolved[GD_PATH_CAP];
    gd_dirname(file->path + strlen(docs) + 1, here, sizeof here);
    gd_join(here, text, joined, sizeof joined);
    gd_normpath(joined, resolved, sizeof resolved);
    if (gd_ends_with(text, ".svg") || gd_ends_with(text, ".png")) {
        gd_check_asset(unit, text, site, resolved, out);
        return;
    }
    char with_ext[GD_PATH_CAP];
    gd_join("", resolved, with_ext, sizeof with_ext);
    gd_copy(with_ext + strlen(with_ext), sizeof with_ext - strlen(with_ext), ".md");
    char stem[GD_NAME_CAP];
    gd_stem(text, stem, sizeof stem);
    if (!gd_list_has(&set->rels, resolved) && !gd_list_has(&set->rels, with_ext) &&
        !gd_list_has(&set->stems, stem)) {
        gd_report(out, site, "Wiki link \"%s\" does not match any page in docs/", text);
    }
}

/** Checks every link of one page. */
static void gd_check_page_links(const GdCtx *ctx, const GdFile *file, const GdDocSet *set,
                                GdVec *out) {
    GdPageUnit unit = {.ctx = ctx, .file = file, .set = set};
    size_t pos = 0;
    GdSpan line;
    int number = 0;
    while (gd_next_line(file->text, file->len, &pos, &line)) {
        number++;
        size_t at = 0;
        GdSpan target;
        while (gd_next_link(line, &at, &target)) {
            gd_check_link_target(&unit, target, number, out);
        }
    }
}

/** Reports a legacy folder, or a page that must not exist, when the tree holds one. */
static void gd_check_legacy(const GdCtx *ctx, const char *docs, GdVec *out) {
    for (size_t i = 0; i < sizeof GD_LEGACY_DIRS / sizeof GD_LEGACY_DIRS[0]; i++) {
        char dir[GD_PATH_CAP];
        gd_join(docs, GD_LEGACY_DIRS[i], dir, sizeof dir);
        for (size_t f = 0; f < ctx->tree->files.count; f++) {
            if (gd_path_in_dir(gd_tree_at(ctx->tree, f)->path, dir)) {
                gd_report(
                    out, (GdSite){.rule = RULE_LEGACY, .path = dir, .line = 0},
                    "Legacy %s folder must be removed in favor of the generated mirror folders",
                    GD_LEGACY_DIRS[i]);
                break;
            }
        }
    }
}

/** Reports the generated pages that are missing, stale or left over. */
static void gd_check_parity(const GdCtx *ctx, const GdDocSet *set, const char *docs, GdVec *out) {
    GdTree expected = gd_tree_make();
    gd_docs_expected(ctx, &expected, out);
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        const char *rel = file->path + strlen(docs) + 1;
        bool page = gd_path_in_dir(file->path, docs) && gd_ends_with(file->path, ".md");
        if (page && gd_is_owned(rel, &set->roots) &&
            gd_tree_find(&expected, file->path) == nullptr) {
            gd_report(out, (GdSite){.rule = RULE_STALE, .path = file->path, .line = 0},
                      "Leftover generated page not matched by any source unit or folder");
        }
    }
    for (size_t i = 0; i < expected.files.count; i++) {
        const GdFile *want = gd_tree_at(&expected, i);
        const GdFile *have = gd_tree_find(ctx->tree, want->path);
        GdSite site = {.rule = RULE_MISSING, .path = want->path, .line = 0};
        if (have == nullptr) {
            gd_report(out, site, "Missing generated doc page, run the guard generate mode");
        } else if (have->len != want->len || memcmp(have->text, want->text, want->len) != 0) {
            site.rule = RULE_STALE;
            gd_report(out, site, "Generated doc page is out of date, run the guard generate mode");
        }
    }
    gd_tree_free(&expected);
}

/** Frees the page sets. */
static void gd_docset_free(GdDocSet *set) {
    gd_list_free(&set->rels);
    gd_list_free(&set->stems);
    gd_list_free(&set->roots);
}

/** Checks every page of the docs folder one by one. */
static void gd_check_pages(const GdCtx *ctx, GdDocSet *set, const char *docs, GdVec *out) {
    GdVec pages = gd_list_make();
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_path_in_dir(file->path, docs) && gd_ends_with(file->path, ".md")) {
            gd_list_add(&pages, file->path);
            gd_list_add(&set->rels, file->path + strlen(docs) + 1);
        }
    }
    for (size_t i = 0; i < pages.count; i++) {
        const GdFile *file = gd_tree_find(ctx->tree, gd_list_get(&pages, i));
        if (!gd_is_mirrored(file->path + strlen(docs) + 1, &set->roots)) {
            gd_check_page_name(file, set, out);
        }
        gd_check_page_size(file, out);
        gd_check_page_lines(file, out);
    }
    for (size_t i = 0; i < pages.count; i++) {
        gd_check_page_links(ctx, gd_tree_find(ctx->tree, gd_list_get(&pages, i)), set, out);
    }
    gd_list_free(&pages);
}

void gd_check_docs(const GdCtx *ctx, GdVec *out) {
    const char *docs = gd_cfg_one(ctx->cfg, GD_KEY_DOCS_DIR);
    if (docs == nullptr) {
        return;
    }
    GdDocSet set = {.rels = gd_list_make(), .stems = gd_list_make(), .roots = gd_list_make()};
    gd_add_roots(gd_cfg_list(ctx->cfg, GD_KEY_HEADER_DIRS), &set.roots);
    gd_add_roots(gd_cfg_list(ctx->cfg, GD_KEY_SOURCE_DIRS), &set.roots);
    gd_check_legacy(ctx, docs, out);
    gd_check_pages(ctx, &set, docs, out);
    gd_check_parity(ctx, &set, docs, out);
    gd_docset_free(&set);
}

/** Replaces the generated block of one index page that exists in the tree. */
static void gd_expect_index(const GdCtx *ctx, const GdVec *mods, bool home, GdTree *expected,
                            GdVec *out) {
    char path[GD_PATH_CAP];
    gd_join(gd_cfg_one(ctx->cfg, GD_KEY_DOCS_DIR), home ? "Home.md" : "_Sidebar.md", path,
            sizeof path);
    const GdFile *file = gd_tree_find(ctx->tree, path);
    if (file == nullptr) {
        return;
    }
    GdBuf block = {.data = nullptr, .len = 0, .cap = 0};
    GdBuf text = {.data = nullptr, .len = 0, .cap = 0};
    if (home) {
        gd_render_home_block(mods, &block);
    } else {
        gd_render_sidebar_block(mods, &block);
    }
    if (gd_replace_block(file->text, block.data, &text)) {
        gd_tree_add(expected, path, text.data, text.len);
    } else {
        gd_report(out, (GdSite){.rule = RULE_MARKERS, .path = path, .line = 0},
                  "the page has no generated module block markers");
    }
    gd_buf_free(&block);
    gd_buf_free(&text);
}

void gd_docs_expected(const GdCtx *ctx, GdTree *expected, GdVec *out) {
    GdVec mods = gd_discover_modules(ctx);
    gd_docs_render(ctx, &mods, expected);
    gd_expect_index(ctx, &mods, true, expected, out);
    gd_expect_index(ctx, &mods, false, expected, out);
    gd_modules_free(&mods);
}
