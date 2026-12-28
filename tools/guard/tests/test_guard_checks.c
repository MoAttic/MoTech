#include <stdlib.h>
#include <string.h>

#include "gd_fixture.h"

static int timing(const char *code) {
    return fx_rule_in("app/game.c", code, "magic.hz") +
           fx_rule_in("app/game.c", code, "magic.resolution") +
           fx_rule_in("app/game.c", code, "magic.aspect");
}

static void test_timing_rejects_bare_numbers(void) {
    const char *bad[] = {"double hz = 30.0;",        "double hz = 60.0;",
                         "float dt = 1.0f / 60.0f;", "double ms = 1000.0 / 60;",
                         "double ms = 1000.0/60.0;", "double ms = 16.66;",
                         "double ms = 16.666667;",   "double ms = 33.33;"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(fx_rule_in("app/game.c", bad[i], "magic.hz"), 1);
    }
    const char *retrace[] = {"n = max(retrace_count, 2);", "n = MAX(vi_retraces, 1);",
                             "if (retrace_count < 2) n = 2;", "n = fmaxf(2, retrace);",
                             "int vi_floor = 2;"};
    for (size_t i = 0; i < sizeof retrace / sizeof retrace[0]; i++) {
        CHECK_EQ(fx_rule_in("app/game.c", retrace[i], "magic.hz"), 1);
    }
    const char *sizes[] = {"284", "222", "320", "240", "480", "360", "640", "1920", "1080"};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        char code[64] = "int w = ";
        test_append(code, sizeof code, sizes[i]);
        test_append(code, sizeof code, ";");
        CHECK_EQ(fx_rule_in("app/game.c", code, "magic.resolution"), 1);
    }
    CHECK_EQ(fx_rule_in("app/game.c", "float a = 1.333;", "magic.aspect"), 1);
    CHECK_EQ(fx_rule_in("app/game.c", "float a = 1.7777f;", "magic.aspect"), 1);
    CHECK_EQ(fx_rule_in("app/game.c", "double a = 2.666;", "magic.aspect"), 1);
}

/* A statement may span lines and hold several clamps, and a number may hold digit separators. */
static void test_timing_reads_whole_statements(void) {
    const char *bad[] = {"n = max(x,\n        retrace_count);",
                         "n = max(x, 1); m = max(retrace, 2);",
                         "if (retrace_count <\n    2) n = 2;", "int xvi_floor = vi_floor;"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(fx_rule_in("app/game.c", bad[i], "magic.hz"), 1);
    }
    CHECK_EQ(fx_rule_in("app/game.c", "int w = 1'920;", "magic.resolution"), 1);
    CHECK_EQ(fx_rule_in("app/game.c", "double hz = 6'0.0;", "magic.hz"), 1);
    CHECK_EQ(timing("n = max(a, b);\nint retrace_count = 0;"), 0);
    CHECK_EQ(timing("#include \"retrace.h\"\nn = max(a, b);"), 0);
    CHECK_EQ(timing("n = max(a, b)\n#define R retrace\n;"), 0);
}

static void test_timing_accepts_lookalikes(void) {
    const char *fine[] = {"int a = 3200;",          "int a = 1920000;",
                          "float a = 0.240f;",      "float a = 160.0f;",
                          "float a = 600.0f;",      "float a = 30.5f;",
                          "double a = 60.25;",      "unsigned a = 0x240;",
                          "int a = x1080;",         "float a = 11.333f;",
                          "int retrace_count = 0;", "// 60.0 and 1920\nint a = 1;",
                          "/* 1080 */ int a = 1;",  "const char *s = \"1920x1080 at 60.0\";",
                          "char c = '6';",          "double dt = motech_engine_fixed_dt(e);"};
    for (size_t i = 0; i < sizeof fine / sizeof fine[0]; i++) {
        CHECK_EQ(timing(fine[i]), 0);
    }
}

