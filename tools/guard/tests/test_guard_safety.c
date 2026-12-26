#include <stdlib.h>
#include <string.h>

#include "gd_fixture.h"
#include "gd_tidy.h"

#define ALLOC "safety.unchecked-allocation"

/* Counts the allocation findings of the statements inside one function. */
static int unchecked(const char *body) {
    char code[1024] = "int f(struct S *s, char **out) {\n";
    test_append(code, sizeof code, body);
    test_append(code, sizeof code, "\n}\n");
    return fx_rule_in("src/a.c", code, ALLOC);
}

static void test_memory_used_blind(void) {
    CHECK_EQ(unchecked("char *p = malloc(4);\np[0] = 0;"), 1);
    CHECK_EQ(unchecked("char *p = (char *)malloc(4);\nmemcpy(p, \"abc\", 4);"), 1);
    CHECK_EQ(unchecked("struct S *p = calloc(1, sizeof *p);\np->a = 1;"), 1);
    CHECK_EQ(unchecked("*out = strdup(\"x\");\n(*out)[0] = 0;"), 1);
    CHECK_EQ(unchecked("s->rows = realloc(s->rows, 8);\nreturn 1;"), 1);
    CHECK_EQ(unchecked("char *p = strndup(\"x\", 1);\nif (*p == 'x') {\n}"), 1);
    CHECK_EQ(unchecked("char *p = malloc(4);\nif (s && p[0]) {\n}"), 1);
    CHECK_EQ(unchecked("char *p = malloc(4);\ns->text = p;\ns->text[0] = 0;"), 1);
    CHECK_EQ(unchecked("fill(malloc(4));"), 1);
    CHECK_EQ(unchecked("char *a = malloc(4);\nchar *b = malloc(4);\nif (!a) {\n    return 1;\n}\n"
                       "b[0] = a[0];"),
             1);
}

static void test_memory_that_is_tested(void) {
    CHECK_EQ(unchecked("char *p = malloc(4);\nif (!p) {\n    return 1;\n}\np[0] = 0;"), 0);
    CHECK_EQ(unchecked("char *p = malloc(4);\nif (p == nullptr) {\n    return 1;\n}\np[0] = 0;"),
             0);
    CHECK_EQ(unchecked("char *p = malloc(4);\nif (p) {\n    p[0] = 0;\n}"), 0);
    CHECK_EQ(unchecked("char *p = malloc(4);\nCHECK(p);\np[0] = 0;"), 0);
    CHECK_EQ(unchecked("s->a = malloc(1);\ns->b = malloc(1);\nif (!s->a || !s->b) {\n}"), 0);
    CHECK_EQ(unchecked("s->rows[i].a = malloc(1);\nbool ok = s->rows[i].a != nullptr;"), 0);
    CHECK_EQ(unchecked("*out = malloc(1);\nreturn *out ? 0 : 1;"), 0);
    CHECK_EQ(unchecked("char *p;\nif ((p = malloc(4)) == nullptr) {\n    return 1;\n}"), 0);
    CHECK_EQ(unchecked("char *p = s ? malloc(4) : nullptr;\nif (!p) {\n    return 1;\n}"), 0);
    CHECK_EQ(unchecked("char *p = malloc(4);\ns->text = p;\nif (!s->text) {\n}"), 0);
}

static void test_memory_handed_on(void) {
    CHECK_EQ(unchecked("return malloc(4);"), 0);
    CHECK_EQ(unchecked("char *p = malloc(4);\nreturn p;"), 0);
    CHECK_EQ(unchecked("char *p = malloc(4);\nfree(p);"), 0);
    CHECK_EQ(unchecked("free(malloc(4));"), 0);
    CHECK_EQ(unchecked("char *p = malloc(4);\nchar *q = realloc(p, 8);\nfree(q);"), 0);
    CHECK_EQ(unchecked("/* p = malloc(4); */\ng(\"malloc(4)\");\ns->malloc(4);\nmy_malloc(4);"), 0);
}

static void test_the_rule_reads_tests_and_plugins(void) {
    static const char *const CODE = "void f(void) {\n    char *p = malloc(1);\n    p[0] = 0;\n}\n";
    CHECK_EQ(fx_rule_in("tests/a.c", CODE, ALLOC), 1);
    CHECK_EQ(fx_rule_in("other/a.c", CODE, ALLOC), 0);
}

