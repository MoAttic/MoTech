#include <stdlib.h>
#include <string.h>

#include "gd_fixture.h"

#define COMPLEX "clean.function-complexity"
#define DUPLICATE "clean.duplicate-code"

/* The two rules alone, with limits that small sources reach. */
#define DEBT_CFG                                                                                   \
    "root = .\nprofile = c23\nboundary_marker = m\nbaseline = base.txt\nclean_dirs = src\n"        \
    "checks = " COMPLEX " " DUPLICATE "\n"
#define SMALL_CFG DEBT_CFG "max_complexity = 3\nduplicate_min_tokens = 40\n"

/* One block with a loop, a branch and calls. The names of its variables are arguments. */
#define BLOCK(list, item, sum)                                                                     \
    "    int " sum " = 0;\n"                                                                       \
    "    for (int " item " = 0; " item " < " list "->count; " item "++) {\n"                       \
    "        if (is_live(" list ", " item ")) {\n"                                                 \
    "            " sum " += weigh(" list "->items[" item "], 7);\n"                                \
    "            mark(" list ", " item ");\n"                                                      \
    "        }\n"                                                                                  \
    "    }\n"                                                                                      \
    "    store(" list ", " sum ");\n"

#define FUNCTION(name, body) "void " name "(List *in) {\n" body "}\n"

/* Runs one or two sources against a baseline. */
static GdVec debt_run(const char *cfg, const char *one, const char *two, const char *base) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/a.c", one);
    if (two != nullptr) {
        fx_add(&tree, "src/b.c", two);
    }
    fx_add(&tree, "base.txt", base);
    GdVec found = fx_run(cfg, &tree);
    gd_tree_free(&tree);
    return found;
}

/* Counts the findings of a run that may hold only one rule. */
static int counted(const char *cfg, const char *one, const char *two, const char *rule) {
    GdVec found = debt_run(cfg, one, two, "");
    int count = fx_count(&found, rule);
    CHECK_EQ((int)found.count, count);
    gd_vec_free(&found);
    return count;
}

/* Counts every finding under a baseline. */
static int left(const char *one, const char *two, const char *base, const char *rule) {
    GdVec found = debt_run(SMALL_CFG, one, two, base);
    int count = fx_count(&found, rule);
    gd_vec_free(&found);
    return count;
}

static const char *const BRANCHES_3 =
    "int f(int a) {\n    if (a) {\n        a++;\n    }\n    return a ? 1 : 0;\n}\n";
static const char *const BRANCHES_5 =
    "int f(int a, int b) {\n    while (a && b) {\n        a--;\n    }\n"
    "    if (a) {\n        b++;\n    }\n    return b ? 1 : 0;\n}\n";

static void test_clean_code_passes_both_rules(void) {
    CHECK_EQ(counted(SMALL_CFG, FUNCTION("f", "    go(in);\n"), nullptr, COMPLEX), 0);
    CHECK_EQ(counted(SMALL_CFG, BRANCHES_3, nullptr, COMPLEX), 0);
}

static void test_the_config_sets_the_complexity_limit(void) {
    CHECK_EQ(counted(SMALL_CFG, BRANCHES_5, nullptr, COMPLEX), 1);
    CHECK_EQ(counted(DEBT_CFG "max_complexity = 5\nduplicate_min_tokens = 40\n", BRANCHES_5,
                     nullptr, COMPLEX),
             0);
    const char *choice =
        "int f(int a) {\n    switch (a) {\n    case 1:\n    case 2:\n"
        "    case 3:\n        return 1;\n    default:\n        return 0;\n    }\n}\n";
    CHECK_EQ(counted(SMALL_CFG, choice, nullptr, COMPLEX), 1);
}

/* The baseline holds the amount over the limit, so a function that is over it cannot grow. */
static void test_complexity_debt_only_shrinks(void) {
    CHECK_EQ(left(BRANCHES_5, nullptr, COMPLEX " src/a.c 2\n", COMPLEX), 0);
    CHECK_EQ(left(BRANCHES_5, nullptr, COMPLEX " src/a.c 1\n", COMPLEX), 1);
    CHECK_EQ(left(BRANCHES_5, nullptr, COMPLEX " src/a.c 3\n", "clean.baseline-stale"), 1);
    CHECK_EQ(left(BRANCHES_3, nullptr, COMPLEX " src/a.c 2\n", "clean.baseline-stale"), 1);
}