static void test_timing_reports_the_line(void) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "app/a.c", "int ok = 1;\nint w = 1920;\n");
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CFG_BASE, &tree);
    int seen = 0;
    for (size_t i = 0; i < found.count; i++) {
        const GdFinding *item = gd_vec_at(&found, i);
        if (strcmp(item->rule, "magic.resolution") == 0) {
            CHECK_EQ(item->line, 2);
            CHECK_STR(item->path, "app/a.c");
            seen++;
        }
    }
    CHECK_EQ(seen, 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

static void test_timing_exemptions(void) {
    const char *own = "/* motech:cartridge-boundary */\nint w = 320;\ndouble hz = 60.0;\n";
    CHECK_EQ(timing(own), 0);
    const char *paths[] = {"tests/a.c",      "test/a.c",           "fixtures/a.c",  "app/test_a.c",
                           "app/a_test.c",   "app/deep/tests/a.c", ".git/a.c",      "build/a.c",
                           "build-asan/a.c", "third_party/a.c",    "docs/readme.md"};
    GdTree tree = gd_tree_make();
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; i++) {
        fx_add(&tree, paths[i], "int w = 1920;\n");
    }
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CFG_BASE "skip_dirs = third_party\n", &tree);
    CHECK_EQ(fx_count(&found, "magic.resolution"), 0);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    CHECK_EQ(fx_rule_in("include/g.h", "#define W 640\n", "magic.resolution"), 1);
    CHECK_EQ(fx_rule_in("app/g.cpp", "int w = 640;\n", "magic.resolution"), 0);
}

static void test_cpp_profile_lints_cpp_files(void) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "app/g.cpp", "int w = 640;\n");
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CHECKS FX_LIMITS
                         "root = .\nprofile = cpp\nboundary_marker = m\nbaseline = base.txt\n"
                         "clean_dirs = src\n",
                         &tree);
    CHECK_EQ(fx_count(&found, "magic.resolution"), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

static void test_c23_bans(void) {
    CHECK_EQ(fx_rule_in("src/core/a.c", "void f(char *d) {\n    strcpy(d, \"x\");\n}\n",
                        "c23.banned-api"),
             1);
    CHECK_EQ(
        fx_rule_in("src/core/a.c", "void f(void) {\n    g(\"strcpy(\");\n}\n", "c23.banned-api"),
        1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "/* strcpy(a, b); */\nint x;\n", "c23.banned-api"), 0);
    CHECK_EQ(
        fx_rule_in("include/motech/a.h",
                   "#ifndef MOTECH_A_H\n#define MOTECH_A_H\nint atoi(const char *s);\n#endif\n",
                   "c23.banned-api"),
        1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "int x __attribute__((unused));\n", "c23.no-compiler-ext"),
             1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "#pragma once\n", "c23.no-compiler-ext"), 1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "// TODO later\nint x;\n", "c23.no-todo-placeholder"), 1);
    CHECK_EQ(fx_rule_in("tests/t.c", "// NOLINT\nint x;\n", "c23.no-warning-suppression"), 1);
    CHECK_EQ(fx_rule_in("tests/t.c", "#pragma GCC diagnostic ignored \"-Wall\"\n",
                        "c23.no-warning-suppression"),
             1);
    CHECK_EQ(
        fx_rule_in("src/core/a.c", "void f(void) {\n    puts(\"x\");\n}\n", "c23.no-stdio-leak"),
        1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "void f(void) {\n    fprintf(stderr, \"x\");\n}\n",
                        "c23.no-stdio-leak"),
             1);
}

static void test_inline_and_line_directive(void) {
    const char *rule = "c23.no-compiler-ext";
    CHECK_EQ(fx_rule_in("src/core/a.c", "static __inline__ int motech_f(void);\n", rule), 1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "#line 7 \"other.c\"\n", rule), 1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "  #  line 7\n", rule), 1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "static inline int line(void);\n// #line 7\n", rule), 0);
}

