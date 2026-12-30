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

/** Rule id of an authenticity tag without its shape, a canonical kind and a reason. */
static const char *const RULE_AUTHENTICITY = "docs.authenticity-tag";

/** The words a tag may name, as a finding lists them. */
static const char *const AUTH_WORDS =
    "port_bug, hardware_artifact, original_bug, original_quirk, original_timing";

/** Where the scan of a header stands: its open brackets and the statement being read. */
typedef struct GdScope {
    int braces;
    int parens;
    size_t start;
    bool assigned;
} GdScope;

/** Reads the public function name declared at pos, or returns an empty span. */
static GdSpan gd_declared_name(GdSpan code, size_t pos, const char *prefix) {
    size_t plen = strlen(prefix);
    GdSpan none = {.ptr = code.ptr, .len = 0};
    bool inside_word = pos + plen <= code.len && pos > 0 && gd_is_word(code.ptr[pos - 1]);
    if (pos + plen > code.len || inside_word || memcmp(code.ptr + pos, prefix, plen) != 0) {
        return none;
    }
    size_t end = pos + plen;
    while (end < code.len && gd_is_word(code.ptr[end])) {
        end++;
    }
    size_t at = end;
    while (at < code.len && gd_is_space(code.ptr[at])) {
        at++;
    }
    if (at >= code.len || code.ptr[at] != '(') {
        return none;
    }
    return (GdSpan){.ptr = code.ptr + pos, .len = end - pos};
}

/** True when the words before a brace open a linkage block or a namespace, both at file scope. */
static bool gd_opens_scope(GdSpan head) {
    head = gd_span_trim(head);
    bool linkage = gd_span_starts(head, "extern") && head.ptr[head.len - 1] == '"';
    return linkage || gd_find_word(head, "namespace") < head.len;
}

/** Counts the brace at pos, where a linkage block or a namespace adds no depth. */
static void gd_scope_brace(GdScope *scope, const char *code, size_t pos) {
    if (code[pos] == '{') {
        GdSpan head = {.ptr = code + scope->start, .len = pos - scope->start};
        scope->braces += scope->braces == 0 && gd_opens_scope(head) ? 0 : 1;
    } else if (code[pos] == '}' && scope->braces > 0) {
        scope->braces--;
    }
}

/** Moves the scan over the character at pos. */
static void gd_scope_step(GdScope *scope, const char *code, size_t pos) {
    char ch = code[pos];
    if (ch == '(') {
        scope->parens++;
    } else if (ch == ')' && scope->parens > 0) {
        scope->parens--;
    }
    if (scope->parens > 0) {
        return;
    }
    scope->assigned = scope->assigned || ch == '=';
    gd_scope_brace(scope, code, pos);
    if (ch == '{' || ch == '}' || ch == ';') {
        scope->start = pos + 1;
        scope->assigned = false;
    }
}

/** True when a name at pos would be declared by a statement at file scope. */
static bool gd_declares_at(const GdScope *scope, const char *code, size_t pos) {
    if (scope->braces > 0 || scope->parens > 0 || scope->assigned) {
        return false;
    }
    GdSpan head = {.ptr = code + scope->start, .len = pos - scope->start};
    return !gd_span_starts(gd_span_trim(head), "typedef");
}