/* Counts the findings of one rule under one checks line, for a file with memory used blind. */
static int family_finds(const char *checks, const char *rule) {
    char cfg[1024] = FX_CFG_CORE;
    test_append(cfg, sizeof cfg, checks);
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/a.c", "void f(void) {\n    char *p = malloc(1);\n    p[0] = 0;\n}\n");
    fx_add(&tree, "base.txt", "tidy.bugprone-x src/a.c 4\n");
    GdVec found = fx_run(cfg, &tree);
    int count = rule != nullptr ? fx_count(&found, rule) : (int)found.count;
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return count;
}

/* The debt of clang-tidy in the shared baseline is no business of the guard rules. */
static void test_families_select_their_rules(void) {
    CHECK_EQ(family_finds("checks = safety\n", nullptr), 1);
    CHECK_EQ(family_finds("checks = safety\n", ALLOC), 1);
    CHECK_EQ(family_finds("checks = clean\n", ALLOC), 0);
    CHECK_EQ(family_finds("checks = " ALLOC "\n", nullptr), 1);
    CHECK_EQ(family_finds("checks = safe\n", "config.invalid"), 1);
}

static void test_one_file_may_hold_attributes(void) {
    static const char *const CODE = "#define A __attribute__((unused))\n#define B __inline__\n";
    static const char *const EXT = "c23.no-compiler-ext";
    CHECK_EQ(fx_rule_in("include/motech/safety.h", CODE, EXT), 2);
    GdTree tree = gd_tree_make();
    fx_add(&tree, "include/motech/safety.h", CODE);
    fx_add(&tree, "include/motech/other.h", CODE);
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CFG_BASE "attribute_allow = include/motech/safety.h\n", &tree);
    CHECK_EQ(fx_count(&found, EXT), 3);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

/* A null mark wraps the type before a name, so its parentheses are not the parameters. */
static void test_null_marks_before_a_name(void) {
    char name[GD_NAME_CAP];
    GdSpan header = gd_span_of("[[nodiscard]] MOTECH_NULLABLE(const S *) motech_f(int a, int b)");
    gd_function_name(header, name, sizeof name);
    CHECK_STR(name, "motech_f");
    CHECK_EQ(gd_count_params(header), 2);
    header = gd_span_of("static int motech_g(MOTECH_NONNULL(S *) s, MOTECH_NULLABLE(T *) t)");
    gd_function_name(header, name, sizeof name);
    CHECK_STR(name, "motech_g");
    CHECK_EQ(gd_count_params(header), 2);
    GdTree tree = gd_tree_make();
    fx_add(&tree, "include/motech/a.h",
           "#ifndef MOTECH_A_H\n#define MOTECH_A_H\n\n/**\n * @module A module.\n */\n\n"
           "/**\n * Finds a thing.\n * @behavior Returns it.\n */\n"
           "MOTECH_NULLABLE(const S *)\nmotech_a_find(int a);\n\n"
           "MOTECH_NULLABLE(const S *) motech_a_bare(int a);\n\n#endif\n");
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CFG_BASE, &tree);
    CHECK_EQ(fx_count(&found, "docs.undocumented-symbol"), 1);
    CHECK_EQ(fx_count(&found, "docs.missing-behavior-tag"), 0);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

/* Judges one clang-tidy report against one baseline. */
static GdVec tidy(const char *report, const char *baseline) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "base.txt", baseline);
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    CHECK(gd_config_parse(&cfg, "test.cfg", FX_CFG_BASE, &found));
    GdCtx ctx = {.tree = &tree, .cfg = &cfg};
    GdTidyRun run;
    if (gd_tidy_parse(report, strlen(report), &run, &found)) {
        gd_tidy_check(&ctx, &run, &found);
    }
    gd_tidy_free(&run);
    gd_config_free(&cfg);
    gd_tree_free(&tree);
    return found;
}

/* Counts every finding that a report leaves over a baseline. */
static int tidy_left(const char *report, const char *baseline) {
    GdVec found = tidy(report, baseline);
    int count = (int)found.count;
    gd_vec_free(&found);
    return count;
}

