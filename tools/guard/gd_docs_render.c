#include <stdlib.h>
#include <string.h>

#include "gd_docs.h"
#include "gd_paths.h"
#include "gd_text.h"

/** The first line of every generated page. */
static const char *const GD_GENERATED_MARKER = "<!-- motech:generated, do not edit by hand -->";

/** The marker that opens a generated index block. */
static const char *const GD_BLOCK_BEGIN = "<!-- motech:modules:begin -->";

/** The marker that closes a generated index block. */
static const char *const GD_BLOCK_END = "<!-- motech:modules:end -->";

/** Returns unit number index of a module list. */
static const GdModDoc *gd_mod_at(const GdVec *mods, size_t index) {
    return gd_vec_at(mods, index);
}

/** Writes a markdown link from one page to another, labelled with the text. */
static void gd_link(GdBuf *out, const char *from_rel, const char *to_rel, const char *label) {
    char dir[GD_PATH_CAP];
    char rel[GD_PATH_CAP];
    gd_dirname(from_rel, dir, sizeof dir);
    gd_relpath(dir, to_rel, rel, sizeof rel);
    gd_buf_addf(out, "[%s](%s)", label, rel);
}

/** Writes the previous, up and next links that open a page. */
static void gd_render_nav(const GdVec *mods, size_t index, GdBuf *out) {
    const GdModDoc *mod = gd_mod_at(mods, index);
    if (index > 0) {
        gd_link(out, mod->doc_rel, gd_mod_at(mods, index - 1)->doc_rel, "Prev");
    } else {
        gd_buf_puts(out, "Prev");
    }
    gd_buf_puts(out, " | ");
    gd_link(out, mod->doc_rel, "Home.md", "Up");
    gd_buf_puts(out, " | ");
    if (index + 1 < mods->count) {
        gd_link(out, mod->doc_rel, gd_mod_at(mods, index + 1)->doc_rel, "Next");
    } else {
        gd_buf_puts(out, "Next");
    }
    gd_buf_puts(out, "\n");
}

/** True when the symbol belongs to the types list and not to the functions list. */
static bool gd_is_type_sym(const GdDocSym *sym) {
    return sym->kind != GD_SYM_FUNCTION;
}

/** Writes one section of a page that lists the symbols of one family. */
static void gd_render_section(const GdModDoc *mod, const char *title, bool types, GdBuf *out) {
    bool opened = false;
    for (size_t i = 0; i < mod->syms.count; i++) {
        const GdDocSym *sym = gd_vec_at(&mod->syms, i);
        if (gd_is_type_sym(sym) != types) {
            continue;
        }
        if (!opened) {
            gd_buf_addf(out, "\n## %s\n\n", title);
            opened = true;
        }
        const GdBuf *detail = sym->behavior.len > 0 ? &sym->behavior : &sym->summary;
        gd_buf_addf(out, "- `%s`: %s\n", sym->name, detail->len > 0 ? detail->data : "");
    }
}

/** Writes the section that lists each tagged symbol with its class and reason. */
static void gd_render_authenticity(const GdModDoc *mod, GdBuf *out) {
    if (mod->marks.count > 0) {
        gd_buf_puts(out, "\n## Authenticity\n\n");
    }
    for (size_t i = 0; i < mod->marks.count; i++) {
        const GdAuthMark *mark = gd_vec_at(&mod->marks, i);
        gd_buf_addf(out, "- `%s`: %s. %s\n", mark->name, gd_auth_label(mark->kind),
                    mark->reason.data);
    }
}

/** Finds the unit whose header is the quoted include, or returns the count when none is. */
static size_t gd_unit_of_include(const GdCtx *ctx, const GdVec *mods, const char *include) {
    const char *root = gd_cfg_one(ctx->cfg, GD_KEY_INCLUDE_ROOT);
    for (size_t i = 0; i < mods->count; i++) {
        const GdModDoc *mod = gd_mod_at(mods, i);
        bool inside =
            mod->header[0] != '\0' && root != nullptr && gd_path_in_dir(mod->header, root);
        if (inside && strcmp(mod->header + strlen(root) + 1, include) == 0) {
            return i;
        }
    }
    return mods->count;
}

