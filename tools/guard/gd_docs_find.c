#include <stdlib.h>
#include <string.h>

#include "gd_docs.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Marks a source that has no paired header in the pairing records. */
static const char *const GD_NO_HEADER = "-";

/** The module name given to a header that no config record claims. */
static const char *const GD_UNCLASSIFIED = "unclassified";

/** One public header known by its stem and path, with a flag set once a source pairs with it. */
typedef struct GdHeaderRef {
    char stem[GD_NAME_CAP];
    char path[GD_PATH_CAP];
    bool paired;
} GdHeaderRef;

/** Collects the quoted includes of one file into a list, without duplicates. */
static void gd_collect_includes(const GdFile *file, GdVec *list) {
    size_t pos = 0;
    GdSpan line;
    while (gd_next_line(file->text, file->len, &pos, &line)) {
        GdSpan word;
        GdSpan rest;
        bool include = gd_directive(line, &word, &rest) && gd_span_is(word, "include");
        if (!include || rest.len < 2 || rest.ptr[0] != '"') {
            continue;
        }
        char name[GD_PATH_CAP];
        size_t end = 1;
        while (end < rest.len && rest.ptr[end] != '"') {
            end++;
        }
        size_t n = end - 1 < sizeof name - 1 ? end - 1 : sizeof name - 1;
        memcpy(name, rest.ptr + 1, n);
        name[n] = '\0';
        if (end < rest.len && !gd_list_has(list, name)) {
            gd_list_add(list, name);
        }
    }
}

/** Lists the headers that sit directly inside one of the header folders. */
static GdVec gd_find_headers(const GdCtx *ctx) {
    GdVec found = gd_vec_make(sizeof(GdHeaderRef));
    const GdVec *dirs = gd_cfg_list(ctx->cfg, GD_KEY_HEADER_DIRS);
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        char dir[GD_PATH_CAP];
        gd_dirname(file->path, dir, sizeof dir);
        if (gd_ends_with(file->path, ".h") && gd_list_has(dirs, dir)) {
            GdHeaderRef *ref = gd_vec_push(&found);
            gd_stem(file->path, ref->stem, sizeof ref->stem);
            gd_copy(ref->path, sizeof ref->path, file->path);
        }
    }
    return found;
}

/** Finds the header reference with this stem, or null. */
static GdHeaderRef *gd_header_by_stem(GdVec *headers, const char *stem) {
    for (size_t i = 0; i < headers->count; i++) {
        GdHeaderRef *ref = gd_vec_at(headers, i);
        if (strcmp(ref->stem, stem) == 0) {
            return ref;
        }
    }
    return nullptr;
}

/** Picks the header that documents a source stem, or null when none does. */
static GdHeaderRef *gd_pair_header(const GdCtx *ctx, GdVec *headers, const char *stem) {
    char want[GD_NAME_CAP];
    if (!gd_cfg_pair(ctx->cfg, GD_KEY_DOC_PAIR, stem, want, sizeof want)) {
        gd_copy(want, sizeof want, stem);
    }
    return strcmp(want, GD_NO_HEADER) == 0 ? nullptr : gd_header_by_stem(headers, want);
}

/** Splits a documented path into its root and folder, using the first path part as the root. */
static void gd_split_root(const char *dir, GdModDoc *mod) {
    const char *slash = strchr(dir, '/');
    size_t root_len = slash != nullptr ? (size_t)(slash - dir) : strlen(dir);
    root_len = root_len < sizeof mod->root - 1 ? root_len : sizeof mod->root - 1;
    memcpy(mod->root, dir, root_len);
    mod->root[root_len] = '\0';
    gd_copy(mod->dir, sizeof mod->dir, slash != nullptr ? slash + 1 : "");
}

/** Fills the page path of a unit from its root, folder and stem. */
static void gd_set_doc_rel(GdModDoc *mod) {
    GdBuf path = {.data = nullptr, .len = 0, .cap = 0};
    gd_buf_addf(&path, "%s/", mod->root);
    if (mod->dir[0] != '\0') {
        gd_buf_addf(&path, "%s/", mod->dir);
    }
    gd_buf_addf(&path, "%s.md", mod->stem);
    gd_copy(mod->doc_rel, sizeof mod->doc_rel, path.data);
    gd_buf_free(&path);
}

