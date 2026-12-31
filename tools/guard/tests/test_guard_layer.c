#include "gd_fixture.h"

/* The one way street from original code to a port to the engine, seen from both ends. Every tree is
 * in memory and the names are made up. */

#define PORT_ID "boundary.port-identifier"
#define ALIAS "boundary.engine-alias"
#define DEFINITION "boundary.engine-definition"
#define CONSOLE "hygiene.console-agnostic"

static const char *const ENGINE = FX_CFG_BASE "hygiene_dirs = src docs\n"
                                              "console_exempt = src/pads src/pad.c\n";

static const char *const PORT = FX_CFG_CORE "checks = boundary\n"
                                            "layer = port\n"
                                            "engine_prefixes = eng_ Eng ENG_\n";

/* Runs a config over one file and counts one rule. */
static int count(const char *cfg, const char *path, const char *code, const char *rule) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, path, code);
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(cfg, &tree);
    int hits = fx_count(&found, rule) + fx_count(&found, "config.invalid");
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return hits;
}

/* Counts the port identifiers of one engine source. */
static int ports(const char *code) {
    return count(ENGINE, "src/a.c", code, PORT_ID);
}

/* Counts the engine aliases of one port source. */
static int aliases(const char *code) {
    return count(PORT, "src/a.c", code, ALIAS);
}

/* Counts the engine definitions of one port source. */
static int definitions(const char *code) {
    return count(PORT, "src/a.c", code, DEFINITION);
}

static void test_console_names(void) {
    CHECK_EQ(count(ENGINE, "src/a.c", "/* as on the ZqBox */\n", CONSOLE), 1);
    CHECK_EQ(count(ENGINE, "docs/a.md", "The zq_box did it.\n", CONSOLE), 1);
    CHECK_EQ(count(ENGINE, "src/zqbox.c", "int a;\n", CONSOLE), 1);
    CHECK_EQ(count(ENGINE, "src/a.c", "int zqboxer;\n", CONSOLE), 0);
}

static void test_console_names_of_controllers_pass(void) {
    CHECK_EQ(count(ENGINE, "src/pad.c", "int zqbox;\n", CONSOLE), 0);
    CHECK_EQ(count(ENGINE, "src/pads/a.c", "int zqbox;\n", CONSOLE), 0);
}

static void test_port_prefixes(void) {
    CHECK_EQ(ports("int zq_step(void);\n"), 1);
    CHECK_EQ(ports("int zqxStart(void);\n"), 1);
    CHECK_EQ(ports("const char *k = \"zq_step\";\n"), 1);
    CHECK_EQ(count(ENGINE, "CMakeLists.txt", "add_library(zq_core a.c)\n", PORT_ID), 1);
}

static void test_words_that_only_start_alike_pass(void) {
    CHECK_EQ(ports("int zqxylophone;\nint my_zq_step;\nint zqx;\n"), 0);
    CHECK_EQ(ports("/* zq_step came first */\nint a;\n"), 0);
}

static void test_names_of_original_addresses(void) {
    CHECK_EQ(ports("void motech_run_"
                   "80012345(void);\n"),
             1);
    CHECK_EQ(ports("int table_"
                   "0010ABCD;\n"),
             1);
    CHECK_EQ(ports("int day_20261230;\nint mask = 0x80012345;\nint part_8001234;\n"), 0);
}

static void test_a_port_may_use_its_own_prefix(void) {
    CHECK_EQ(count(PORT, "src/a.c", "int zq_step(void);\n", PORT_ID), 0);
}

static void test_a_macro_that_renames(void) {
    CHECK_EQ(aliases("#define Draw eng_draw\n"), 1);
    CHECK_EQ(aliases("#define LIMIT (ENG_LIMIT)\n"), 1);
    CHECK_EQ(aliases("#define Draw(a, b) \\\n    eng_draw(a, b)\n"), 1);
    CHECK_EQ(aliases("#define Draw(a) (eng_draw(a))"), 1);
}

static void test_a_macro_with_work_passes(void) {
    CHECK_EQ(aliases("#define LIMIT (ENG_LIMIT / 2)\n"), 0);
    CHECK_EQ(aliases("#define Draw(a) eng_draw(a, 1)\n"), 0);
    CHECK_EQ(aliases("#define DRAWS\nint eng_count;\n"), 0);
    CHECK_EQ(aliases("#define Draw(a) \\\n    eng_draw(a); \\\n    flush()\n"), 0);
}

static void test_a_type_that_renames(void) {
    CHECK_EQ(aliases("typedef EngBody Body;\n"), 1);
    CHECK_EQ(aliases("typedef const struct EngBody Body;\n"), 1);
    CHECK_EQ(count(PORT, "src/a.h", "using Body = ::EngBody;\n", ALIAS), 1);
}

