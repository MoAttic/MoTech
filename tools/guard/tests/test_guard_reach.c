#include "gd_fixture.h"

/*
 * The reach lint over link graphs in memory. Every graph holds a runtime library, subsystem, and a
 * test that links it. No test touches the disk.
 */

#define REACH_CFG(extra) FX_CFG_BASE "reach_ship = game\nskip_dirs = third_party\n" extra

#define TEST_ONLY                                                                                  \
    "binary game . core\n"                                                                         \
    "library core src\n"                                                                           \
    "library subsystem src\n"                                                                      \
    "binary test_subsystem tests subsystem\n"

/* Judges a graph under a config text. */
static GdVec judge(const char *config, const char *graph) {
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    CHECK(gd_config_parse(&cfg, "test.cfg", config, &found));
    gd_check_reach(&cfg, "reach.graph", graph, &found);
    gd_config_free(&cfg);
    return found;
}

/* Expects exactly one finding of a rule, or none at all for a null rule. */
static void expect(const char *config, const char *graph, const char *rule) {
    GdVec found = judge(config, graph);
    CHECK_EQ((int)found.count, rule != nullptr ? 1 : 0);
    if (rule != nullptr) {
        CHECK_EQ(fx_count(&found, rule), 1);
    }
    gd_vec_free(&found);
}

static void test_a_test_only_library_is_found(void) {
    GdVec found = judge(REACH_CFG(""), TEST_ONLY);
    CHECK_EQ((int)found.count, 1);
    CHECK_EQ(fx_count(&found, "reach.unshipped-library"), 1);
    const GdFinding *item = gd_vec_at(&found, 0);
    CHECK(strstr(item->message, "library subsystem ") != nullptr);
    gd_vec_free(&found);
}

static void test_a_shipped_library_passes(void) {
    expect(REACH_CFG(""),
           "binary game . core\nlibrary core src subsystem\nlibrary subsystem src core\n"
           "binary test_subsystem tests subsystem\n",
           nullptr);
}

static void test_an_allowed_library_passes(void) {
    expect(REACH_CFG("reach_allow = subsystem\n"), TEST_ONLY, nullptr);
}

static void test_a_needless_allowance_is_found(void) {
    expect(REACH_CFG("reach_allow = subsystem core\n"), TEST_ONLY, "reach.stale-allow");
}

static void test_a_vendored_library_is_not_judged(void) {
    expect(REACH_CFG(""), "binary game .\nlibrary sdl lib/third_party/sdl\n", nullptr);
}

static void test_the_roots_are_required(void) {
    expect(FX_CFG_BASE, TEST_ONLY, "reach.no-ship");
    expect(REACH_CFG(""), "library core src\n", "reach.unknown-ship");
}

static void test_a_bad_graph_is_found(void) {
    expect(REACH_CFG(""), "", "reach.graph");
    expect(REACH_CFG(""), "binary game .\nwidget w src\n", "reach.graph");
}

int main(void) {
    test_begin();
    test_a_test_only_library_is_found();
    test_a_shipped_library_passes();
    test_an_allowed_library_passes();
    test_a_needless_allowance_is_found();
    test_a_vendored_library_is_not_judged();
    test_the_roots_are_required();
    test_a_bad_graph_is_found();
    return test_finish("test_guard_reach");
}
