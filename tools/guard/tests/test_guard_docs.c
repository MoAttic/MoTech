#include <stdlib.h>
#include <string.h>

#include "gd_docs_fixture.h"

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
    CHECK(home != nullptr && strstr(home->text, "- [core](Index/SrcCore.md)\n") != nullptr);
    CHECK(home != nullptr && strstr(home->text, "src/core/a.md") == nullptr);
    const GdFile *sidebar = gd_tree_find(&tree, "docs/_Sidebar.md");
    CHECK(sidebar != nullptr && strstr(sidebar->text, "  * [core](Index/SrcCore.md)\n") != nullptr);
    const GdFile *index = gd_tree_find(&tree, "docs/Index/SrcCore.md");
    CHECK(index != nullptr && strstr(index->text, "[Up](../Home.md)\n\n# src/core\n") != nullptr);
    CHECK(index != nullptr &&
          strstr(index->text, "[a](../src/core/a.md): core, 1 functions, 1 types\n") != nullptr);
    /* A unit without a public symbol shows its module alone. */
    CHECK(index != nullptr && strstr(index->text, "[b](../src/core/b.md): core\n") != nullptr);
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
    tree = generated(HEADER);
    fx_add(&tree, "docs/Index/SrcGone.md", "gone\n");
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

/* Counts the authenticity findings of one docblock body above a private source function. */
static int auth_findings(const char *body) {
    char code[512] = "/**\n";
    test_append(code, sizeof code, body);
    test_append(code, sizeof code, " */\nstatic int f(void) {\n    return 0;\n}\n");
    GdTree tree = project(HEADER);
    fx_add(&tree, "src/core/c.c", code);
    int count = count_rule(&tree, "docs.authenticity-tag");
    gd_tree_free(&tree);
    return count;
}

static void test_authenticity_kinds(void) {
    const char *const good[] = {" * @authenticity port_bug: Bots walk into walls.\n",
                                " * @authenticity hardware_artifact: Far objects pop in late.\n",
                                " * @authenticity original_bug: A hit makes no sound.\n",
                                " * @authenticity original_quirk: The stick starts slow.\n",
                                " * @authenticity original_timing: The blink speeds up.\n",
                                " * @authenticity original_timing:\n * The blink speeds up.\n"};
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        CHECK_EQ(auth_findings(good[i]), 0);
    }
}

static void test_authenticity_refused(void) {
    const char *const bad[] = {" * @authenticity cadence: It blinks.\n",
                               " * @authenticity Port_Bug: It blinks.\n",
                               " * @authenticity : It blinks.\n",
                               " * @authenticity\n",
                               " * @authenticity original_bug\n",
                               " * @authenticity original_bug It blinks.\n",
                               " * @authenticityoriginal_bug: It blinks.\n",
                               " * @authenticity original_bug:\n",
                               " * @authenticity original_bug:   \n *\n * Later prose.\n",
                               " * @authenticity original_bug:\n * @behavior Does it.\n"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(auth_findings(bad[i]), 1);
    }
    CHECK_EQ(auth_findings(" * @authenticity nope: x\n * @authenticity port_bug:\n"), 2);
}

/* A literal and a plain comment hold no tag, and a finding names the line of its tag. */
static void test_authenticity_places(void) {
    GdTree tree = project(HEADER);
    fx_add(&tree, "src/core/c.c",
           "static const char *s = \"/** @authenticity nope: x */\";\n"
           "/* @authenticity nope: a plain comment is no docblock */\n\n"
           "/** @module M one.\n * @authenticity nope: x\n */\n");
    GdVec found = fx_run(DOC_CFG, &tree);
    CHECK_EQ(fx_count(&found, "docs.authenticity-tag"), 1);
    for (size_t i = 0; i < found.count; i++) {
        const GdFinding *item = gd_vec_at(&found, i);
        if (strcmp(item->rule, "docs.authenticity-tag") == 0) {
            CHECK_STR(item->path, "src/core/c.c");
            CHECK_EQ(item->line, 5);
        }
    }
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

/* A header tag with a wrapped reason and a tag beside a private source function both render. */
static void test_authenticity_rendered(void) {
    const char *header =
        "#ifndef MOTECH_A_H\n#define MOTECH_A_H\n/**\n * @module A tiny module.\n */\n"
        "/**\n * Adds.\n * @behavior Returns the sum.\n"
        " * @authenticity original_quirk: Large sums\n * wrap around.\n *\n * More prose.\n */\n"
        "int motech_add(int a, int b);\n#endif\n";
    GdTree tree = project(header);
    fx_add(&tree, "src/core/c.c",
           "/** @module C. */\n\n/**\n * @authenticity original_timing: The blink speeds up.\n */\n"
           "static void blink(void) {\n}\n");
    GdTree out = gd_tree_make();
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    CHECK(gd_config_parse(&cfg, "t.cfg", DOC_CFG, &found));
    gd_tree_sort(&tree);
    GdCtx ctx = {.tree = &tree, .cfg = &cfg};
    gd_docs_expected(&ctx, &out, &found);
    const GdFile *page = gd_tree_find(&out, "docs/src/core/a.md");
    CHECK(page != nullptr &&
          strstr(page->text, "## Authenticity\n\n- `motech_add`: Original Gameplay Quirk. "
                             "Large sums wrap around.\n\n---") != nullptr);
    CHECK(page != nullptr && strstr(page->text, "More prose") == nullptr);
    const GdFile *private_page = gd_tree_find(&out, "docs/src/core/c.md");
    CHECK(private_page != nullptr &&
          strstr(private_page->text,
                 "- `blink`: Original Timing Assumption. The blink speeds up.\n") != nullptr);
    const GdFile *plain_page = gd_tree_find(&out, "docs/src/core/b.md");
    CHECK(plain_page != nullptr && strstr(plain_page->text, "## Authenticity") == nullptr);
    gd_tree_free(&out);
    gd_tree_free(&tree);
    gd_config_free(&cfg);
    gd_vec_free(&found);
}

int main(void) {
    test_begin();
    test_generated_pages_match();
    test_parity_failures();
    test_page_rules();
    test_docblock_coverage();
    test_link_edges();
    test_authenticity_kinds();
    test_authenticity_refused();
    test_authenticity_places();
    test_authenticity_rendered();
    return test_finish();
}