static void test_cmake_warning_suppression(void) {
    const char *rule = "c23.no-warning-suppression";
    CHECK_EQ(fx_rule_in("CMakeLists.txt", "target_compile_options(a PRIVATE -w -O2)\n", rule), 1);
    CHECK_EQ(fx_rule_in("cmake/a.cmake", "set(F \"${F} -w\")\n", rule), 1);
    CHECK_EQ(fx_rule_in("x/CMakeLists.txt", "add_compile_options($<$<CONFIG:Debug>:-w>)\n", rule),
             1);
    CHECK_EQ(
        fx_rule_in("CMakeLists.txt", "add_compile_options(-Wno-error -Wno-error=shadow)\n", rule),
        2);
    CHECK_EQ(fx_rule_in("CMakeLists.txt", "set(T \"a # b\" -w)\n", rule), 1);
    CHECK_EQ(
        fx_rule_in("CMakeLists.txt", "# -w\n#[[\n -w\n]]\nset(a -Wall -Wno-unused -wd1)\n", rule),
        0);
}

static int banned_count(const char *cfg, const char *code, const char *rule) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/core/a.c", code);
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(cfg, &tree);
    int count = fx_count(&found, rule);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return count;
}

static void test_banned_includes(void) {
    const char *cfg = FX_CFG_BASE "banned_includes = random\nbanned_calls = random\n";
    CHECK_EQ(banned_count(cfg, "#include <random>\n", "c23.banned-include"), 1);
    CHECK_EQ(banned_count(cfg, "#include <stdlib.h>\n", "c23.banned-include"), 0);
    CHECK_EQ(banned_count(FX_CFG_BASE, "#include <random>\n", "c23.banned-include"), 0);
    CHECK_EQ(banned_count(cfg, "void f(void) {\n    (void)random();\n}\n", "c23.banned-api"), 1);
}

static void test_cpp_profile_drops_only_pragma_once(void) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/a.hpp", "#pragma once\nint x __attribute__((unused));\n");
    fx_add(&tree, "base.txt", "");
    GdVec found = gd_vec_make(sizeof(GdFinding));
    const char *cfg =
        FX_CHECKS FX_LIMITS "root = .\nprofile = cpp\nboundary_marker = m\nbaseline = base.txt\n"
                            "clean_dirs = src\nsource_dirs = src\nsymbol_prefix = p_\n"
                            "banned_calls = strcpy\nstdio_calls = puts\n";
    found = fx_run(cfg, &tree);
    CHECK_EQ(fx_count(&found, "c23.no-compiler-ext"), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

static void test_os_isolation_and_symbols(void) {
    CHECK_EQ(fx_rule_in("src/core/a.c", "#include <unistd.h>\n", "os.agnostic-core"), 1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "#include <sys/stat.h>\n", "os.agnostic-core"), 1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "#include <stdio.h>\n", "os.agnostic-core"), 0);
    CHECK_EQ(fx_rule_in("src/core/fs.c", "#include <unistd.h>\n", "os.agnostic-core"), 0);
    CHECK_EQ(fx_rule_in("src/core/a.c", "#ifdef _WIN32\n#endif\n", "os.no-platform-ifdef"), 1);
    CHECK_EQ(
        fx_rule_in("src/core/a.c", "int helper(void) {\n    return 1;\n}\n", "api.symbol-prefix"),
        1);
    CHECK_EQ(fx_rule_in("src/core/a.c", "int motech_helper(void) {\n    return 1;\n}\n",
                        "api.symbol-prefix"),
             0);
    CHECK_EQ(fx_rule_in("src/core/a.c", "static int helper(void) {\n    return 1;\n}\n",
                        "api.symbol-prefix"),
             0);
}

static void test_bounds_and_header_guard(void) {
    CHECK_EQ(fx_rule_in("include/motech/a.h", "#ifndef WRONG_H\n#define WRONG_H\n#endif\n",
                        "c23.header-guard"),
             1);
    CHECK_EQ(fx_rule_in("include/motech/a.h", "#ifndef MOTECH_A_H\n#define MOTECH_A_H\n#endif\n",
                        "c23.header-guard"),
             0);
    char big[16384] = "#ifndef MOTECH_A_H\n#define MOTECH_A_H\n";
    for (int i = 0; i < 400; i++) {
        test_append(big, sizeof big, "int x;\n");
    }
    CHECK_EQ(fx_rule_in("include/motech/a.h", big, "size.header-bound"), 1);
    char *source = gd_xalloc(16384);
    source[0] = '\0';
    for (int i = 0; i < 1051; i++) {
        test_append(source, 16384, "int x;\n");
    }
    CHECK_EQ(fx_rule_in("src/core/a.c", source, "size.source-bound"), 1);
    free(source);
}

