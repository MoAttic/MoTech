#include "gd_fixture.h"
#include "gd_text.h"

/* The boundary between the engine and a game: names of games and features of one game. Every tree
 * is in memory and the names are made up. */

#define FEATURE "boundary.game-feature"
#define NAME "hygiene.game-agnostic"
#define GENRE "boundary.genre-word"

/* The guard of this tree reads this file too, so the genre word of the fixtures is spelled in two
 * halves and no identifier or literal here holds it whole. */
#define WORD                                                                                       \
    "wea"                                                                                          \
    "pon"
#define UPPER                                                                                      \
    "WEA"                                                                                          \
    "PON"

/* An engine contract module and an optional module, each with one header and one source. */
static const char *const GENRE_CFG = FX_CFG_CORE "checks = boundary.genre-word\n" FX_ENGINE
                                                 "include_root = include\n"
                                                 "include_prefix = motech/\n"
                                                 "module = contracts\n"
                                                 "module = arms contracts\n"
                                                 "header = motech/rig.h contracts\n"
                                                 "header = motech/kit.h arms\n"
                                                 "source = src/rig.c contracts\n"
                                                 "source = src/kit.c arms\n"
                                                 "genre_words = " WORD "\n"
                                                 "genre_modules = arms\n";

/* Runs the genre config over one file and counts the findings of the genre rule. */
static int genre(const char *path, const char *code) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, path, code);
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(GENRE_CFG, &tree);
    int refusals = fx_count(&found, GENRE);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return refusals;
}

static const char *const CFG = FX_CFG_BASE "hygiene_dirs = src\n"
                                           "game_names = bigname\n"
                                           "game_features = splat zapshadow\n";

/* Runs the config over one file and an accepted debt, and counts one rule. */
static int count_with(const char *path, const char *code, const char *debt, const char *rule) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, path, code);
    fx_add(&tree, "base.txt", debt);
    GdVec found = fx_run(CFG, &tree);
    int count = fx_count(&found, rule);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return count;
}

/* Runs the config over one file without debt and counts one rule. */
static int count(const char *path, const char *code, const char *rule) {
    return count_with(path, code, "", rule);
}

/* True when the text holds the name as a part of its own. */
static bool has_part(const char *text, const char *name) {
    return gd_find_part(gd_span_of(text), name) < strlen(text);
}

static void test_part_in_camel_case(void) {
    CHECK(has_part("MoTechSplatLimits", "splat"));
}

static void test_part_in_snake_case(void) {
    CHECK(has_part("motech_splat_spawn", "splat"));
}

static void test_part_in_upper_case(void) {
    CHECK(has_part("MOTECH_SPLAT_H", "splat"));
}

static void test_part_after_an_acronym(void) {
    CHECK(has_part("GPUSplat", "splat"));
}

static void test_part_before_a_number(void) {
    CHECK(has_part("BigName2000", "bigname"));
}

static void test_part_over_two_words(void) {
    CHECK(has_part("draw_big_name_menu", "bigname"));
}

static void test_part_as_a_plural(void) {
    CHECK(has_part("MAX_SPLATS", "splat"));
}

static void test_part_before_a_capital_s(void) {
    CHECK(has_part("SplatSplit", "splat"));
}

static void test_part_is_no_start_of_a_word(void) {
    CHECK(!has_part("splatter", "splat"));
}

static void test_part_is_no_start_of_an_upper_case_word(void) {
    CHECK(!has_part("SPLATTER", "splat"));
}

static void test_part_is_no_end_of_a_word(void) {
    CHECK(!has_part("unsplat", "splat"));
}

static void test_game_name_in_an_identifier(void) {
    CHECK_EQ(count("src/a.c", "int motech_big_name_mode;\n", NAME), 1);
}

static void test_game_name_in_a_path(void) {
    CHECK_EQ(count("src/bigname_menu.c", "int a;\n", NAME), 1);
}

static void test_game_name_in_a_comment(void) {
    CHECK_EQ(count("src/a.c", "/* as BigNameMenu does */\n", NAME), 1);
}

static void test_feature_in_a_function(void) {
    CHECK_EQ(count("src/a.c", "void motech_splat_cut(void);\n", FEATURE), 1);
}

static void test_feature_in_a_file_name(void) {
    CHECK_EQ(count("src/zap_shadow.c", "int a;\n", FEATURE), 1);
}

static void test_feature_in_an_include(void) {
    CHECK_EQ(count("tests/t.c", "#include \"motech/splat.h\"\n", FEATURE), 1);
}

static void test_feature_in_a_text(void) {
    CHECK_EQ(count("src/a.c", "const char *k = \"r_zapShadow\";\n", FEATURE), 1);
}

static void test_feature_in_a_shader(void) {
    CHECK_EQ(count("src/light.glsl", "float zap_shadow(vec3 p);\n", FEATURE), 1);
}

static void test_feature_in_a_cpp_file_of_the_c_profile(void) {
    CHECK_EQ(count("src/a.cpp", "int zapShadow = 0;\n", FEATURE), 1);
}

static void test_feature_in_a_build_file(void) {
    CHECK_EQ(count("CMakeLists.txt", "add_library(m splat.c)\n", FEATURE), 1);
}

static void test_feature_in_a_comment_passes(void) {
    CHECK_EQ(count("src/a.c", "/* no splat here */\nint a;\n", FEATURE), 0);
}

