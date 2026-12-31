#ifndef GD_DOCS_FIXTURE_H
#define GD_DOCS_FIXTURE_H

#include "gd_docs.h"
#include "gd_fixture.h"

/* A small project config with generated docs. */
#define DOC_CFG                                                                                    \
    FX_CHECKS FX_LIMITS                                                                            \
        "root = .\nprofile = c23\nboundary_marker = m\nbaseline = base.txt\nclean_dirs = src\n"    \
        "header_dirs = include/motech\nsource_dirs = src\nsymbol_prefix = motech_\n"               \
        "guard_prefix = MOTECH_\ndocs_dir = docs\ninclude_root = include\nbanned_calls = strcpy\n"

static const char *const HEADER =
    "#ifndef MOTECH_A_H\n#define MOTECH_A_H\n\n/**\n * @module A tiny module for tests.\n */\n\n"
    "/**\n * Adds numbers.\n * @behavior Returns the sum of both values.\n"
    " * @hazard The caller owns nothing.\n */\nint motech_add(int a, int b);\n\n"
    "/**\n * A callback type.\n * @behavior Is called with the value.\n */\n"
    "typedef void (*MoTechCb)(int value);\n\n#endif\n";

static const char *const MARKED_INDEX =
    "# Home\n\n<!-- motech:modules:begin -->\nold\n<!-- motech:modules:end -->\n";

/* A project of one header and two sources without generated docs. */
static inline GdTree project(const char *header) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "include/motech/a.h", header);
    fx_add(&tree, "src/core/a.c",
           "#include \"motech/a.h\"\n\n/**\n * @module Source side.\n */\n"
           "int motech_add(int a, int b) {\n    return a + b;\n}\n");
    fx_add(&tree, "src/core/b.c", "#include \"motech/a.h\"\n\n/**\n * @module A user.\n */\n");
    fx_add(&tree, "docs/Home.md", MARKED_INDEX);
    fx_add(&tree, "docs/_Sidebar.md", MARKED_INDEX);
    fx_add(&tree, "base.txt", "");
    return tree;
}

/* Runs the guard over a project and counts the findings of one rule. */
static inline int count_rule(GdTree *tree, const char *rule) {
    GdVec found = fx_run(DOC_CFG, tree);
    int count = fx_count(&found, rule);
    gd_vec_free(&found);
    return count;
}

#endif