/* Config with a module graph, shared by the graph tests. */
#define FX_CFG_GRAPH                                                                               \
    FX_CFG_BASE "include_root = include\n"                                                         \
                "include_prefix = motech/\n"                                                       \
                "cmake_file = CMakeLists.txt\n"                                                    \
                "cmake_prefix = motech_\n"                                                         \
                "module = low\n"                                                                   \
                "module = high low\n"                                                              \
                "header = motech/low.h low\n"                                                      \
                "header = motech/high.h high\n"                                                    \
                "source = src/low/low.c low\n"                                                     \
                "source = src/high/high.c high\n"

static int graph_rule(const char *low_src, const char *rule) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "include/motech/low.h", "#ifndef MOTECH_LOW_H\n#define MOTECH_LOW_H\n#endif\n");
    fx_add(&tree, "include/motech/high.h",
           "#ifndef MOTECH_HIGH_H\n#define MOTECH_HIGH_H\n#endif\n");
    fx_add(&tree, "src/low/low.c", low_src);
    fx_add(&tree, "src/high/high.c", "#include \"motech/low.h\"\n");
    fx_add(&tree, "CMakeLists.txt",
           "target_link_libraries(motech_low PUBLIC motech_high)\n"
           "target_link_libraries(motech_high PUBLIC motech_low m)\n");
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CFG_GRAPH, &tree);
    int count = fx_count(&found, rule);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return count;
}

/* Counts the refused links of a build file alone. */
static int link_count(const char *cmake) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "CMakeLists.txt", cmake);
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CFG_GRAPH, &tree);
    int count = fx_count(&found, "graph.cmake-forbidden-link");
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return count;
}

static void test_link_calls_over_lines(void) {
    CHECK_EQ(link_count("\ntarget_link_libraries(motech_low PUBLIC m\n"
                        "    PRIVATE motech_high)\n"),
             1);
    CHECK_EQ(link_count("target_link_libraries(motech_low\n  # (a note)\n  PUBLIC motech_high)\n"),
             1);
    CHECK_EQ(link_count("target_link_libraries(motech_low PUBLIC m # motech_high\n)\n"), 0);
    CHECK_EQ(link_count("# target_link_libraries(motech_low PUBLIC motech_high)\n"), 0);
}

