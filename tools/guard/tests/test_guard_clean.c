#include <stdlib.h>
#include <string.h>

#include "gd_clean.h"
#include "gd_fixture.h"

/* A docblock with enough words to pass the intent rule. */
#define DOC "/** Does a useful thing now. */\n"

/* Runs every built in rule over one source and counts the findings of a rule id. */
static int judged(const char *code, const char *declared, bool env_allowed, const char *rule) {
    GdParsed parsed;
    gd_parse(&parsed, "src/a.c", code, strlen(code));
    GdVec names = gd_list_make();
    if (declared != nullptr) {
        gd_list_add(&names, declared);
    }
    GdVec features = gd_list_make();
    GdClones clones = gd_clones_make();
    GdVec none = gd_list_make();
    GdCleanFile file = {.parsed = &parsed,
                        .port_prefixes = &none,
                        .engine_prefixes = &none,
                        .genre_words = &none,
                        .declared = &names,
                        .features = &features,
                        .clones = &clones,
                        .max_complexity = 15,
                        .env_allowed = env_allowed};
    GdVec registry = gd_registry_default();
    GdVec found = gd_vec_make(sizeof(GdFinding));
    for (size_t i = 0; i < registry.count; i++) {
        const GdRule *item = gd_vec_at(&registry, i);
        item->judge(&file, &found);
    }
    int count = rule != nullptr ? fx_count(&found, rule) : (int)found.count;
    gd_vec_free(&found);
    gd_list_free(&none);
    gd_vec_free(&registry);
    gd_clones_free(&clones);
    gd_list_free(&features);
    gd_list_free(&names);
    gd_parsed_free(&parsed);
    return count;
}

static void test_clean_function_passes_every_rule(void) {
    CHECK_EQ(judged(DOC "int f(int a) {\n    return a;\n}\n", nullptr, false, nullptr), 0);
}

static void test_undocumented(void) {
    CHECK_EQ(judged("int f(void) {\n    return 1;\n}\n", nullptr, false, "clean.undocumented"), 1);
    CHECK_EQ(judged("struct S {\n    int a;\n};\n", nullptr, false, "clean.undocumented"), 1);
    CHECK_EQ(judged("enum E : int {\n    A\n};\n", nullptr, false, "clean.undocumented"), 1);
    CHECK_EQ(judged(DOC "struct S {\n    int a;\n};\n", nullptr, false, "clean.undocumented"), 0);
    CHECK_EQ(judged("int f(void) {\n    return 1;\n}\n", "f", false, "clean.undocumented"), 0);
}

static void test_cpp_functions_are_judged(void) {
    const char *generic = "template <class T = int>\nvoid f(T a) {\n}\n";
    const char *said = DOC "template <class T = int>\nvoid f(T a) {\n}\n";
    const char *equals = "bool operator==(S a, S b) {\n    return true;\n}\n";
    const char *versioned = "inline namespace v1 {\nint f(void) {\n    return 1;\n}\n}\n";
    CHECK_EQ(judged(generic, nullptr, false, "clean.undocumented"), 1);
    CHECK_EQ(judged(said, nullptr, false, "clean.undocumented"), 0);
    CHECK_EQ(judged(equals, nullptr, false, "clean.undocumented"), 1);
    CHECK_EQ(judged(versioned, nullptr, false, "clean.undocumented"), 1);
}

static void test_parameters_and_size(void) {
    CHECK_EQ(judged(DOC "void f(int a, int b, int c, int d, int e) {\n}\n", nullptr, false,
                    "clean.parameters"),
             0);
    CHECK_EQ(judged(DOC "void f(int a, int b, int c, int d, int e, int g) {\n}\n", nullptr, false,
                    "clean.parameters"),
             1);
    char body[1024] = "";
    test_append(body, sizeof body, DOC "void f(int a) {\n");
    for (int i = 0; i < 59; i++) {
        test_append(body, sizeof body, "    a++;\n");
    }
    test_append(body, sizeof body, "}\n");
    CHECK_EQ(judged(body, nullptr, false, "clean.function-size"), 1);
}