/** Fills the matrix that says which unit includes the header of which other unit. */
static bool *gd_uses_matrix(const GdCtx *ctx, const GdVec *mods) {
    size_t count = mods->count;
    bool *uses = gd_xalloc(count * count * sizeof(bool) + 1);
    memset(uses, 0, count * count * sizeof(bool) + 1);
    for (size_t i = 0; i < count; i++) {
        const GdModDoc *mod = gd_mod_at(mods, i);
        for (size_t k = 0; k < mod->includes.count; k++) {
            size_t target = gd_unit_of_include(ctx, mods, gd_list_get(&mod->includes, k));
            if (target < count && target != i) {
                uses[i * count + target] = true;
            }
        }
    }
    return uses;
}

/** Lists the links of the units that a flag column selects, or writes the word none. */
static void gd_render_links(const GdVec *mods, size_t index, const bool *flags, size_t stride,
                            GdBuf *out) {
    const GdModDoc *here = gd_mod_at(mods, index);
    bool any = false;
    for (size_t j = 0; j < mods->count; j++) {
        if (flags[j * stride]) {
            const GdModDoc *there = gd_mod_at(mods, j);
            gd_buf_puts(out, "\n  - ");
            gd_link(out, here->doc_rel, there->doc_rel, there->stem);
            any = true;
        }
    }
    gd_buf_puts(out, any ? "" : " none");
}

/** Builds a column view of the matrix: row i of the uses side, or column i of the used by side. */
static void gd_render_related(const GdVec *mods, size_t index, const bool *uses, GdBuf *out) {
    size_t count = mods->count;
    const GdModDoc *mod = gd_mod_at(mods, index);
    gd_buf_addf(out, "\n---\n\n## Related\n\n- Module: `%s`\n- Uses:", mod->module);
    gd_render_links(mods, index, uses + index * count, 1, out);
    gd_buf_puts(out, "\n- Used By:");
    gd_render_links(mods, index, uses + index, count, out);
    gd_buf_puts(out, "\n");
}

/** Renders one generated module page. */
static void gd_render_page(const GdVec *mods, size_t index, const bool *uses, GdBuf *out) {
    const GdModDoc *mod = gd_mod_at(mods, index);
    gd_buf_addf(out, "%s\n", GD_GENERATED_MARKER);
    gd_render_nav(mods, index, out);
    gd_buf_addf(out, "\n# %s\n\n%s\n\n- Module: `%s`\n", mod->stem, mod->desc.data, mod->module);
    if (mod->header[0] != '\0') {
        gd_buf_addf(out, "- Header: `%s`\n", mod->header);
    }
    if (mod->source[0] != '\0') {
        gd_buf_addf(out, "- Source: `%s`\n", mod->source);
    }
    gd_render_section(mod, "Types", true, out);
    gd_render_section(mod, "Functions", false, out);
    gd_render_authenticity(mod, out);
    gd_render_related(mods, index, uses, out);
}

/** Renders the page that lists every pointer hazard tag of the public contracts. */
static void gd_render_hazards(const GdVec *mods, GdBuf *out) {
    gd_buf_addf(out, "%s\n[Up](Home.md)\n\n# Pointer Hazards\n\n", GD_GENERATED_MARKER);
    gd_buf_puts(out, "Every `@hazard` tag declared in public engine contracts. "
                     "A caller MUST follow the hazard of each symbol it uses.\n\n");
    bool any = false;
    for (size_t i = 0; i < mods->count; i++) {
        const GdModDoc *mod = gd_mod_at(mods, i);
        for (size_t s = 0; s < mod->syms.count; s++) {
            const GdDocSym *sym = gd_vec_at(&mod->syms, s);
            if (sym->hazard.len > 0) {
                gd_buf_addf(out, "- `%s` ([%s](%s)): %s\n", sym->name, mod->stem, mod->doc_rel,
                            sym->hazard.data);
                any = true;
            }
        }
    }
    if (!any) {
        gd_buf_puts(out, "No `@hazard` tags are currently declared.\n");
    }
}