/** Returns the header text with everything that declares no function blanked. */
static char *gd_declaration_view(const GdFile *file) {
    char *code = gd_code_mask(file->text, file->len);
    gd_blank_preprocessor(code, file->len);
    gd_blank_attributes(code, code, file->len);
    return code;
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

/** True when the directive word opens a conditional block. */
static bool gd_opens_conditional(GdSpan word) {
    return gd_span_is(word, "if") || gd_span_is(word, "ifdef") || gd_span_is(word, "ifndef");
}

/** True when the directive word starts the next branch of a conditional block. */
static bool gd_next_branch(GdSpan word) {
    bool branch =
        gd_span_is(word, "else") || gd_span_is(word, "elif") || gd_span_is(word, "elifdef");
    return branch || gd_span_is(word, "elifndef");
}

/** Takes the scan back to where its conditional block began, so only one branch counts. */
static void gd_scope_rewind(GdScope *scope, const GdScope *saved, const char *code,
                            size_t saved_pos, size_t pos) {
    GdSpan head = {.ptr = code + saved->start, .len = saved_pos - saved->start};
    *scope = *saved;
    /* A statement begun before the block goes on. Else the branch begins a new one. */
    scope->start = gd_span_trim(head).len > 0 ? saved->start : pos;
}

/** Where a conditional block began. */
typedef struct GdBranch {
    GdScope scope;
    size_t pos;
} GdBranch;

/** Follows the conditional directive of the line that begins at pos, if it holds one. */
static void gd_scope_directive(GdScope *scope, GdVec *open, const char *code, GdSpan line,
                               size_t pos) {
    GdSpan word;
    GdSpan rest;
    if (!gd_directive(line, &word, &rest)) {
        return;
    }
    if (gd_opens_conditional(word)) {
        *(GdBranch *)gd_vec_push(open) = (GdBranch){.scope = *scope, .pos = pos};
    } else if (open->count > 0 && gd_next_branch(word)) {
        const GdBranch *top = gd_vec_at(open, open->count - 1);
        gd_scope_rewind(scope, &top->scope, code, top->pos, pos);
    } else if (open->count > 0 && gd_span_is(word, "endif")) {
        open->count--;
    }
}

/** Checks that every exported function prototype of a header has a docblock. */
static void gd_check_prototypes(const GdFile *file, const GdVec *syms, const char *prefix,
                                GdVec *out) {
    char *code = gd_declaration_view(file);
    GdSpan text = {.ptr = code, .len = file->len};
    GdScope scope = {.braces = 0, .parens = 0, .start = 0, .assigned = false};
    int line = 1;
    char *directives = gd_code_mask(file->text, file->len);
    GdVec open = gd_vec_make(sizeof(GdBranch));
    size_t next_line = 0;
    for (size_t i = 0; i < file->len; i++) {
        GdSpan text_line;
        if (i == next_line && gd_next_line(directives, file->len, &next_line, &text_line)) {
            gd_scope_directive(&scope, &open, code, text_line, i);
        }
        GdSpan name = gd_declared_name(text, i, prefix);
        if (name.len > 0 && gd_declares_at(&scope, code, i) && !gd_has_symbol(syms, name)) {
            gd_report(out, (GdSite){.rule = RULE_UNDOC, .path = file->path, .line = line},
                      "Public function \"%.*s\" lacks a docblock with @behavior", (int)name.len,
                      name.ptr);
        }
        gd_scope_step(&scope, code, i);
        line += file->text[i] == '\n' ? 1 : 0;
    }
    gd_vec_free(&open);
    free(directives);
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

/** Reports the first thing that is wrong with an authenticity tag, if anything is. */
static void gd_check_auth_tag(const GdFile *file, const GdAuthTag *tag, GdVec *out) {
    GdSite site = {.rule = RULE_AUTHENTICITY, .path = file->path, .line = tag->line};
    if (!tag->shaped) {
        gd_report(out, site, "Write the tag as \"@authenticity <kind>: <plain reason>\"");
    } else if (tag->kind == GD_AUTH_UNKNOWN) {
        gd_report(out, site, "Unknown authenticity kind \"%s\", use one of %s", tag->word,
                  AUTH_WORDS);
    } else if (tag->reason.len == 0) {
        gd_report(out, site, "Authenticity kind \"%s\" has an empty reason", tag->word);
    }
}

/** Checks the authenticity tags of one code file, those of private symbols included. */
static void gd_check_auth_file(const GdFile *file, GdVec *out) {
    GdVec tags = gd_vec_make(sizeof(GdAuthTag));
    gd_parse_authenticity(file, &tags);
    for (size_t i = 0; i < tags.count; i++) {
        gd_check_auth_tag(file, gd_vec_at(&tags, i), out);
    }
    gd_auth_free(&tags);
}

/** True when a path is a code file of a header, source or clean code folder. */
static bool gd_holds_tags(const GdConfig *cfg, const char *path) {
    bool code = gd_is_header(path) || gd_is_source_ext(path, true);
    bool listed = gd_path_under(path, gd_cfg_list(cfg, GD_KEY_HEADER_DIRS)) ||
                  gd_path_under(path, gd_cfg_list(cfg, GD_KEY_SOURCE_DIRS)) ||
                  gd_path_under(path, gd_cfg_list(cfg, GD_KEY_CLEAN_DIRS));
    return code && listed;
}

void gd_check_docblocks(const GdCtx *ctx, GdVec *out) {
    const GdVec *dirs = gd_cfg_list(ctx->cfg, GD_KEY_HEADER_DIRS);
    const char *prefix = gd_cfg_one(ctx->cfg, GD_KEY_SYMBOL_PREFIX);
    for (size_t i = 0; i < ctx->tree->files.count; i++) {
        const GdFile *file = gd_tree_at(ctx->tree, i);
        if (gd_path_under(file->path, dirs) && gd_is_header(file->path)) {
            gd_check_header_docs(file, prefix, out);
        }
        if (gd_holds_tags(ctx->cfg, file->path)) {
            gd_check_auth_file(file, out);
        }
    }
}