static void test_complexity_nesting_and_cognitive(void) {
    char code[2048] = DOC "void f(int a) {\n";
    for (int i = 0; i < 15; i++) {
        test_append(code, sizeof code, "    if (a == 7) {\n        a++;\n    }\n");
    }
    test_append(code, sizeof code, "}\n");
    CHECK_EQ(judged(code, nullptr, false, "clean.function-complexity"), 1);
    CHECK_EQ(judged(code, nullptr, false, "clean.cognitive-complexity"), 0);
    const char *deep = DOC "void f(int a) {\nif (a) {\nif (a) {\nif (a) {\nif (a) {\nif (a) "
                           "{\na++;\n}\n}\n}\n}\n}\n}\n";
    CHECK_EQ(judged(deep, nullptr, false, "clean.function-complexity"), 0);
    CHECK_EQ(judged(deep, nullptr, false, "clean.nesting"), 1);
    CHECK_EQ(judged(deep, nullptr, false, "clean.cognitive-complexity"), 0);
    const char *tangled = DOC "void f(int a) {\nif (a) {\nif (a) {\nif (a) {\nif (a) {\nif (a) "
                              "{\na++;\n}\n}\n}\n}\n}\nif (a) {\na++;\n}\n}\n";
    CHECK_EQ(judged(tangled, nullptr, false, "clean.cognitive-complexity"), 1);
    const char *chain = DOC "int f(int a, int b) {\n    return a && b || a && b || a;\n}\n";
    CHECK_EQ(judged(chain, nullptr, false, "clean.cognitive-complexity"), 0);
}

static void test_repeated_literals(void) {
    const char *three =
        DOC "void f(void) {\n    g(\"hello\");\n    g(\"hello\");\n    g(\"hello\");\n}\n";
    CHECK_EQ(judged(three, nullptr, false, "clean.repeated-literal"), 1);
    const char *two = DOC "void f(void) {\n    g(\"hello\");\n    g(\"hello\");\n}\n";
    CHECK_EQ(judged(two, nullptr, false, "clean.repeated-literal"), 0);
    const char *tiny = DOC "void f(void) {\n    g(\"abc\");\n    g(\"abc\");\n    g(\"abc\");\n}\n";
    CHECK_EQ(judged(tiny, nullptr, false, "clean.repeated-literal"), 0);
}

static void test_comments_and_literals_do_not_count(void) {
    const char *code =
        DOC "void f(void) {\n    g(\"if (a) { while && ||\");\n    /* if for while */\n}\n";
    CHECK_EQ(judged(code, nullptr, false, nullptr), 0);
}

static void test_magic_numbers(void) {
    CHECK_EQ(judged(DOC "int f(void) {\n    return 42;\n}\n", nullptr, false, "clean.magic-number"),
             1);
    CHECK_EQ(judged(DOC "int f(void) {\n    return 0 + 1 + 2 + 0.5f + 1.0 + 2.0f;\n}\n", nullptr,
                    false, "clean.magic-number"),
             0);
    CHECK_EQ(judged("constexpr int LIMIT_MS = 42;\n", nullptr, false, "clean.magic-number"), 0);
    CHECK_EQ(judged("enum { A = 5, B = 0x10 };\n", nullptr, false, "clean.magic-number"), 0);
    CHECK_EQ(
        judged("static const int TABLE[] = {3, 4, 5};\n", nullptr, false, "clean.magic-number"), 0);
    CHECK_EQ(judged(DOC "void f(void) {\n    char t[8];\n    (void)t;\n}\n", nullptr, false,
                    "clean.magic-number"),
             1);
    CHECK_EQ(judged(DOC "void f(void) {\n    g(\"42\"); /* 42 */\n}\n", nullptr, false,
                    "clean.magic-number"),
             0);
}

static void test_environment_reads(void) {
    const char *code = DOC "char *f(void) {\n    return get"
                           "env(\"HOME\");\n}\n";
    CHECK_EQ(judged(code, nullptr, false, "clean.env-forbidden"), 1);
    CHECK_EQ(judged(code, nullptr, true, "clean.env-forbidden"), 0);
    CHECK_EQ(judged(DOC "void f(void) {\n    g(\"get"
                        "env\");\n}\n",
                    nullptr, false, "clean.env-forbidden"),
             0);
}

static void test_commented_code(void) {
    CHECK_EQ(judged("// x = 1;\nint y;\n", nullptr, false, "clean.commented-code"), 1);
    CHECK_EQ(judged("/* a_call(1); */\nint y;\n", nullptr, false, "clean.commented-code"), 1);
    CHECK_EQ(judged("/* Plain prose about the next line. */\nint y;\n", nullptr, false,
                    "clean.commented-code"),
             0);
    CHECK_EQ(judged("/** Explains it with a sample x = 1; line. */\nint y;\n", nullptr, false,
                    "clean.commented-code"),
             0);
}