static void test_module_graph(void) {
    CHECK_EQ(graph_rule("#include \"motech/high.h\"\n", "graph.forbidden-edge"), 1);
    CHECK_EQ(graph_rule("#include \"motech/low.h\"\n", "graph.forbidden-edge"), 0);
    CHECK_EQ(graph_rule("#include \"motech/nope.h\"\n", "include.unknown-header"), 1);
    CHECK_EQ(graph_rule("#include \"../high/x.h\"\n", "include.no-parent-traversal"), 1);
    CHECK_EQ(graph_rule("", "graph.cmake-forbidden-link"), 1);
    GdTree tree = gd_tree_make();
    fx_add(&tree, "src/low/extra.c", "int x;\n");
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CFG_GRAPH, &tree);
    CHECK_EQ(fx_count(&found, "graph.unclassified"), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    tree = gd_tree_make();
    fx_add(&tree, "base.txt", "");
    found = fx_run(FX_CFG_BASE
                   "module = a b\nmodule = b a\ninclude_root = include\ninclude_prefix = motech/\n",
                   &tree);
    CHECK_EQ(fx_count(&found, "graph.cycle"), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

static void test_cpp_public_headers(void) {
    CHECK_EQ(fx_rule_in("include/motech/a.hpp", "#ifndef WRONG_H\n#define WRONG_H\n#endif\n",
                        "c23.header-guard"),
             1);
    CHECK_EQ(fx_rule_in("include/motech/a.hh", "#ifdef _WIN32\n#endif\n", "os.no-platform-ifdef"),
             1);
    GdTree tree = gd_tree_make();
    fx_add(&tree, "include/motech/low.hpp", "#include \"motech/high.h\"\n");
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CFG_GRAPH "header = motech/low.hpp low\n", &tree);
    CHECK_EQ(fx_count(&found, "graph.forbidden-edge"), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    /* a docblock in a C++ header documents the definition in its source */
    tree = gd_tree_make();
    fx_add(&tree, "src/a.hpp", "/** Does a useful thing now. */\nint p_a(void);\n");
    fx_add(&tree, "src/a.cpp", "int p_a(void) {\n    return 1;\n}\n");
    fx_add(&tree, "base.txt", "");
    found = fx_run(FX_CHECKS FX_LIMITS
                   "root = .\nprofile = cpp\nboundary_marker = m\nbaseline = base.txt\n"
                   "clean_dirs = src\n",
                   &tree);
    CHECK_EQ(fx_count(&found, "clean.undocumented"), 0);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

static void test_public_hygiene(void) {
    const char *cfg =
        FX_CFG_BASE "hygiene_dirs = docs\ngame_names = bigname\ngame_exempt = docs/Ok.md\n";
    char leak[128] = "see ruling ";
    test_append(leak, sizeof leak, "42 for why\n");
    GdTree tree = gd_tree_make();
    fx_add(&tree, "docs/A.md", leak);
    fx_add(&tree, "docs/B.md", "Plain text only.\n");
    fx_add(&tree, "docs/C.md", "The BigName game.\n");
    fx_add(&tree, "docs/Ok.md", "The BigName game.\n");
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(cfg, &tree);
    CHECK_EQ(fx_count(&found, "hygiene.clean-public"), 1);
    CHECK_EQ(fx_count(&found, "hygiene.game-agnostic"), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    /* a lookalike earlier in a line never hides a later hit */
    tree = gd_tree_make();
    char twice[64] = "a.mo.";
    test_append(twice, sizeof twice, "internals b.mo.");
    test_append(twice, sizeof twice, "internal\n");
    fx_add(&tree, "docs/A.md", twice);
    fx_add(&tree, "base.txt", "");
    found = fx_run(cfg, &tree);
    CHECK_EQ(fx_count(&found, "hygiene.clean-public"), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    CHECK_EQ(fx_rule_in("tests/t.c", "int xNOLINT; // NOLINT\n", "c23.no-warning-suppression"), 1);
}

/* A file of an in memory tree. */
typedef struct Src {
    const char *path;
    const char *text;
} Src;

/* Checks the folder "lib" of up to two files. Every colocated finding must match the rule prefix.
 */
static void check_colocated(Src first, Src second, const char *rule, int want) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "base.txt", "");
    fx_add(&tree, first.path, first.text);
    if (second.path != nullptr) {
        fx_add(&tree, second.path, second.text);
    }
    GdVec found = fx_run(FX_CFG_BASE "colocated_dirs = lib\n", &tree);
    CHECK_EQ(fx_count_prefix(&found, rule), want);
    CHECK_EQ(fx_count_prefix(&found, "test."), want);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

static void test_colocated_accepts_a_pair(void) {
    const Src unit = {"lib/a.c", "int x;\n"};
    check_colocated(unit, (Src){"lib/a_test.c", "#include \"a.h\"\n"}, "test.", 0);
    check_colocated(unit, (Src){"lib/a_test.c", "  #  include <motech/a.h>\n"}, "test.", 0);
    check_colocated(unit, (Src){"lib/a_test.c", "#include \"a.c\"\n"}, "test.", 0);
    /* A header alone needs no test, yet may have one. */
    check_colocated((Src){"lib/a.h", ""}, (Src){"lib/a_test.c", "#include \"a.h\"\n"}, "test.", 0);
}

static void test_colocated_rejects(void) {
    const Src unit = {"lib/a.c", "int x;\n"};
    const char *const missing = "test.colocated-missing";
    const char *const unlinked = "test.colocated-unlinked";
    check_colocated(unit, (Src){nullptr, nullptr}, missing, 1);
    check_colocated(unit, (Src){"lib/sub/a_test.c", "#include \"a.h\"\n"}, "test.", 2);
    check_colocated((Src){"lib/a_test.c", "#include \"a.h\"\n"}, (Src){nullptr, nullptr},
                    "test.colocated-orphan", 1);
    check_colocated(unit, (Src){"lib/a_test.c", "int y;\n"}, unlinked, 1);
    check_colocated(unit, (Src){"lib/a_test.c", "/*\n#include \"a.h\"\n*/\n"}, unlinked, 1);
    check_colocated(unit, (Src){"lib/a_test.c", "#include \"ba.h\"\n"}, unlinked, 1);
    check_colocated(unit, (Src){"lib/a_test.c", "#include \"a.hxx\"\n"}, unlinked, 1);
    check_colocated((Src){"other/a.c", ""}, (Src){"lib/readme.txt", ""}, "test.colocated-empty", 1);
}

static void test_colocated_cpp_extensions(void) {
    const char *cfg =
        FX_CHECKS FX_LIMITS "root = .\nprofile = cpp\nboundary_marker = m\nbaseline = base.txt\n"
                            "clean_dirs = src\ncolocated_dirs = lib\n";
    const char *const pairs[][3] = {{"lib/a.cc", "lib/a_test.cc", "#include \"a.cc\"\n"},
                                    {"lib/a.cxx", "lib/a_test.cxx", "#include \"a.cxx\"\n"},
                                    {"lib/a.cc", "lib/a_test.cc", "#include \"a.h\"\n"}};
    for (size_t i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
        GdTree tree = gd_tree_make();
        fx_add(&tree, "base.txt", "");
        fx_add(&tree, pairs[i][0], "int x;\n");
        fx_add(&tree, pairs[i][1], pairs[i][2]);
        GdVec found = fx_run(cfg, &tree);
        CHECK_EQ(fx_count_prefix(&found, "test."), 0);
        gd_vec_free(&found);
        gd_tree_free(&tree);
    }
}

static void test_colocated_cpp_headers_need_no_test(void) {
    const char *cfg =
        FX_CHECKS FX_LIMITS "root = .\nprofile = cpp\nboundary_marker = m\nbaseline = base.txt\n"
                            "clean_dirs = src\ncolocated_dirs = lib\n";
    const char *const headers[] = {"lib/b.hh", "lib/b.inl"};
    const char *const includes[] = {"#include \"b.hh\"\n", "#include \"b.inl\"\n"};
    for (size_t i = 0; i < sizeof headers / sizeof headers[0]; i++) {
        /* Alone, and then as a header only unit with a test of its own. */
        for (int tested = 0; tested < 2; tested++) {
            GdTree tree = gd_tree_make();
            fx_add(&tree, "base.txt", "");
            fx_add(&tree, "lib/a.cc", "int x;\n");
            fx_add(&tree, "lib/a_test.cc", "#include \"a.cc\"\n");
            fx_add(&tree, headers[i], "int y;\n");
            if (tested == 1) {
                fx_add(&tree, "lib/b_test.cc", includes[i]);
            }
            GdVec found = fx_run(cfg, &tree);
            CHECK_EQ(fx_count_prefix(&found, "test."), 0);
            gd_vec_free(&found);
            gd_tree_free(&tree);
        }
    }
}

int main(void) {
    test_begin();
    test_colocated_accepts_a_pair();
    test_colocated_rejects();
    test_colocated_cpp_extensions();
    test_colocated_cpp_headers_need_no_test();
    test_timing_rejects_bare_numbers();
    test_timing_reads_whole_statements();
    test_timing_accepts_lookalikes();
    test_timing_reports_the_line();
    test_timing_exemptions();
    test_cpp_profile_lints_cpp_files();
    test_c23_bans();
    test_inline_and_line_directive();
    test_cmake_warning_suppression();
    test_banned_includes();
    test_cpp_profile_drops_only_pragma_once();
    test_os_isolation_and_symbols();
    test_bounds_and_header_guard();
    test_module_graph();
    test_cpp_public_headers();
    test_link_calls_over_lines();
    test_public_hygiene();
    return test_finish();
}