static void test_a_type_with_its_own_shape_passes(void) {
    CHECK_EQ(aliases("typedef struct EngBody EngBody;\n"), 0);
    CHECK_EQ(aliases("typedef struct Body { EngBody body; int team; } Body;\n"), 0);
    CHECK_EQ(aliases("typedef int (*Step)(EngBody *body);\n"), 0);
    CHECK_EQ(aliases("using BodyPtr = std::unique_ptr<EngBody>;\n"), 0);
}

static void test_a_function_that_renames(void) {
    CHECK_EQ(aliases("int Body_Step(Body *b, float dt[2]) {\n    return eng_step(b, dt);\n}\n"), 1);
    CHECK_EQ(aliases("static void Body_Stop(void) {\n    eng_stop();\n}\n"), 1);
}

static void test_a_function_with_work_passes(void) {
    CHECK_EQ(aliases("int Step(Body *b, int t) {\n    return eng_step(b, t * 2);\n}\n"), 0);
    CHECK_EQ(aliases("int Step(int a, int b) {\n    return eng_step(b, a);\n}\n"), 0);
    CHECK_EQ(aliases("int Step(int a) {\n    count++;\n    return eng_step(a);\n}\n"), 0);
    CHECK_EQ(aliases("int Step(int a) {\n    return eng_step(a) == ENG_OK;\n}\n"), 0);
    CHECK_EQ(aliases("int Step(int a) {\n    return body_step(a);\n}\n"), 0);
}

static void test_a_callback_adapter_passes(void) {
    CHECK_EQ(aliases("static bool held(void *user, int id) {\n    return eng_has(user, id);\n}\n"),
             0);
}

static void test_a_definition_under_the_engine_prefix(void) {
    CHECK_EQ(definitions("int eng_more(int a) {\n    return a + 1;\n}\n"), 1);
    CHECK_EQ(definitions("typedef struct EngMore {\n    int a;\n} EngMore;\n"), 1);
    CHECK_EQ(definitions("#define ENG_MORE 4\n"), 1);
}

static void test_a_use_of_the_engine_passes(void) {
    CHECK_EQ(definitions("struct EngBody;\nint eng_step(int a);\nEngine engine;\n"), 0);
    CHECK_EQ(definitions("int Step(int a) {\n    EngBody b = {a};\n    return eng_step(b);\n}\n"),
             0);
    CHECK_EQ(definitions("#ifdef ENG_MORE\n#endif\n"), 0);
}

static void test_a_fake_in_a_test_passes(void) {
    const char *fake = "int eng_step(int a) {\n    return a;\n}\n";
    CHECK_EQ(count(PORT, "src/tests/fake.c", fake, DEFINITION), 0);
}

static void test_the_engine_may_wrap_itself(void) {
    const char *code = "int eng_step(int a) {\n    return eng_move(a);\n}\n";
    CHECK_EQ(count(ENGINE, "src/a.c", code, ALIAS), 0);
    CHECK_EQ(count(ENGINE, "src/a.c", code, DEFINITION), 0);
}

/* Counts the config findings of a boundary config with these lines. */
static int refused(const char *lines) {
    char cfg[1024] = FX_CFG_CORE "checks = boundary\n";
    test_append(cfg, sizeof cfg, lines);
    return count(cfg, "src/a.c", "int a;\n", "none");
}

static void test_a_boundary_config_names_its_layer(void) {
    CHECK_EQ(refused(""), 1);
    CHECK_EQ(refused("layer = middle\n"), 1);
    CHECK_EQ(refused("layer = port\n"), 1);
    CHECK_EQ(refused("layer = port\nengine_prefixes = eng_\n"), 0);
    CHECK_EQ(refused("layer = engine\n"), 4);
    CHECK_EQ(refused(FX_ENGINE), 0);
}

int main(void) {
    test_begin();
    test_console_names();
    test_console_names_of_controllers_pass();
    test_port_prefixes();
    test_words_that_only_start_alike_pass();
    test_names_of_original_addresses();
    test_a_port_may_use_its_own_prefix();
    test_a_macro_that_renames();
    test_a_macro_with_work_passes();
    test_a_type_that_renames();
    test_a_type_with_its_own_shape_passes();
    test_a_function_that_renames();
    test_a_function_with_work_passes();
    test_a_callback_adapter_passes();
    test_a_definition_under_the_engine_prefix();
    test_a_use_of_the_engine_passes();
    test_a_fake_in_a_test_passes();
    test_the_engine_may_wrap_itself();
    test_a_boundary_config_names_its_layer();
    return test_finish();
}