static void test_doc_signature(void) {
    CHECK_EQ(
        judged("/** Too short. */\nvoid f(void) {\n}\n", nullptr, false, "clean.doc-signature"), 1);
    CHECK_EQ(judged("/** Read the file. */\nvoid read_the_file(void) {\n}\n", nullptr, false,
                    "clean.doc-signature"),
             1);
    CHECK_EQ(judged("/** Reads the file from disk. */\nvoid read_the_file(void) {\n}\n", nullptr,
                    false, "clean.doc-signature"),
             0);
    const char *bad = "/**\n * Adds two numbers together.\n * @param zzz the missing one.\n */\n"
                      "int add(int a, int b) {\n    return a + b;\n}\n";
    CHECK_EQ(judged(bad, nullptr, false, "clean.doc-signature"), 1);
    const char *good = "/**\n * Adds two numbers together.\n * @param a the first one.\n */\n"
                       "int add(int a, int b) {\n    return a + b;\n}\n";
    CHECK_EQ(judged(good, nullptr, false, "clean.doc-signature"), 0);
    const char *way =
        "/**\n * Adds two numbers together.\n * @param[in] zzz the missing one.\n */\n"
        "int add(int a, int b) {\n    return a + b;\n}\n";
    CHECK_EQ(judged(way, nullptr, false, "clean.doc-signature"), 1);
    CHECK_EQ(
        judged(DOC "int f(void) {\n    return 1'0;\n}\n", nullptr, false, "clean.magic-number"), 1);
    CHECK_EQ(judged("/** A struct. */\nstruct S {\n    int a;\n};\n", nullptr, false,
                    "clean.doc-signature"),
             1);
}

static void test_registry_rejects_duplicates(void) {
    GdVec registry = gd_registry_default();
    CHECK(registry.count == 26);
    GdRule rule = {"clean.function-size", gd_judge_function_size, GD_REACH_CLEAN};
    CHECK(!gd_registry_add(&registry, rule));
    rule.id = "clean.custom";
    CHECK(gd_registry_add(&registry, rule));
    gd_vec_free(&registry);
}

#define TERNARY "clean.ternary"
#define CHAIN "clean.boolean-chain"

/* Counts the findings of one rule over one statement inside a documented function. */
static int stated(const char *statement, const char *rule) {
    char code[512] = DOC "void f(void) {\n";
    test_append(code, sizeof code, statement);
    test_append(code, sizeof code, "\n}\n");
    return judged(code, nullptr, false, rule);
}

static void test_one_simple_ternary_passes(void) {
    CHECK_EQ(stated("x = a ? b : c;", TERNARY), 0);
    CHECK_EQ(stated("x = a ? b : c;\ny = d ? e : g;", TERNARY), 0);
    CHECK_EQ(stated("if (a ? b : c) {\n    y = d ? e : g;\n}", TERNARY), 0);
    CHECK_EQ(stated("for (i = a ? 0 : 1; i < n; i += b ? 1 : 2) {\n}", TERNARY), 0);
    CHECK_EQ(stated("g(\"?: ?:\"); /* a ? b : c ? d : e */", TERNARY), 0);
    CHECK_EQ(
        judged("#define A(x) ((x) ? 1 : 0)\n#define B(x) ((x) ? 2 : 3)\n", nullptr, false, TERNARY),
        0);
}

static void test_stacked_and_repeated_ternaries(void) {
    CHECK_EQ(stated("x = a ? b : c ? d : e;", TERNARY), 1);
    CHECK_EQ(stated("x = a ? (b ? c : d) : e;", TERNARY), 1);
    CHECK_EQ(stated("g(a ? 1 : 0, b ? 1 : 0, c ? 1 : 0);", TERNARY), 1);
    CHECK_EQ(stated("s = (S){.a = a ? 1 : 0, .b = b ? 1 : 0};", TERNARY), 1);
    CHECK_EQ(stated("return (S){a ? 1 : 0, {b ? 1 : 0}};", TERNARY), 1);
    CHECK_EQ(stated("x = a ? (S){0} : b ? s : t;", TERNARY), 1);
    CHECK_EQ(judged("#define C(x) \\\n    ((x) ? 1 : (x) ? 2 : 3)\n", nullptr, false, TERNARY), 1);
}

