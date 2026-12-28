#include <stdlib.h>
#include <string.h>

#include "gd_config.h"
#include "gd_parse.h"
#include "gd_paths.h"
#include "gd_text.h"
#include "gd_fixture.h"
#include "test_host.h"

static void test_strip_comments(void) {
    const char *src = "int a; // note\n/* two\nlines */ int b;\nchar *s = \"// kept\";\n";
    char *code = gd_strip_comments(src, strlen(src));
    CHECK(strstr(code, "note") == nullptr);
    CHECK(strstr(code, "lines") == nullptr);
    CHECK(strstr(code, "\"// kept\"") != nullptr);
    CHECK_EQ(gd_count_lines(code, strlen(code)), 4);
    free(code);
}

static void test_blank_literals_and_preprocessor(void) {
    char text[] = "x = \"abc\"; y = 'z';\n#define A 1 \\\n  2\nint k;\n";
    gd_blank_literals(text, strlen(text));
    CHECK(strstr(text, "abc") == nullptr);
    CHECK(strstr(text, "'z'") == nullptr);
    gd_blank_preprocessor(text, strlen(text));
    CHECK(strstr(text, "define") == nullptr);
    CHECK(strstr(text, "int k;") != nullptr);
}

static void test_words_calls_and_numbers(void) {
    GdSpan line = gd_span_of("x = fmaxf (a, b); y = foo_fmaxf(1);");
    CHECK(gd_find_word(line, "fmaxf") < line.len);
    CHECK(gd_find_call(line, "fmaxf") < line.len);
    CHECK_EQ(gd_find_call(gd_span_of("foo_fmaxf(1)"), "fmaxf"), strlen("foo_fmaxf(1)"));
    GdSpan code = gd_span_of("a = 3200 + 0x240 + 1.5e-3f + x1080;");
    size_t pos = 0;
    GdSpan token;
    CHECK(gd_next_number(code, &pos, &token) && gd_span_is(token, "3200"));
    CHECK(gd_next_number(code, &pos, &token) && gd_span_is(token, "0x240"));
    CHECK(gd_next_number(code, &pos, &token) && gd_span_is(token, "1.5e-3f"));
    CHECK(!gd_next_number(code, &pos, &token));
}

static void test_next_piece_walks_every_place(void) {
    GdSpan code = gd_span_of("aaa long_aaa aaa");
    size_t pos = 0;
    size_t at = 0;
    size_t places = 0;
    while (gd_next_text(code, &pos, "aa", &at)) {
        places++;
    }
    CHECK_EQ(places, 6u);
    CHECK_EQ(at, code.len - 2);
    pos = 0;
    CHECK(gd_next_whole_word(code, &pos, "aaa", &at) && at == 0);
    CHECK(gd_next_whole_word(code, &pos, "aaa", &at) && at == code.len - 3);
    CHECK(!gd_next_whole_word(code, &pos, "aaa", &at));
    pos = code.len;
    CHECK(!gd_next_text(code, &pos, "a", &at));
}

static void test_lines_and_directives(void) {
    const char *text = "one\ntwo\nthree";
    GdLines lines = gd_lines_build(text, strlen(text));
    CHECK_EQ(gd_lines_of(&lines, 0), 1);
    CHECK_EQ(gd_lines_of(&lines, 4), 2);
    CHECK_EQ(gd_lines_of(&lines, 9), 3);
    gd_lines_free(&lines);
    GdSpan word;
    GdSpan rest;
    CHECK(gd_directive(gd_span_of("  #  include <a.h>"), &word, &rest));
    CHECK(gd_span_is(word, "include") && gd_span_is(rest, "<a.h>"));
    CHECK(!gd_directive(gd_span_of("int x;"), &word, &rest));
}