#define FULL "tidy-run full\ntidy-file src/a.c\ntidy-file src/b.c\n"
#define BRANCH "src/a.c:7:3: warning: repeated branch [bugprone-branch-clone]\n"
#define LEAK "src/a.c:9:1: warning: leak of 'p' [clang-analyzer-unix.Malloc]\n"

static void test_a_tidy_finding_is_read(void) {
    GdVec found = tidy(FULL BRANCH "    7 |   x;\n      |   ^\nsrc/a.c:2:1: note: first here\n"
                                   "12 warnings generated.\n",
                       "");
    CHECK_EQ((int)found.count, 1);
    const GdFinding *item = gd_vec_at(&found, 0);
    CHECK_STR(item->rule, "tidy.bugprone-branch-clone");
    CHECK_STR(item->path, "src/a.c");
    CHECK_EQ(item->line, 7);
    CHECK_STR(item->message, "repeated branch");
    gd_vec_free(&found);
    CHECK_EQ(tidy_left(FULL "src/a.c:1:1: error: bad [clang-diagnostic-error]\n", ""), 1);
    CHECK_EQ(
        tidy_left(FULL "src/a.c:1:1: warning: x [cert-a,bugprone-b]\n", "tidy.cert-a src/a.c 1\n"),
        0);
    CHECK_EQ(tidy_left(FULL BRANCH BRANCH, "tidy.bugprone-branch-clone src/a.c 1\n"), 0);
}

static void test_tidy_debt_only_shrinks(void) {
    CHECK_EQ(tidy_left(FULL, ""), 0);
    CHECK_EQ(tidy_left(FULL BRANCH, "tidy.bugprone-branch-clone src/a.c 1\n"), 0);
    CHECK_EQ(tidy_left(FULL BRANCH, "tidy.bugprone-branch-clone src/a.c 2\n"), 1);
    CHECK_EQ(tidy_left(FULL, "tidy.bugprone-branch-clone src/a.c 1\n"), 1);
    CHECK_EQ(tidy_left(FULL, "clean.undocumented src/a.c 1\n"), 0);
}

/* A run that skipped a file or the analyzer cannot tell that their debt is gone. */
static void test_a_partial_run_calls_nothing_stale(void) {
#define CHANGED "tidy-run changed\ntidy-file src/a.c\n"
#define FAST "tidy-run fast\ntidy-file src/a.c\n"
    CHECK_EQ(tidy_left(CHANGED, "tidy.bugprone-branch-clone src/b.c 1\n"), 0);
    CHECK_EQ(tidy_left(CHANGED, "tidy.bugprone-branch-clone src/a.c 1\n"), 1);
    CHECK_EQ(tidy_left(CHANGED, "tidy.clang-analyzer-unix.Malloc src/a.c 1\n"), 1);
    CHECK_EQ(tidy_left(FAST, "tidy.clang-analyzer-unix.Malloc src/a.c 1\n"), 0);
    CHECK_EQ(tidy_left(FAST, "tidy.bugprone-branch-clone src/a.c 1\n"), 1);
    CHECK_EQ(tidy_left(CHANGED LEAK, ""), 1);
}

static void test_an_empty_report_is_refused(void) {
    GdVec found = tidy("", "");
    CHECK_EQ(fx_count(&found, "tidy.report-invalid"), 1);
    gd_vec_free(&found);
    CHECK_EQ(tidy_left("tidy-run full\n", ""), 1);
    CHECK_EQ(tidy_left("tidy-run most\ntidy-file src/a.c\n", ""), 1);
    CHECK_EQ(tidy_left(BRANCH, ""), 1);
}

int main(void) {
    test_begin();
    test_memory_used_blind();
    test_memory_that_is_tested();
    test_memory_handed_on();
    test_the_rule_reads_tests_and_plugins();
    test_families_select_their_rules();
    test_one_file_may_hold_attributes();
    test_null_marks_before_a_name();
    test_a_tidy_finding_is_read();
    test_tidy_debt_only_shrinks();
    test_a_partial_run_calls_nothing_stale();
    test_an_empty_report_is_refused();
    return test_finish();
}