/** True when the unit already lists this symbol with the same class and reason. */
static bool gd_has_mark(const GdModDoc *mod, const char *name, const GdAuthTag *tag) {
    for (size_t i = 0; i < mod->marks.count; i++) {
        const GdAuthMark *mark = gd_vec_at(&mod->marks, i);
        if (strcmp(mark->name, name) == 0 && mark->kind == tag->kind &&
            strcmp(mark->reason.data, tag->reason.data) == 0) {
            return true;
        }
    }
    return false;
}

/** Lists the valid authenticity tags of one symbol on its unit, each once. */
static void gd_add_marks(GdModDoc *mod, const GdDocSym *sym) {
    for (size_t i = 0; i < sym->auth.count; i++) {
        const GdAuthTag *tag = gd_vec_at(&sym->auth, i);
        if (!gd_auth_valid(tag) || gd_has_mark(mod, sym->name, tag)) {
            continue;
        }
        GdAuthMark *mark = gd_vec_push(&mod->marks);
        gd_copy(mark->name, sizeof mark->name, sym->name);
        mark->kind = tag->kind;
        gd_buf_add(&mark->reason, tag->reason.data, tag->reason.len);
    }
}

/**
 * Reads a source file, whose symbols are private. It gives the unit its description when the header
 * gave none, and the authenticity tags beside its symbols.
 */
static void gd_describe_source(const GdFile *file, GdModDoc *mod) {
    GdBuf desc = {.data = nullptr, .len = 0, .cap = 0};
    GdVec syms = gd_vec_make(sizeof(GdDocSym));
    gd_parse_docblocks(file, &desc, &syms);
    if (mod->desc.len == 0 && desc.len > 0) {
        gd_buf_add(&mod->desc, desc.data, desc.len);
    }
    for (size_t i = 0; i < syms.count; i++) {
        gd_add_marks(mod, gd_vec_at(&syms, i));
        gd_docsym_free(gd_vec_at(&syms, i));
    }
    gd_vec_free(&syms);
    gd_buf_free(&desc);
}

/** Reads the description and symbols of a file into a unit, as the header would give them. */
static void gd_read_unit(const GdCtx *ctx, GdModDoc *mod, const char *header, const char *source) {
    gd_copy(mod->header, sizeof mod->header, header != nullptr ? header : "");
    gd_copy(mod->source, sizeof mod->source, source != nullptr ? source : "");
    mod->syms = gd_vec_make(sizeof(GdDocSym));
    mod->marks = gd_vec_make(sizeof(GdAuthMark));
    mod->includes = gd_list_make();
    const GdFile *hf = header != nullptr ? gd_tree_find(ctx->tree, header) : nullptr;
    const GdFile *sf = source != nullptr ? gd_tree_find(ctx->tree, source) : nullptr;
    if (hf != nullptr) {
        gd_parse_docblocks(hf, &mod->desc, &mod->syms);
        gd_collect_includes(hf, &mod->includes);
        for (size_t i = 0; i < mod->syms.count; i++) {
            gd_add_marks(mod, gd_vec_at(&mod->syms, i));
        }
    }
    if (sf != nullptr) {
        gd_describe_source(sf, mod);
        gd_collect_includes(sf, &mod->includes);
    }
    if (mod->desc.len == 0 && sf != nullptr) {
        gd_buf_addf(&mod->desc, "Implementation unit `%s`.", source);
    } else if (mod->desc.len == 0) {
        gd_buf_addf(&mod->desc, "Header contract `%s`.", header);
    }
}