static void test_paths(void) {
    char out[GD_PATH_CAP];
    gd_normpath("a/./b/../c/d.md", out, sizeof out);
    CHECK_STR(out, "a/c/d.md");
    gd_relpath("src/core", "Home.md", out, sizeof out);
    CHECK_STR(out, "../../Home.md");
    gd_relpath("src/core", "src/core/cvar.md", out, sizeof out);
    CHECK_STR(out, "cvar.md");
    gd_relpath("src/core", "src/pack/vfs.md", out, sizeof out);
    CHECK_STR(out, "../pack/vfs.md");
    char deep[GD_PATH_CAP] = "";
    for (int i = 0; i < 60; i++) {
        test_append(deep, sizeof deep, "a/../");
    }
    test_append(deep, sizeof deep, "end.md");
    gd_normpath(deep, out, sizeof out);
    CHECK_STR(out, "end.md");
    gd_stem("a/b/test_x.c", out, sizeof out);
    CHECK_STR(out, "test_x");
    CHECK(gd_is_fixture("tests/a.c") && gd_is_fixture("src/test_a.c") &&
          gd_is_fixture("src/a_test.c"));
    CHECK(gd_is_fixture("src/deep/fixtures/a.c") && !gd_is_fixture("src/game.c"));
    GdVec skip = gd_list_make();
    gd_list_add(&skip, "third_party");
    CHECK(gd_is_skipped(".git/a.c", &skip) && gd_is_skipped("build-asan/a.c", &skip));
    CHECK(gd_is_skipped("third_party/a.c", &skip) && !gd_is_skipped("src/a.c", &skip));
    gd_list_free(&skip);
}

static void test_config_fails_fast(void) {
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    CHECK(!gd_config_parse(&cfg, "t.cfg", "profile = c23\nbogus = 1\n", &found));
    CHECK(found.count >= 2);
    gd_config_free(&cfg);
    gd_vec_free(&found);
    found = gd_vec_make(sizeof(GdFinding));
    CHECK(!gd_config_parse(&cfg, "t.cfg", FX_CFG_BASE "profile = cpp\n", &found));
    gd_config_free(&cfg);
    gd_vec_free(&found);
    found = gd_vec_make(sizeof(GdFinding));
    CHECK(!gd_config_parse(&cfg, "t.cfg", "root = .\nprofile = rust\n", &found));
    gd_config_free(&cfg);
    gd_vec_free(&found);
    found = gd_vec_make(sizeof(GdFinding));
    CHECK(gd_config_parse(&cfg, "t.cfg", FX_CFG_BASE, &found));
    CHECK(!gd_cfg_cpp(&cfg) && found.count == 0);
    gd_config_free(&cfg);
    gd_vec_free(&found);
}

static void test_config_needs_partner_keys(void) {
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    const char *text = "root = .\nprofile = c23\nboundary_marker = m\nbaseline = b\n"
                       "clean_dirs = src\nheader_dirs = include\nchecks = clean\n" FX_LIMITS;
    CHECK(!gd_config_parse(&cfg, "t.cfg", text, &found));
    CHECK(found.count == 1);
    gd_config_free(&cfg);
    gd_vec_free(&found);
}

/* A folder value that can match no file of the tree would switch its check off. */
static void test_config_refuses_unmatchable_folders(void) {
    const char *const bad[] = {"hygiene_dirs = docs/\n",
                               "colocated_dirs = ./lib\n",
                               "env_allow = /src/a.c\n",
                               "plugin_dir = .\n",
                               "hygiene_files = ./README.md\n",
                               "plugin_dir = plugins  # x\n",
                               "cmake_file = ./CMakeLists.txt\ncmake_prefix = m_\n"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        GdVec found = gd_vec_make(sizeof(GdFinding));
        GdConfig cfg;
        char text[1024] = FX_CFG_BASE "include_prefix = motech/\nheader = a b\n";
        test_append(text, sizeof text, bad[i]);
        CHECK(!gd_config_parse(&cfg, "t.cfg", text, &found));
        CHECK_EQ((int)found.count, 1);
        gd_config_free(&cfg);
        gd_vec_free(&found);
    }
}