/* True when finding number index stands in the path and its message starts with the text. */
static bool said(const GdVec *found, size_t index, const char *path, const char *text) {
    if (index >= found->count) {
        return false;
    }
    const GdFinding *item = gd_vec_at(found, index);
    return strcmp(item->path, path) == 0 && gd_starts_with(item->message, text);
}

static void test_a_copied_block_is_found_in_both_files(void) {
    const char *one = FUNCTION("f", BLOCK("in", "i", "sum"));
    GdVec found = debt_run(SMALL_CFG, one, "\n" FUNCTION("g", BLOCK("in", "i", "sum")), "");
    CHECK_EQ(fx_count(&found, DUPLICATE), 2);
    CHECK(said(&found, 0, "src/a.c", "lines 2 to 9 repeat src/b.c:3 "));
    CHECK(said(&found, 1, "src/b.c", "lines 3 to 10 repeat src/a.c:2 "));
    gd_vec_free(&found);
}

static void test_a_copy_inside_one_file_is_found(void) {
    const char *both = FUNCTION("f", BLOCK("in", "i", "sum"))
        FUNCTION("g", "    start(in);\n" BLOCK("in", "i", "sum") "    stop(in);\n");
    CHECK_EQ(counted(SMALL_CFG, both, nullptr, DUPLICATE), 2);
    const char *twice =
        FUNCTION("f", "    {\n" BLOCK("in", "i", "sum") "    }\n    turn(in);\n    {\n" BLOCK(
                          "in", "i", "sum") "    }\n");
    CHECK_EQ(counted(DEBT_CFG "max_complexity = 5\nduplicate_min_tokens = 40\n", twice, nullptr,
                     DUPLICATE),
             2);
}

static void test_a_renamed_copy_is_found(void) {
    const char *one = FUNCTION("f", BLOCK("in", "i", "sum"));
    const char *renamed = FUNCTION("g", BLOCK("other", "k", "total"));
    CHECK_EQ(counted(SMALL_CFG, one, renamed, DUPLICATE), 2);
    const char *numbers = FUNCTION("g", "    int sum = 9;\n"
                                        "    for (int i = 4; i < in->count; i++) {\n"
                                        "        if (is_live(in, i)) {\n"
                                        "            sum += weigh(in->items[i], 8.5F);\n"
                                        "            mark(in, i); /* a note */\n"
                                        "        }\n"
                                        "    }\n"
                                        "    store(in, sum);\n");
    CHECK_EQ(counted(SMALL_CFG, one, numbers, DUPLICATE), 2);
}

/* The same shape with other calls, members, constants or swapped names is other code. */
static void test_like_code_is_no_copy(void) {
    const char *one = FUNCTION("f", BLOCK("in", "i", "sum"));
    const char *calls = FUNCTION("g", "    int sum = 0;\n"
                                      "    for (int i = 0; i < in->count; i++) {\n"
                                      "        if (is_dead(in, i)) {\n"
                                      "            sum += price(in->items[i], 7);\n"
                                      "            sell(in, i);\n"
                                      "        }\n"
                                      "    }\n"
                                      "    print(in, sum);\n");
    CHECK_EQ(counted(SMALL_CFG, one, calls, DUPLICATE), 0);
    const char *members = FUNCTION("g", "    int sum = 0;\n"
                                        "    for (int i = 0; i < in->size; i++) {\n"
                                        "        if (is_live(in, i)) {\n"
                                        "            sum += weigh(in->cells[i], 7);\n"
                                        "            mark(in, i);\n"
                                        "        }\n"
                                        "    }\n"
                                        "    store(in, sum);\n");
    CHECK_EQ(counted(SMALL_CFG, one, members, DUPLICATE), 0);
    const char *swapped = FUNCTION("g", "    int sum = 0;\n"
                                        "    for (int i = 0; i < in->count; i++) {\n"
                                        "        if (is_live(in, sum)) {\n"
                                        "            i += weigh(in->items[sum], 7);\n"
                                        "            mark(in, i);\n"
                                        "        }\n"
                                        "    }\n"
                                        "    store(in, i);\n");
    CHECK_EQ(counted(SMALL_CFG, one, swapped, DUPLICATE), 0);
}

