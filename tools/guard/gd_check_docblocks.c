#include <stdlib.h>
#include <string.h>

#include "gd_docs.h"
#include "gd_paths.h"
#include "gd_text.h"

/** Rule id of a header without a module docblock. */
static const char *const RULE_MODULE_TAG = "docs.missing-module-tag";

/** Rule id of a symbol docblock without a behavior tag. */
static const char *const RULE_BEHAVIOR_TAG = "docs.missing-behavior-tag";

/** Rule id of a public function without a docblock. */
static const char *const RULE_UNDOC = "docs.undocumented-symbol";

/** Reads the public function name a code line declares, or returns an empty span. */
static GdSpan gd_declared_name(GdSpan line, const char *prefix) {
    size_t plen = strlen(prefix);
    for (size_t i = 0; i + plen <= line.len; i++) {
        bool starts =
            (i == 0 || !gd_is_word(line.ptr[i - 1])) && memcmp(line.ptr + i, prefix, plen) == 0;
        if (!starts) {
            continue;
        }
        size_t end = i + plen;
        while (end < line.len && gd_is_word(line.ptr[end])) {
            end++;
        }
        size_t at = end;
        while (at < line.len && gd_is_space(line.ptr[at])) {
            at++;
        }
        if (at < line.len && line.ptr[at] == '(') {
            return (GdSpan){.ptr = line.ptr + i, .len = end - i};
        }
        i = end;
    }
    return (GdSpan){.ptr = line.ptr, .len = 0};
}

/** True when a symbol list holds a symbol with this exact name. */
static bool gd_has_symbol(const GdVec *syms, GdSpan name) {
    for (size_t i = 0; i < syms->count; i++) {
        const GdDocSym *sym = gd_vec_at(syms, i);
        if (gd_span_is(name, sym->name)) {
            return true;
        }
    }
    return false;
}

/** Checks that every exported function prototype of a header has a docblock. */
static void gd_check_prototypes(const GdFile *file, const GdVec *syms, const char *prefix,
                                GdVec *out) {
    char *code = gd_strip_comments(file->text, file->len);
    size_t pos = 0;
    GdSpan line;
    int number = 0;
    while (gd_next_line(code, file->len, &pos, &line)) {
        number++;
        bool skipped = line.len == 0 || strchr(" \t#", line.ptr[0]) != nullptr ||
                       gd_span_starts(line, "typedef");
        GdSpan name = skipped ? line : gd_declared_name(line, prefix);
        if (!skipped && name.len > 0 && !gd_has_symbol(syms, name)) {
            gd_report(out, (GdSite){.rule = RULE_UNDOC, .path = file->path, .line = number},
                      "Public function \"%.*s\" lacks a docblock with @behavior", (int)name.len,
                      name.ptr);
        }
    }
    free(code);
}

/** Checks the docblock tags of one public header. */
static void gd_check_header_docs(const GdFile *file, const char *prefix, GdVec *out) {
    GdBuf desc = {.data = nullptr, .len = 0, .cap = 0};
    GdVec syms = gd_vec_make(sizeof(GdDocSym));
    gd_parse_docblocks(file, &desc, &syms);
    if (desc.len == 0) {
        gd_report(out, (GdSite){.rule = RULE_MODULE_TAG, .path = file->path, .line = 1},
                  "Public header is missing a module docblock");
    }
    for (size_t i = 0; i < syms.count; i++) {
        const GdDocSym *sym = gd_vec_at(&syms, i);
        if (sym->behavior.len == 0) {
            gd_report(out,
                      (GdSite){.rule = RULE_BEHAVIOR_TAG, .path = file->path, .line = sym->line},
                      "Symbol \"%s\" docblock is missing @behavior", sym->name);
        }
    }
    if (prefix != nullptr) {
        gd_check_prototypes(file, &syms, prefix, out);
    }
    for (size_t i = 0; i < syms.count; i++) {
        gd_docsym_free(gd_vec_at(&syms, i));
    }
    gd_vec_free(&syms);
    gd_buf_free(&desc);
}

void gd_check_docblocks(const GdCtx *ctx, GdVec *out) {
    const GdVec *dirs = gd_cfg_list(ctx->cfg, GD_KEY_HEADER_DIRS);
    const char *prefix = gd_cfg_one(ctx->cfg, GD_KEY_SYMBOL_PREFIX);
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_path_under(file->path, dirs) && gd_ends_with(file->path, ".h")) {
            gd_check_header_docs(file, prefix, out);
        }
    }
}