static void test_prefixed_literals_and_attributes(void) {
    char text[] = "a = L'{'; b = u8'}'; c = 1'000; d = '{';";
    gd_blank_literals(text, strlen(text));
    CHECK(strchr(text, '{') == nullptr && strchr(text, '}') == nullptr);
    CHECK(strstr(text, "1'000") != nullptr);
    const char *code = "[[deprecated(\"old\")]] struct S {\n    int a;\n};\n";
    GdParsed parsed;
    gd_parse(&parsed, "src/a.c", code, strlen(code));
    CHECK_EQ(parsed.funcs.count, 0u);
    CHECK_EQ(parsed.aggs.count, 1u);
    gd_parsed_free(&parsed);
}

/* A game name is matched whatever its case, and a NUL byte hides nothing after it. */
static void test_hygiene_sees_every_byte(void) {
    static const char text[] = "a\0\nzzgame\n";
    const char *const names[] = {"game_names = zzgame\n", "game_names = ZzGame\n"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        char cfg[1024] = FX_CFG_BASE "hygiene_dirs = docs\n";
        test_append(cfg, sizeof cfg, names[i]);
        GdTree tree = gd_tree_make();
        fx_add(&tree, "base.txt", "");
        gd_tree_add(&tree, "docs/a.txt", text, sizeof text - 1);
        GdVec found = fx_run(cfg, &tree);
        CHECK_EQ(fx_count(&found, "hygiene.game-agnostic"), 1);
        gd_vec_free(&found);
        gd_tree_free(&tree);
    }
}

/* Only the header of an enum or of a constant table exempts the numbers in its braces. */
static void test_magic_number_exemption(void) {
    const char *const rule = "clean.magic-number";
    CHECK_EQ(fx_rule_in("src/a.c", "static void f(enum E e) {\n    g(e, 37);\n}\n", rule), 1);
    CHECK_EQ(fx_rule_in("src/a.c",
                        "static void f(void) {\n    while ((c = n((const char *)p)) != 0) {\n"
                        "        g(37);\n    }\n}\n",
                        rule),
             1);
    CHECK_EQ(fx_rule_in("src/a.c", "enum E : unsigned { A = 37 };\n", rule), 0);
    CHECK_EQ(fx_rule_in("src/a.c", "static const int T[] = {37, 38};\n", rule), 0);
}

/* The digits that end a name are no number compared with a retrace count. */
static void test_retrace_compare_needs_a_number(void) {
    const char *const rule = "magic.hz";
    CHECK_EQ(fx_rule_in("src/a.c", "int f(void) {\n    return bits32 < retraces;\n}\n", rule), 0);
    CHECK_EQ(fx_rule_in("src/a.c", "int f(void) {\n    return 10 < retraces;\n}\n", rule), 1);
}

/* A long unit name is not cut, so its test beside it is found. */
static void test_colocated_long_names(void) {
    char stem[101];
    memset(stem, 'a', sizeof stem - 1);
    stem[sizeof stem - 1] = '\0';
    char unit[160];
    char beside[160];
    char body[160];
    test_format(unit, sizeof unit, "tests/harness/%s.c", stem);
    test_format(beside, sizeof beside, "tests/harness/%s_test.c", stem);
    test_format(body, sizeof body, "#include \"%s.c\"\n", stem);
    GdTree tree = gd_tree_make();
    fx_add(&tree, "base.txt", "");
    fx_add(&tree, unit, "");
    fx_add(&tree, beside, body);
    GdVec found = fx_run(FX_CFG_BASE "colocated_dirs = tests/harness\n", &tree);
    CHECK_EQ(fx_count_prefix(&found, "test.colocated"), 0);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

int main(void) {
    test_begin();
    test_hygiene_sees_every_byte();
    test_magic_number_exemption();
    test_retrace_compare_needs_a_number();
    test_colocated_long_names();
    test_prefixed_literals_and_attributes();
    test_strip_comments();
    test_blank_literals_and_preprocessor();
    test_words_calls_and_numbers();
    test_next_piece_walks_every_place();
    test_lines_and_directives();
    test_paths();
    test_config_fails_fast();
    test_config_needs_partner_keys();
    test_config_refuses_unmatchable_folders();
    return test_finish();
}