static void test_short_boolean_chains_pass(void) {
    CHECK_EQ(stated("x = a && b && c;", CHAIN), 0);
    CHECK_EQ(stated("x = a || b || c;", CHAIN), 0);
    CHECK_EQ(stated("bool in = a && b;\nbool out = c || d;\nbool all = in && out;", CHAIN), 0);
    CHECK_EQ(stated("g(a && b && c, d || e || h);", CHAIN), 0);
    CHECK_EQ(stated("x = a && b ? c || d : e && h;", CHAIN), 0);
    CHECK_EQ(stated("for (; a && b; c = d || e) {\n}", CHAIN), 0);
    CHECK_EQ(stated("g(\"&& || &&\"); /* a && b || c */", CHAIN), 0);
}

static void test_long_and_mixed_boolean_chains(void) {
    CHECK_EQ(stated("x = a && b && c && d;", CHAIN), 1);
    CHECK_EQ(stated("x = a || b || c || d;", CHAIN), 1);
    CHECK_EQ(stated("x = a && b || c;", CHAIN), 1);
    CHECK_EQ(stated("x = a && (b || c);", CHAIN), 1);
    CHECK_EQ(stated("x = (a && b) && (c && d);", CHAIN), 1);
    CHECK_EQ(stated("x = a && g(y) && c && d;", CHAIN), 1);
    CHECK_EQ(stated("if (a && b &&\n    c && d) {\n}", CHAIN), 1);
    CHECK_EQ(stated("return (bool)(a || b) && c;", CHAIN), 1);
    CHECK_EQ(judged("#if A && B && C && D\n#endif\n", nullptr, false, CHAIN), 1);
}

/* Counts the chain findings of one code under a path. */
static int chained(const char *path, const char *code) {
    GdParsed parsed;
    gd_parse(&parsed, path, code, strlen(code));
    GdCleanFile file = {.parsed = &parsed};
    GdVec found = gd_vec_make(sizeof(GdFinding));
    gd_judge_boolean_chain(&file, &found);
    int count = (int)found.count;
    gd_vec_free(&found);
    gd_parsed_free(&parsed);
    return count;
}

static void test_cpp_references_are_no_operators(void) {
    CHECK_EQ(chained("src/a.cpp", "void f(T &&a, U &&b, V &&c, W &&d);\n"), 0);
    CHECK_EQ(chained("src/a.cpp", "auto &&x = y && z && w;\n"), 0);
    CHECK_EQ(chained("src/a.cpp", "g(static_cast<T &&>(a), std::forward<U &&>(b));\n"), 0);
    CHECK_EQ(chained("src/a.cpp", "x = a && !b && (c) && std::d(e);\n"), 1);
}