/** Adds the unit of one source file and its paired header, if any. */
static void gd_add_source_unit(const GdCtx *ctx, GdVec *mods, GdVec *headers, const GdFile *file) {
    GdModDoc *mod = gd_vec_push(mods);
    char dir[GD_PATH_CAP];
    gd_dirname(file->path, dir, sizeof dir);
    gd_stem(file->path, mod->stem, sizeof mod->stem);
    gd_split_root(dir, mod);
    GdHeaderRef *ref = gd_pair_header(ctx, headers, mod->stem);
    if (ref != nullptr) {
        ref->paired = true;
    }
    if (!gd_cfg_pair(ctx->cfg, GD_KEY_SOURCE, file->path, mod->module, sizeof mod->module)) {
        gd_copy(mod->module, sizeof mod->module, strrchr(dir, '/') + 1);
    }
    gd_set_doc_rel(mod);
    gd_read_unit(ctx, mod, ref != nullptr ? ref->path : nullptr, file->path);
}

/** Adds the unit of a header that no source pairs with. */
static void gd_add_header_unit(const GdCtx *ctx, GdVec *mods, const GdHeaderRef *ref) {
    GdModDoc *mod = gd_vec_push(mods);
    char dir[GD_PATH_CAP];
    gd_dirname(ref->path, dir, sizeof dir);
    gd_copy(mod->stem, sizeof mod->stem, ref->stem);
    gd_split_root(dir, mod);
    const char *root = gd_cfg_one(ctx->cfg, GD_KEY_INCLUDE_ROOT);
    const char *short_path = root != nullptr && gd_path_in_dir(ref->path, root)
                                 ? ref->path + strlen(root) + 1
                                 : ref->path;
    if (!gd_cfg_pair(ctx->cfg, GD_KEY_HEADER, short_path, mod->module, sizeof mod->module)) {
        gd_copy(mod->module, sizeof mod->module, GD_UNCLASSIFIED);
    }
    gd_set_doc_rel(mod);
    gd_read_unit(ctx, mod, ref->path, nullptr);
}

/** Orders two units by root, folder and stem. */
static int gd_mod_order(const void *left, const void *right) {
    const GdModDoc *a = left;
    const GdModDoc *b = right;
    int by_root = strcmp(a->root, b->root);
    int by_dir = strcmp(a->dir, b->dir);
    if (by_root != 0) {
        return by_root;
    }
    return by_dir != 0 ? by_dir : strcmp(a->stem, b->stem);
}

/** True when a path is a source file one folder below one of the source roots. */
static bool gd_is_unit_source(const char *path, const GdVec *roots) {
    char dir[GD_PATH_CAP];
    char parent[GD_PATH_CAP];
    gd_dirname(path, dir, sizeof dir);
    gd_dirname(dir, parent, sizeof parent);
    return gd_ends_with(path, ".c") && dir[0] != '\0' && gd_list_has(roots, parent);
}

GdVec gd_discover_modules(const GdCtx *ctx) {
    GdVec mods = gd_vec_make(sizeof(GdModDoc));
    GdVec headers = gd_find_headers(ctx);
    const GdVec *roots = gd_cfg_list(ctx->cfg, GD_KEY_SOURCE_DIRS);
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_is_unit_source(file->path, roots)) {
            gd_add_source_unit(ctx, &mods, &headers, file);
        }
    }
    for (size_t i = 0; i < headers.count; i++) {
        const GdHeaderRef *ref = gd_vec_at(&headers, i);
        if (!ref->paired) {
            gd_add_header_unit(ctx, &mods, ref);
        }
    }
    gd_vec_free(&headers);
    if (mods.count > 1) {
        qsort(mods.data, mods.count, sizeof(GdModDoc), gd_mod_order);
    }
    return mods;
}

void gd_modules_free(GdVec *mods) {
    for (size_t i = 0; i < mods->count; i++) {
        GdModDoc *mod = gd_vec_at(mods, i);
        gd_buf_free(&mod->desc);
        for (size_t s = 0; s < mod->syms.count; s++) {
            gd_docsym_free(gd_vec_at(&mod->syms, s));
        }
        gd_vec_free(&mod->syms);
        for (size_t m = 0; m < mod->marks.count; m++) {
            GdAuthMark *mark = gd_vec_at(&mod->marks, m);
            gd_buf_free(&mark->reason);
        }
        gd_vec_free(&mod->marks);
        gd_list_free(&mod->includes);
    }
    gd_vec_free(mods);
}
