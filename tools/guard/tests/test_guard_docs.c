#include <stdlib.h>
#include <string.h>

#include "gd_docs.h"
#include "gd_fixture.h"

/* A small project config with generated docs. */
#define DOC_CFG                                                                                    \
    "root = .\nprofile = c23\nboundary_marker = m\nbaseline = base.txt\nclean_dirs = src\n"        \
    "header_dirs = include/motech\nsource_dirs = src\nsymbol_prefix = motech_\n"                   \
    "guard_prefix = MOTECH_\ndocs_dir = docs\ninclude_root = include\nbanned_calls = strcpy\n"

static const char *const HEADER =
    "#ifndef MOTECH_A_H\n#define MOTECH_A_H\n\n/**\n * @module A tiny module for tests.\n */\n\n"
    "/**\n * Adds numbers.\n * @behavior Returns the sum of both values.\n"
    " * @hazard The caller owns nothing.\n */\nint motech_add(int a, int b);\n\n"
    "/**\n * A callback type.\n * @behavior Is called with the value.\n */\n"
    "typedef void (*MoTechCb)(int value);\n\n#endif\n";

static const char *const MARKED_INDEX =
    "# Home\n\n<!-- motech:modules:begin -->\nold\n<!-- motech:modules:end -->\n";

static GdTree project(const char *header) {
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

/* Returns a project whose docs folder already matches what the guard generates. */
static GdTree generated(const char *header) {
    GdTree base = project(header);
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    CHECK(gd_config_parse(&cfg, "t.cfg", DOC_CFG, &found));
    gd_tree_sort(&base);
    GdCtx ctx = {.tree = &base, .cfg = &cfg};
    GdTree expected = gd_tree_make();
    gd_docs_expected(&ctx, &expected, &found);
    CHECK_EQ((int)found.count, 0);
    GdTree out = gd_tree_make();
    for (size_t i = 0; i < base.files.count; i++) {
        const GdFile *file = gd_tree_at(&base, i);
        if (gd_tree_find(&expected, file->path) == nullptr) {
            gd_tree_add(&out, file->path, file->text, file->len);
        }
    }
    for (size_t i = 0; i < expected.files.count; i++) {
        const GdFile *file = gd_tree_at(&expected, i);
        gd_tree_add(&out, file->path, file->text, file->len);
    }
    gd_tree_free(&expected);
    gd_tree_free(&base);
    gd_config_free(&cfg);
    gd_vec_free(&found);
    return out;
}

static int count_rule(GdTree *tree, const char *rule) {
    GdVec found = fx_run(DOC_CFG, tree);
    int count = fx_count(&found, rule);
    gd_vec_free(&found);
    return count;
}

static int count_docs(GdTree *tree) {
    GdVec found = fx_run(DOC_CFG, tree);
    int count = fx_count_prefix(&found, "docs.");
    gd_vec_free(&found);
    return count;
}

static void test_generated_pages_match(void) {
    GdTree tree = generated(HEADER);
    CHECK_EQ(count_docs(&tree), 0);
    const GdFile *page = gd_tree_find(&tree, "docs/src/core/a.md");
    CHECK(page != nullptr);
    if (page == nullptr) {
        gd_tree_free(&tree);
        return;
    }
    CHECK(strstr(page->text, "- `motech_add`: Returns the sum of both values.") != nullptr);
    CHECK(strstr(page->text, "## Types") != nullptr && strstr(page->text, "`MoTechCb`") != nullptr);
    CHECK(strstr(page->text, "[Up](../../Home.md)") != nullptr);
    CHECK(strstr(page->text, "- Uses: none\n- Used By:\n  - [b](b.md)\n") != nullptr);
    const GdFile *hazards = gd_tree_find(&tree, "docs/PointerHazards.md");
    CHECK(hazards != nullptr && strstr(hazards->text, "The caller owns nothing.") != nullptr);
    const GdFile *home = gd_tree_find(&tree, "docs/Home.md");
    CHECK(home != nullptr &&
          strstr(home->text, "[a](src/core/a.md): core, 1 functions, 1 types") != nullptr);
    gd_tree_free(&tree);
}

static void test_parity_failures(void) {
    GdTree tree = generated(HEADER);
    fx_add(&tree, "docs/src/core/ghost.md", "ghost\n");
    CHECK_EQ(count_rule(&tree, "docs.stale-generated"), 1);
    gd_tree_free(&tree);
    tree = generated(HEADER);
    for (size_t i = 0; i < tree.files.count; i++) {
        GdFile *file = gd_vec_at(&tree.files, i);
        if (strcmp(file->path, "docs/src/core/a.md") == 0) {
            file->text[0] = 'X';
        }
    }
    CHECK_EQ(count_rule(&tree, "docs.stale-generated"), 1);
    gd_tree_free(&tree);
    tree = project(HEADER);
    CHECK(count_rule(&tree, "docs.missing-generated") >= 2);
    gd_tree_free(&tree);
    tree = project(HEADER);
    fx_add(&tree, "docs/Modules/x.md", "legacy\n");
    CHECK_EQ(count_rule(&tree, "docs.legacy-modules-dir"), 1);
    gd_tree_free(&tree);
}

static void test_page_rules(void) {
    GdTree tree = generated(HEADER);
    fx_add(&tree, "docs/Extra.md", "a \xC2\xB7 b\n");
    CHECK_EQ(count_rule(&tree, "docs.no-middle-dot"), 1);
    fx_add(&tree, "docs/bad_name.md", "x\n");
    CHECK_EQ(count_rule(&tree, "docs.filename-pascal"), 1);
    fx_add(&tree, "docs/Links.md",
           "[x](Missing) [y](Extra) [z](https://example.com/a) [i](gone.png)\n");
    CHECK_EQ(count_rule(&tree, "docs.dead-link"), 2);
    fx_add(&tree, "docs/Rules.md", "You must add a line on this page first.\n");
    CHECK_EQ(count_rule(&tree, "docs.meta-authority"), 1);
    char *long_page = gd_xalloc(16384);
    long_page[0] = '\0';
    for (int i = 0; i < 151; i++) {
        test_append(long_page, 16384, "line\n");
    }
    fx_add(&tree, "docs/Long.md", long_page);
    CHECK_EQ(count_rule(&tree, "docs.line-bound"), 1);
    for (int i = 0; i < 900; i++) {
        test_append(long_page, 16384, "more text here\n");
    }
    fx_add(&tree, "docs/Heavy.md", long_page);
    CHECK_EQ(count_rule(&tree, "docs.byte-bound"), 1);
    free(long_page);
    gd_tree_free(&tree);
}

/* Badges, brackets inside a label and targets too long to hold are all checked. */
static void test_link_edges(void) {
    GdTree tree = generated(HEADER);
    fx_add(&tree, "docs/Nested.md",
           "[![b](https://example.com/b.svg)](Missing)\n[`a[0]` item](Gone)\n[ [x](Lost)\n");
    CHECK_EQ(count_rule(&tree, "docs.dead-link"), 3);
    gd_tree_free(&tree);
    tree = generated(HEADER);
    /* The first 511 bytes of this target name the home page. */
    char page[600] = "[long](";
    for (int i = 0; i < 506; i++) {
        test_append(page, sizeof page, "x");
    }
    test_append(page, sizeof page, "/Home/Missing)\n");
    fx_add(&tree, "docs/Deep.md", page);
    CHECK_EQ(count_rule(&tree, "docs.dead-link"), 1);
    gd_tree_free(&tree);
}

static void test_docblock_coverage(void) {
    GdTree tree = generated(HEADER);
    CHECK_EQ(count_rule(&tree, "docs.missing-behavior-tag"), 0);
    gd_tree_free(&tree);
    const char *no_tag =
        "#ifndef MOTECH_A_H\n#define MOTECH_A_H\n/**\n * @module M tiny one.\n */\n"
        "/**\n * Adds numbers.\n */\nint motech_add(int a, int b);\n#endif\n";
    tree = project(no_tag);
    CHECK_EQ(count_rule(&tree, "docs.missing-behavior-tag"), 1);
    gd_tree_free(&tree);
    const char *bare = "#ifndef MOTECH_A_H\n#define MOTECH_A_H\n/**\n * @module M tiny one.\n */\n"
                       "int motech_add(int a, int b);\n#endif\n";
    tree = project(bare);
    CHECK_EQ(count_rule(&tree, "docs.undocumented-symbol"), 1);
    gd_tree_free(&tree);
    tree = project("#ifndef MOTECH_A_H\n#define MOTECH_A_H\n#endif\n");
    CHECK_EQ(count_rule(&tree, "docs.missing-module-tag"), 1);
    gd_tree_free(&tree);
}

int main(void) {
    test_begin();
    test_generated_pages_match();
    test_parity_failures();
    test_page_rules();
    test_docblock_coverage();
    test_link_edges();
    return test_finish();
}