static void test_a_short_block_is_no_copy(void) {
    const char *one = FUNCTION("f", BLOCK("in", "i", "sum"));
    const char *two = FUNCTION("g", BLOCK("in", "i", "sum"));
    CHECK_EQ(
        counted(DEBT_CFG "max_complexity = 3\nduplicate_min_tokens = 200\n", one, two, DUPLICATE),
        0);
}

/* A list of like calls, a file scope table, a prototype list and a test are no copies. */
static void test_tables_and_tests_are_no_copies(void) {
    char calls[2048] = "void f(void) {\n";
    char table[2048] = "static const int TABLE[] = {\n";
    char names[2048] = "";
    for (int i = 0; i < 40; i++) {
        test_append(calls, sizeof calls, "    add(\"name\", 4, base);\n");
        test_append(table, sizeof table, "    1, 2, 3, 4, 5,\n");
        test_append(names, sizeof names, "int call(int a, int b);\n");
    }
    test_append(calls, sizeof calls, "}\n");
    test_append(table, sizeof table, "};\n");
    CHECK_EQ(counted(SMALL_CFG, calls, calls, DUPLICATE), 0);
    CHECK_EQ(counted(SMALL_CFG, table, table, DUPLICATE), 0);
    CHECK_EQ(counted(SMALL_CFG, names, names, DUPLICATE), 0);
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/a.c", FUNCTION("f", BLOCK("in", "i", "sum")));
    fx_add(&tree, "src/tests/test_a.c", FUNCTION("f", BLOCK("in", "i", "sum")));
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(SMALL_CFG, &tree);
    CHECK_EQ((int)found.count, 0);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

/* The baseline text of the run holds it, and a longer copy or a removed one does not. */
static void test_duplicate_debt_only_shrinks(void) {
    const char *one = FUNCTION("f", BLOCK("in", "i", "sum"));
    const char *two = FUNCTION("g", BLOCK("in", "i", "sum"));
    const char *longer = FUNCTION("f", BLOCK("in", "i", "sum") "    finish(in);\n");
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/a.c", one);
    fx_add(&tree, "src/b.c", two);
    GdVec problems = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    CHECK(gd_config_parse(&cfg, "test.cfg", SMALL_CFG, &problems));
    GdCtx ctx = {.tree = &tree, .cfg = &cfg};
    GdBuf base = {.data = nullptr, .len = 0, .cap = 0};
    gd_baseline_text(&ctx, &base);
    CHECK_STR(base.data, DUPLICATE " src/a.c 62\n" DUPLICATE " src/b.c 62\n");
    CHECK_EQ(left(one, two, base.data, DUPLICATE), 0);
    CHECK_EQ(left(one, two, base.data, "clean.baseline-stale"), 0);
    CHECK_EQ(left(longer, FUNCTION("g", BLOCK("in", "i", "sum") "    finish(in);\n"), base.data,
                  DUPLICATE),
             2);
    CHECK_EQ(left(one, nullptr, base.data, "clean.baseline-stale"), 2);
    gd_buf_free(&base);
    gd_config_free(&cfg);
    gd_vec_free(&problems);
    gd_tree_free(&tree);
}

static void test_a_rule_without_its_limit_is_refused(void) {
    static const char *const bad[] = {
        "duplicate_min_tokens = 40\n",
        "max_complexity = 3\n",
        "max_complexity = 0\nduplicate_min_tokens = 40\n",
        "max_complexity = many\nduplicate_min_tokens = 40\n",
        "max_complexity = 3\nduplicate_min_tokens = 19\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char cfg[1024] = DEBT_CFG;
        test_append(cfg, sizeof cfg, bad[i]);
        GdVec found = debt_run(cfg, BRANCHES_5, nullptr, "");
        CHECK_EQ((int)found.count, 1);
        CHECK_EQ(fx_count(&found, "config.invalid"), 1);
        gd_vec_free(&found);
    }
}

int main(void) {
    test_begin();
    test_clean_code_passes_both_rules();
    test_the_config_sets_the_complexity_limit();
    test_complexity_debt_only_shrinks();
    test_a_copied_block_is_found_in_both_files();
    test_a_copy_inside_one_file_is_found();
    test_a_renamed_copy_is_found();
    test_like_code_is_no_copy();
    test_a_short_block_is_no_copy();
    test_tables_and_tests_are_no_copies();
    test_duplicate_debt_only_shrinks();
    test_a_rule_without_its_limit_is_refused();
    return test_finish();
}
