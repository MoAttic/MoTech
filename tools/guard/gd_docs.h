#ifndef GD_DOCS_H
#define GD_DOCS_H

#include "gd_base.h"
#include "gd_checks.h"

/** The folder under the docs folder that holds the generated index pages. */
#define GD_INDEX_DIR "Index"

/** What kind of declaration a docblock documents. */
typedef enum GdSymKind { GD_SYM_FUNCTION, GD_SYM_TYPE, GD_SYM_ENUM, GD_SYM_TYPEDEF } GdSymKind;

/** The five canonical kinds of an authenticity tag, then the mark of any other word. */
typedef enum GdAuthKind {
    GD_AUTH_PORT_BUG,
    GD_AUTH_HARDWARE_ARTIFACT,
    GD_AUTH_ORIGINAL_BUG,
    GD_AUTH_ORIGINAL_QUIRK,
    GD_AUTH_ORIGINAL_TIMING,
    GD_AUTH_UNKNOWN
} GdAuthKind;

/** One authenticity tag of a docblock, kept as written so that a check can refuse it. */
typedef struct GdAuthTag {
    int line;
    bool shaped;
    GdAuthKind kind;
    char word[GD_NAME_CAP];
    GdBuf reason;
} GdAuthTag;

/** One documented symbol with the text of each of its docblock sections. */
typedef struct GdDocSym {
    char name[GD_NAME_CAP];
    GdSymKind kind;
    GdBuf summary;
    GdBuf behavior;
    GdBuf invariant;
    GdBuf hazard;
    GdVec auth;
    int line;
} GdDocSym;

/** One valid authenticity tag of a named symbol, as a generated page lists it. */
typedef struct GdAuthMark {
    char name[GD_NAME_CAP];
    GdAuthKind kind;
    GdBuf reason;
} GdAuthMark;

/** One documented unit: a source file, its paired header or a header alone. */
typedef struct GdModDoc {
    char stem[GD_NAME_CAP];
    char root[GD_NAME_CAP];
    char dir[GD_NAME_CAP];
    char doc_rel[GD_PATH_CAP];
    char module[GD_NAME_CAP];
    char header[GD_PATH_CAP];
    char source[GD_PATH_CAP];
    GdBuf desc;
    GdVec syms;
    GdVec marks;
    GdVec includes;
} GdModDoc;

/** Reads the module description and every documented symbol of one file. */
void gd_parse_docblocks(const GdFile *file, GdBuf *module_desc, GdVec *syms);

/** Appends every authenticity tag of every docblock of one file to a list of GdAuthTag. */
void gd_parse_authenticity(const GdFile *file, GdVec *tags);

/** True when a tag has its shape, a canonical kind and a reason. */
bool gd_auth_valid(const GdAuthTag *tag);

/** Returns the class name that a canonical kind stands for. */
const char *gd_auth_label(GdAuthKind kind);

/** Frees the reasons of a list of GdAuthTag and the list itself. */
void gd_auth_free(GdVec *tags);

/** Returns a copy of the text with comments and the inside of literals blanked, offsets kept. */
char *gd_code_mask(const char *text, size_t len);

/**
 * Blanks in out every attribute with brackets or parentheses that the mask shows, along with the
 * white space before it, so that a declaration reads as if it had none. Offsets are kept.
 */
void gd_blank_attributes(char *out, const char *mask, size_t len);

/** Frees the buffers of one documented symbol. */
void gd_docsym_free(GdDocSym *sym);

/** Finds every documented unit of the tree, sorted by root, folder and name. */
GdVec gd_discover_modules(const GdCtx *ctx);

/** Frees every unit of a module list. */
void gd_modules_free(GdVec *mods);

/** Renders every generated page and index block of the modules into the tree. */
void gd_docs_render(const GdCtx *ctx, const GdVec *mods, GdTree *out);

/** Renders the module index block of the home page. */
void gd_render_home_block(const GdVec *mods, GdBuf *out);

/** Renders the module index block of the sidebar. */
void gd_render_sidebar_block(const GdVec *mods, GdBuf *out);

/** True when a path is a page of a mirror folder or of the index folder under the docs folder. */
bool gd_docs_is_owned(const GdCtx *ctx, const char *path);

/** Rewrites every generated page on disk and removes leftovers, returning pages written or minus
 * one. */
int gd_generate_docs(const GdCtx *ctx, const char *root);

/** Replaces the text between two markers, returning false when a marker is missing. */
bool gd_replace_block(const char *text, const char *replacement, GdBuf *out);

#endif