/** Adds one generated file to the tree under the docs folder. */
static void gd_emit(const GdCtx *ctx, GdTree *tree, const char *rel, const GdBuf *text) {
    char path[GD_PATH_CAP];
    gd_join(gd_cfg_one(ctx->cfg, GD_KEY_DOCS_DIR), rel, path, sizeof path);
    gd_tree_add(tree, path, text->data != nullptr ? text->data : "", text->len);
}

/** Counts the functions and the other symbols of a unit. */
static void gd_count_syms(const GdModDoc *mod, int *funcs, int *types) {
    *funcs = 0;
    *types = 0;
    for (size_t i = 0; i < mod->syms.count; i++) {
        const GdDocSym *sym = gd_vec_at(&mod->syms, i);
        if (gd_is_type_sym(sym)) {
            (*types)++;
        } else {
            (*funcs)++;
        }
    }
}

/** True when the unit at index starts a new root or a new folder compared with the one before. */
static bool gd_new_folder(const GdVec *mods, size_t index) {
    if (index == 0) {
        return true;
    }
    const GdModDoc *prev = gd_mod_at(mods, index - 1);
    const GdModDoc *mod = gd_mod_at(mods, index);
    return strcmp(prev->root, mod->root) != 0 || strcmp(prev->dir, mod->dir) != 0;
}

/**
 * Writes the path of the index page of a unit's folder under the docs folder: the index folder,
 * then the root and folder names joined in PascalCase.
 */
static void gd_index_rel(const GdModDoc *mod, char *out, size_t cap) {
    const char *const parts[] = {mod->root, mod->dir};
    char name[GD_PATH_CAP];
    size_t n = 0;
    for (size_t p = 0; p < sizeof parts / sizeof parts[0]; p++) {
        bool upper = true;
        for (const char *c = parts[p]; *c != '\0' && n + sizeof ".md" < sizeof name; c++) {
            if (*c == '/' || *c == '_' || *c == '-') {
                upper = true;
                continue;
            }
            name[n++] = upper && *c >= 'a' && *c <= 'z' ? (char)(*c - 'a' + 'A') : *c;
            upper = false;
        }
    }
    gd_copy(name + n, sizeof name - n, ".md");
    gd_join(GD_INDEX_DIR, name, out, cap);
}

/** Writes the line that lists one unit on the index page of its folder. */
static void gd_render_entry(const GdModDoc *mod, const char *from_rel, GdBuf *out) {
    int funcs;
    int types;
    gd_count_syms(mod, &funcs, &types);
    gd_buf_puts(out, "- ");
    gd_link(out, from_rel, mod->doc_rel, mod->stem);
    gd_buf_addf(out, ": %s", mod->module);
    /* A unit without a public symbol has no counts. */
    if (funcs + types > 0) {
        gd_buf_addf(out, ", %d functions, %d types", funcs, types);
    }
    gd_buf_puts(out, "\n");
}

/** Renders one index page for every source folder, listing the units of that folder. */
static void gd_render_index_pages(const GdCtx *ctx, const GdVec *mods, GdTree *out) {
    size_t i = 0;
    while (i < mods->count) {
        const GdModDoc *first = gd_mod_at(mods, i);
        char rel[GD_PATH_CAP];
        gd_index_rel(first, rel, sizeof rel);
        GdBuf page = {.data = nullptr, .len = 0, .cap = 0};
        gd_buf_addf(&page, "%s\n", GD_GENERATED_MARKER);
        gd_link(&page, rel, "Home.md", "Up");
        gd_buf_addf(&page, "\n\n# %s%s%s\n\n", first->root, first->dir[0] != '\0' ? "/" : "",
                    first->dir);
        do {
            gd_render_entry(gd_mod_at(mods, i), rel, &page);
            i++;
        } while (i < mods->count && !gd_new_folder(mods, i));
        gd_emit(ctx, out, rel, &page);
        gd_buf_free(&page);
    }
}