/* A chain fails the run, and only a baseline line holds it. */
static void test_a_boolean_chain_fails_the_run(void) {
    static const char *const CODE = DOC "void f(void) {\n    x = a && b || c;\n}\n";
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/a.c", CODE);
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CFG_BASE, &tree);
    CHECK_EQ(fx_count(&found, CHAIN), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    tree = gd_tree_make();
    fx_add(&tree, "src/a.c", CODE);
    fx_add(&tree, "base.txt", CHAIN " src/a.c 1\n");
    found = fx_run(FX_CFG_BASE, &tree);
    CHECK_EQ(fx_count(&found, CHAIN), 0);
    CHECK_EQ(fx_count(&found, "clean.baseline-stale"), 0);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

#define DISCARD "clean.no-void-error-discard"

/* Counts the discard findings of one statement inside a documented function. */
static int discards(const char *statement) {
    char code[512] = DOC "void f(void) {\n";
    test_append(code, sizeof code, statement);
    test_append(code, sizeof code, "\n}\n");
    return judged(code, nullptr, false, DISCARD);
}

static void test_discard_flags_every_cast_form(void) {
    CHECK_EQ(discards("(void)snprintf(b, n, f);"), 1);
    CHECK_EQ(discards("(void)std::snprintf(b, n, f);"), 1);
    CHECK_EQ(discards("static_cast<void>(snprintf(b, n, f));"), 1);
    CHECK_EQ(discards("static_cast<void>(std::snprintf(b, n, f));"), 1);
    CHECK_EQ(discards("( void ) ( fclose(file) );"), 1);
    CHECK_EQ(discards("static_cast < void > ( ( ::std::rename(a, b) ) );"), 1);
    CHECK_EQ(discards("(void)\n    (std::fclose)(file);"), 1);
    CHECK_EQ(discards("(void)::remove(path);\n(void)strtoull(s, &end, 10);"), 2);
    CHECK_EQ(judged("#define SHUT(f) (void) \\\n    fclose(f)\n", nullptr, false, DISCARD), 1);
}

static void test_discard_passes_checked_and_harmless_code(void) {
    CHECK_EQ(discards("if (fclose(file) != 0) {\n}"), 0);
    CHECK_EQ(discards("int n = snprintf(b, sizeof b, f);"), 0);
    CHECK_EQ(discards("(void)fprintf(stderr, f);\n(void)printf(f);"), 0);
    CHECK_EQ(discards("(void)fputs(f, stderr);\n(void)fputc(c, stderr);"), 0);
    CHECK_EQ(discards("(void)close(fd);\n(void)list->remove(item);\n(void)fclose;"), 0);
    CHECK_EQ(discards("(void)my_fclose(file);\n(void)tree::rename(a, b);"), 0);
    CHECK_EQ(discards("/* (void)fclose(file); */\n// (void)fread(a, 1, 1, f);"), 0);
    CHECK_EQ(discards("g(\"(void)fclose(file);\");"), 0);
    CHECK_EQ(judged("int remove(void);\n", nullptr, false, DISCARD), 0);
}

static GdFinding make_finding(const char *rule, const char *path) {
    GdFinding item = {.line = 1, .debt = 1};
    gd_copy(item.rule, sizeof item.rule, rule);
    gd_copy(item.path, sizeof item.path, path);
    return item;
}

/* Holds findings to a baseline both ways. */
static void held(const GdVec *found, const GdVec *allowed, GdVec *out) {
    gd_baseline_excess(found, allowed, out);
    gd_baseline_stale(found, allowed, "base.txt", out);
}

static void test_baseline_only_shrinks(void) {
    GdVec found = gd_vec_make(sizeof(GdFinding));
    *(GdFinding *)gd_vec_push(&found) = make_finding("clean.magic-number", "src/a.c");
    GdVec allowed = gd_vec_make(sizeof(GdBaseEntry));
    GdVec out = gd_vec_make(sizeof(GdFinding));
    held(&found, &allowed, &out);
    CHECK_EQ((int)out.count, 1);
    GdBaseEntry *entry = gd_vec_push(&allowed);
    gd_copy(entry->rule, sizeof entry->rule, "clean.magic-number");
    gd_copy(entry->path, sizeof entry->path, "src/a.c");
    entry->count = 1;
    out.count = 0;
    held(&found, &allowed, &out);
    CHECK_EQ((int)out.count, 0);
    entry->count = 2;
    held(&found, &allowed, &out);
    CHECK_EQ((int)out.count, 1);
    CHECK_EQ(fx_count(&out, "clean.baseline-stale"), 1);
    GdBuf text = {.data = nullptr, .len = 0, .cap = 0};
    gd_baseline_render(&found, &text);
    CHECK_STR(text.data, "clean.magic-number src/a.c 1\n");
    gd_buf_free(&text);
    gd_vec_free(&out);
    gd_vec_free(&allowed);
    gd_vec_free(&found);
}

static void test_baseline_file_through_checks(void) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/a.c", "int f(void) {\n    return 1;\n}\n");
    fx_add(&tree, "base.txt", "clean.undocumented src/a.c 1\n");
    GdVec found = fx_run(FX_CFG_BASE, &tree);
    CHECK_EQ(fx_count_prefix(&found, "clean."), 0);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    tree = gd_tree_make();
    fx_add(&tree, "src/a.c", "int f(void) {\n    return 1;\n}\n");
    fx_add(&tree, "base.txt", "clean.undocumented src/a.c 3\nnot a baseline line\n");
    found = fx_run(FX_CFG_BASE, &tree);
    CHECK_EQ(fx_count(&found, "clean.baseline-invalid"), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    tree = gd_tree_make();
    fx_add(&tree, "base.txt", "clean.undocumented src/a.c 99999999999\n");
    found = fx_run(FX_CFG_BASE, &tree);
    CHECK_EQ(fx_count(&found, "clean.baseline-invalid"), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

static void test_discard_reaches_tests_and_plugins(void) {
    static const char *const CODE = "void f(void) {\n    (void)fclose(g);\n}\n";
    CHECK_EQ(fx_rule_in("include/motech/a.h", CODE, DISCARD), 1);
    CHECK_EQ(fx_rule_in("src/a.c", CODE, DISCARD), 1);
    CHECK_EQ(fx_rule_in("tests/a.c", CODE, DISCARD), 1);
    CHECK_EQ(fx_rule_in("other/a.c", CODE, DISCARD), 0);
    CHECK_EQ(fx_rule_in("tests/a.c", CODE, "clean.undocumented"), 0);
}

static void test_discard_baseline_only_shrinks(void) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "tests/a.c", "void f(void) {\n    (void)fclose(g);\n    (void)fclose(h);\n}\n");
    fx_add(&tree, "base.txt", DISCARD " tests/a.c 1\n");
    GdVec found = fx_run(FX_CFG_BASE, &tree);
    CHECK_EQ(fx_count(&found, DISCARD), 2);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    tree = gd_tree_make();
    fx_add(&tree, "tests/a.c", "void f(void) {\n    (void)fclose(g);\n}\n");
    fx_add(&tree, "base.txt", DISCARD " tests/a.c 2\n");
    found = fx_run(FX_CFG_BASE, &tree);
    CHECK_EQ(fx_count(&found, DISCARD), 0);
    CHECK_EQ(fx_count(&found, "clean.baseline-stale"), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

/* One source that breaks the timing, c23 and clean checks. */
static const char *const DIRTY = "int w = 1920;\ndouble hz = 60.0;\n// NOLINT\n"
                                 "void f(void) {\n    (void)fclose(g);\n}\n";

/* Runs the dirty source under the core config plus some checks lines. */
static GdVec selected(const char *lines) {
    char cfg[1024] = FX_CFG_CORE;
    test_append(cfg, sizeof cfg, lines);
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/a.c", DIRTY);
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(cfg, &tree);
    gd_tree_free(&tree);
    return found;
}

static void test_a_config_names_its_checks(void) {
    GdVec found = selected("");
    CHECK_EQ((int)found.count, 1);
    CHECK_EQ(fx_count(&found, "config.invalid"), 1);
    const GdFinding *item = gd_vec_at(&found, 0);
    CHECK(strstr(item->message, "checks") != nullptr);
    gd_vec_free(&found);
}

static void test_every_named_check_runs(void) {
    GdVec found = selected(FX_CHECKS);
    CHECK_EQ(fx_count(&found, "magic.resolution"), 1);
    CHECK_EQ(fx_count(&found, "magic.hz"), 1);
    CHECK_EQ(fx_count(&found, "c23.no-warning-suppression"), 1);
    CHECK_EQ(fx_count(&found, "clean.undocumented"), 1);
    CHECK_EQ(fx_count(&found, DISCARD), 1);
    gd_vec_free(&found);
}

static void test_one_clean_rule_runs_alone(void) {
    GdVec found = selected("checks = " DISCARD "\n");
    CHECK_EQ((int)found.count, 1);
    CHECK_EQ(fx_count(&found, DISCARD), 1);
    gd_vec_free(&found);
}

static void test_several_checks_add_up(void) {
    GdVec found = selected("checks = " DISCARD " clean.undocumented\n");
    CHECK_EQ((int)found.count, 2);
    CHECK_EQ(fx_count(&found, "clean.undocumented"), 1);
    gd_vec_free(&found);
    found = selected("checks = timing\nchecks = " DISCARD "\n");
    CHECK_EQ((int)found.count, 3);
    CHECK_EQ(fx_count_prefix(&found, "magic."), 2);
    CHECK_EQ(fx_count(&found, DISCARD), 1);
    gd_vec_free(&found);
}

static void test_clean_selects_every_clean_rule(void) {
    GdVec all = selected(FX_CHECKS);
    GdVec found = selected("checks = clean\n");
    CHECK_EQ((int)found.count, fx_count_prefix(&all, "clean."));
    CHECK_EQ(fx_count_prefix(&found, "clean."), (int)found.count);
    gd_vec_free(&found);
    gd_vec_free(&all);
}

/* A baseline line of a rule that does not run is stale, and no clean rule means no baseline. */
static void test_baseline_follows_the_selection(void) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/a.c", DIRTY);
    fx_add(&tree, "base.txt", "clean.undocumented src/a.c 1\n" DISCARD " src/a.c 1\n");
    GdVec found = fx_run(FX_CFG_CORE "checks = " DISCARD "\n", &tree);
    CHECK_EQ((int)found.count, 1);
    CHECK_EQ(fx_count(&found, "clean.baseline-stale"), 1);
    gd_vec_free(&found);
    found = fx_run(FX_CFG_CORE "checks = hygiene\n", &tree);
    CHECK_EQ((int)found.count, 0);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

/* Writes the baseline of the dirty source under one checks line. */
static GdBuf baseline_of(const char *cfg_text) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/a.c", DIRTY);
    GdVec problems = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    CHECK(gd_config_parse(&cfg, "test.cfg", cfg_text, &problems));
    GdCtx ctx = {.tree = &tree, .cfg = &cfg};
    GdBuf text = {.data = nullptr, .len = 0, .cap = 0};
    gd_baseline_text(&ctx, &text);
    gd_config_free(&cfg);
    gd_vec_free(&problems);
    gd_tree_free(&tree);
    return text;
}

static void test_baseline_text_holds_selected_rules(void) {
    GdBuf text = baseline_of(FX_CFG_CORE "checks = " DISCARD "\n");
    CHECK_STR(text.data, DISCARD " src/a.c 1\n");
    gd_buf_free(&text);
    text = baseline_of(FX_CFG_CORE "checks = timing c23\n");
    CHECK_EQ((int)text.len, 0);
    gd_buf_free(&text);
}

static void test_unknown_checks_fail_the_config(void) {
    GdVec found = selected("checks = timing clean.nope\n");
    CHECK_EQ((int)found.count, 1);
    CHECK_EQ(fx_count(&found, "config.invalid"), 1);
    const GdFinding *item = gd_vec_at(&found, 0);
    CHECK(strstr(item->message, "\"clean.nope\"") != nullptr);
    CHECK(strstr(item->message, " graph ") != nullptr);
    CHECK(strstr(item->message, DISCARD) != nullptr);
    gd_vec_free(&found);
    found = selected("checks =\n");
    CHECK_EQ(fx_count(&found, "config.invalid"), 2);
    gd_vec_free(&found);
}

static void test_discard_unwraps_casts(void) {
    CHECK_EQ(discards("(void)(uintptr_t)fclose(file);"), 1);
    CHECK_EQ(discards("(void)(int)snprintf(b, n, f);"), 1);
    CHECK_EQ(discards("(void)(size_t)(int)(fread(a, 1, 1, f));"), 1);
    CHECK_EQ(discards("(void)((unsigned long long)ftell(f));"), 1);
    CHECK_EQ(discards("(void)static_cast<std::size_t>(fwrite(a, 1, 1, f));"), 1);
    CHECK_EQ(discards("static_cast<void>(static_cast<int>(std::fclose(f)));"), 1);
    CHECK_EQ(discards("(void)(int)my_count(f);\n(void)(size_t)value;"), 0);
    CHECK_EQ(discards("(void)(run)(fclose);"), 0);
}

#define EXTERN "clean.no-local-extern"

static void test_local_extern(void) {
    CHECK_EQ(fx_rule_in("src/a.c", "extern void f(void);\n", EXTERN), 1);
    CHECK_EQ(fx_rule_in("src/a.c", "extern int\nf(int a,\n  int b);\n", EXTERN), 1);
    CHECK_EQ(fx_rule_in("src/a.c", "void g(void) {\n    extern int f(void);\n}\n", EXTERN), 1);
    CHECK_EQ(fx_rule_in("tests/a.c", "extern void (*signal(int s))(int);\n", EXTERN), 1);
    CHECK_EQ(fx_rule_in("src/a.c", "extern [[noreturn]] void f(void);\n", EXTERN), 1);
    CHECK_EQ(fx_rule_in("src/a.c", "extern int count;\nextern const char *names[];\n", EXTERN), 0);
    CHECK_EQ(fx_rule_in("src/a.c", "extern void (*handler)(int);\n", EXTERN), 0);
    CHECK_EQ(fx_rule_in("src/a.c", "extern int f(void) {\n    return 1;\n}\n", EXTERN), 0);
    CHECK_EQ(fx_rule_in("include/motech/a.h", "extern void f(void);\n", EXTERN), 0);
    CHECK_EQ(judged("extern \"C\" void f(void);\n", nullptr, false, EXTERN), 1);
    CHECK_EQ(judged("extern \"C\" {\nvoid f(void);\n}\n", nullptr, false, EXTERN), 0);
}

#define LONG_RULE "clean.no-bare-long"

static void test_bare_long(void) {
    CHECK_EQ(fx_rule_in("src/a.c", "long a;\n", LONG_RULE), 1);
    CHECK_EQ(fx_rule_in("src/a.c", "unsigned long a;\nlong int b;\n", LONG_RULE), 2);
    CHECK_EQ(fx_rule_in("tests/a.c", "static const long a = (long)1;\n", LONG_RULE), 2);
    CHECK_EQ(fx_rule_in("include/motech/a.h", "#define T unsigned long\n", LONG_RULE), 1);
    CHECK_EQ(fx_rule_in("src/a.c", "long long a;\nunsigned long long int b;\n", LONG_RULE), 0);
    CHECK_EQ(fx_rule_in("src/a.c", "long double a;\ndouble long b;\n", LONG_RULE), 0);
    CHECK_EQ(fx_rule_in("src/a.c", "int longer = 1000L; // long\nchar *s = \"long\";\n", LONG_RULE),
             0);
}

#define PUNNING "clean.no-pointer-punning"

static void test_pointer_punning(void) {
    CHECK_EQ(discards("n = *(uint32_t *)&x;"), 0);
    CHECK_EQ(judged("n = *(uint32_t *)&x;\n", nullptr, false, PUNNING), 1);
    CHECK_EQ(judged("n = *(const unsigned int *)(&x);\n", nullptr, false, PUNNING), 1);
    CHECK_EQ(judged("n = *((struct S * const *)&x);\n", nullptr, false, PUNNING), 1);
    CHECK_EQ(judged("n = *reinterpret_cast<uint32_t *>(&x);\n", nullptr, false, PUNNING), 1);
    CHECK_EQ(judged("n = *(uint32_t *)p;\nn = m * (w * h) & mask;\n", nullptr, false, PUNNING), 0);
    CHECK_EQ(judged("n = *(int *)p && q;\nf((void *)&x);\n", nullptr, false, PUNNING), 0);
    CHECK_EQ(fx_rule_in("CMakeLists.txt", "add_compile_options(-fno-strict-aliasing)\n", PUNNING),
             1);
    CHECK_EQ(fx_rule_in("cmake/a.cmake", "set(F \"-O2 -fno-strict-aliasing\")\n", PUNNING), 1);
    CHECK_EQ(fx_rule_in("CMakeLists.txt", "# -fno-strict-aliasing\n", PUNNING), 0);
}

int main(void) {
    test_begin();
    test_a_config_names_its_checks();
    test_every_named_check_runs();
    test_one_clean_rule_runs_alone();
    test_several_checks_add_up();
    test_clean_selects_every_clean_rule();
    test_baseline_follows_the_selection();
    test_baseline_text_holds_selected_rules();
    test_unknown_checks_fail_the_config();
    test_discard_unwraps_casts();
    test_local_extern();
    test_bare_long();
    test_pointer_punning();
    test_clean_function_passes_every_rule();
    test_undocumented();
    test_cpp_functions_are_judged();
    test_parameters_and_size();
    test_complexity_nesting_and_cognitive();
    test_repeated_literals();
    test_comments_and_literals_do_not_count();
    test_magic_numbers();
    test_environment_reads();
    test_commented_code();
    test_doc_signature();
    test_registry_rejects_duplicates();
    test_baseline_only_shrinks();
    test_baseline_file_through_checks();
    test_discard_flags_every_cast_form();
    test_discard_passes_checked_and_harmless_code();
    test_discard_reaches_tests_and_plugins();
    test_discard_baseline_only_shrinks();
    test_one_simple_ternary_passes();
    test_stacked_and_repeated_ternaries();
    test_short_boolean_chains_pass();
    test_long_and_mixed_boolean_chains();
    test_cpp_references_are_no_operators();
    test_a_boolean_chain_fails_the_run();
    return test_finish();
}