static void test_generic_shadow_code_passes(void) {
    CHECK_EQ(count("src/shadow.c", "int motech_shadow_plan(int zap);\n", FEATURE), 0);
}

static void test_feature_outside_the_engine_passes(void) {
    CHECK_EQ(count("game/splat.c", "int splat;\n", FEATURE), 0);
}

static void test_one_identifier_counts_once(void) {
    CHECK_EQ(count("src/a.c", "int splat;\nint b = splat + splat;\n", FEATURE), 1);
}

static void test_old_debt_is_accepted(void) {
    CHECK_EQ(count_with("src/a.c", "int splat;\n", FEATURE " src/a.c 1\n", FEATURE), 0);
}

static void test_old_debt_never_grows(void) {
    const char *code = "int splat;\nint splat_cut;\n";
    CHECK_EQ(count_with("src/a.c", code, FEATURE " src/a.c 1\n", FEATURE), 2);
}

static void test_paid_debt_leaves_the_baseline(void) {
    const char *debt = FEATURE " src/a.c 1\n";
    CHECK_EQ(count_with("src/a.c", "int a;\n", debt, "clean.baseline-stale"), 1);
}

/* Counts the config findings of one more line. */
static int refused(const char *line) {
    char cfg[1024] = FX_CFG_BASE;
    test_append(cfg, sizeof cfg, line);
    GdTree tree = gd_tree_make();
    GdVec found = fx_run(cfg, &tree);
    int refusals = fx_count(&found, "config.invalid");
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return refusals;
}

static void test_a_feature_with_a_separator_is_refused(void) {
    CHECK_EQ(refused("game_features = zap_shadow\n"), 1);
}

static void test_a_game_name_with_a_separator_is_refused(void) {
    CHECK_EQ(refused("game_names = big-name\n"), 1);
}

static void test_genre_word_in_a_contract_header(void) {
    CHECK_EQ(genre("include/motech/rig.h", "int MOTECH_TAG_" UPPER ";\n"), 1);
}

static void test_genre_word_in_an_optional_module_passes(void) {
    CHECK_EQ(genre("include/motech/kit.h", "int MOTECH_TAG_" UPPER ";\n"), 0);
    CHECK_EQ(genre("src/kit.c", "int motech_" WORD "_count;\n"), 0);
}

static void test_genre_word_in_a_contract_source(void) {
    CHECK_EQ(genre("src/rig.c", "const char *k = \"" WORD "s\";\n"), 1);
}

static void test_genre_word_in_a_file_name(void) {
    CHECK_EQ(genre("src/" WORD "_list.c", "int a;\n"), 1);
}

static void test_genre_word_in_a_comment_passes(void) {
    CHECK_EQ(genre("include/motech/rig.h", "/* such as a " WORD " */\nint a;\n"), 0);
}

static void test_genre_word_in_a_schema_key(void) {
    const char *schema = "{\"properties\": {\"" WORD "s\" : {\"type\": \"array\"}}}\n";
    CHECK_EQ(genre("schemas/a.schema.json", schema), 1);
}

static void test_genre_word_in_a_schema_text_passes(void) {
    const char *schema =
        "{\"description\": \"a \\\"" WORD "\\\" list\", \"title\": \"" WORD "\"}\n";
    CHECK_EQ(genre("schemas/a.schema.json", schema), 0);
}

static void test_an_undeclared_genre_module_is_refused(void) {
    CHECK_EQ(refused("include_root = include\ninclude_prefix = motech/\n"
                     "module = contracts\ngenre_words = zqgenre\ngenre_modules = nowhere\n"),
             1);
}

int main(void) {
    test_begin();
    test_genre_word_in_a_contract_header();
    test_genre_word_in_an_optional_module_passes();
    test_genre_word_in_a_contract_source();
    test_genre_word_in_a_file_name();
    test_genre_word_in_a_comment_passes();
    test_genre_word_in_a_schema_key();
    test_genre_word_in_a_schema_text_passes();
    test_an_undeclared_genre_module_is_refused();
    test_part_in_camel_case();
    test_part_in_snake_case();
    test_part_in_upper_case();
    test_part_after_an_acronym();
    test_part_before_a_number();
    test_part_over_two_words();
    test_part_as_a_plural();
    test_part_before_a_capital_s();
    test_part_is_no_start_of_a_word();
    test_part_is_no_start_of_an_upper_case_word();
    test_part_is_no_end_of_a_word();
    test_game_name_in_an_identifier();
    test_game_name_in_a_path();
    test_game_name_in_a_comment();
    test_feature_in_a_function();
    test_feature_in_a_file_name();
    test_feature_in_an_include();
    test_feature_in_a_text();
    test_feature_in_a_shader();
    test_feature_in_a_cpp_file_of_the_c_profile();
    test_feature_in_a_build_file();
    test_feature_in_a_comment_passes();
    test_generic_shadow_code_passes();
    test_feature_outside_the_engine_passes();
    test_one_identifier_counts_once();
    test_old_debt_is_accepted();
    test_old_debt_never_grows();
    test_paid_debt_leaves_the_baseline();
    test_a_feature_with_a_separator_is_refused();
    test_a_game_name_with_a_separator_is_refused();
    return test_finish();
}