void gd_docs_render(const GdCtx *ctx, const GdVec *mods, GdTree *out) {
    bool *uses = gd_uses_matrix(ctx, mods);
    for (size_t i = 0; i < mods->count; i++) {
        GdBuf page = {.data = nullptr, .len = 0, .cap = 0};
        gd_render_page(mods, i, uses, &page);
        gd_emit(ctx, out, gd_mod_at(mods, i)->doc_rel, &page);
        gd_buf_free(&page);
    }
    GdBuf hazards = {.data = nullptr, .len = 0, .cap = 0};
    gd_render_hazards(mods, &hazards);
    gd_emit(ctx, out, "PointerHazards.md", &hazards);
    gd_buf_free(&hazards);
    free(uses);
    gd_render_index_pages(ctx, mods, out);
}

/** Writes the link of one folder's index page after its list prefix. */
static void gd_render_folder_link(const GdModDoc *mod, const char *prefix, GdBuf *out) {
    char rel[GD_PATH_CAP];
    gd_index_rel(mod, rel, sizeof rel);
    gd_buf_addf(out, "%s[%s](%s)\n", prefix, mod->dir[0] != '\0' ? mod->dir : mod->root, rel);
}

/** How a generated list writes the name of a root and the link of a folder. */
typedef struct GdListStyle {
    const char *before_root;
    const char *after_root;
    const char *before_folder;
} GdListStyle;

/** Writes every root with the links of its folders and closes the generated block. */
static void gd_render_roots(const GdVec *mods, const GdListStyle *style, GdBuf *out) {
    for (size_t i = 0; i < mods->count; i++) {
        const GdModDoc *mod = gd_mod_at(mods, i);
        if (i == 0 || strcmp(gd_mod_at(mods, i - 1)->root, mod->root) != 0) {
            gd_buf_addf(out, "%s%s%s", style->before_root, mod->root, style->after_root);
        }
        if (gd_new_folder(mods, i)) {
            gd_render_folder_link(mod, style->before_folder, out);
        }
    }
    gd_buf_addf(out, "%s", GD_BLOCK_END);
}

void gd_render_home_block(const GdVec *mods, GdBuf *out) {
    static const GdListStyle style = {"\n### ", "\n\n", "- "};
    gd_buf_addf(out, "%s\n## Source Modules\n\n", GD_BLOCK_BEGIN);
    gd_buf_puts(
        out, "- [PointerHazards](PointerHazards.md): every `@hazard` tag in public contracts.\n");
    gd_render_roots(mods, &style, out);
}

void gd_render_sidebar_block(const GdVec *mods, GdBuf *out) {
    static const GdListStyle style = {"* ", "\n", "  * "};
    gd_buf_addf(out, "%s\n* [PointerHazards](PointerHazards.md)\n", GD_BLOCK_BEGIN);
    gd_render_roots(mods, &style, out);
}

bool gd_replace_block(const char *text, const char *replacement, GdBuf *out) {
    const char *begin = strstr(text, GD_BLOCK_BEGIN);
    const char *end = begin != nullptr ? strstr(begin, GD_BLOCK_END) : nullptr;
    if (end == nullptr) {
        return false;
    }
    gd_buf_add(out, text, (size_t)(begin - text));
    gd_buf_puts(out, replacement);
    gd_buf_puts(out, end + strlen(GD_BLOCK_END));
    return true;
}
