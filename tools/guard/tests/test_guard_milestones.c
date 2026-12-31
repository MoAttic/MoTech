#include "gd_fixture.h"

/* A config that selects one gate, or the family, over one port. */
#define CFG_KEYS                                                                                   \
    "milestone_dirs = src\n"                                                                       \
    "rng_owner = src/rng.c\n"                                                                      \
    "rng_seed = seed_set\n"                                                                        \
    "rng_generator = draw_next draw_state\n"                                                       \
    "rng_test = tests/test_rng.c\n"                                                                \
    "timing_owner = src/clock.c\n"                                                                 \
    "timing_pacers = SDL_Delay SDL_GL_SetSwapInterval\n"                                           \
    "timing_menu = src/menu.c\n"                                                                   \
    "timing_gameplay = src/play.c\n"                                                               \
    "timing_test = tests/test_clock.c\n"

static const char *const CFG_TIMING = FX_CFG_CORE CFG_KEYS "checks = milestone.timing\n";
static const char *const CFG_RNG = FX_CFG_CORE CFG_KEYS "checks = milestone.rng\n";
static const char *const CFG_FAMILY = FX_CFG_CORE CFG_KEYS "checks = milestone\n";

/* One file of a port. A null text leaves the file out. */
typedef struct File {
    const char *path;
    const char *text;
} File;

/* A port that passes both gates. */
static const File PORT[] = {
    {"src/rng.c", "static int draw_state;\n"
                  "void seed_set(int s) { draw_state = s; draw_next(); }\n"},
    {"src/sdk.h", "int draw_next(void);\n"},
    {"src/boot.c", "/* draw_next moved */\nvoid boot(void) { seed_set(1); log(\"SDL_Delay\"); }\n"},
    {"src/clock.c", "void clock_wait(int ms) { SDL_Delay(ms); }\n"},
    {"src/menu.c", "void menu(void) { clock_wait(1); }\n"},
    {"src/play.c", "void play(void) { clock_wait(0); }\n"},
    {"tests/test_rng.c", "void t(void) { seed_set(7); draw_next(); }\n"},
    {"tests/test_clock.c", "void t(void) { clock_wait(1); }\n"},
};

/* Runs the port with some files changed, added or left out. */
static GdVec run(const char *cfg, const File *changes, size_t count) {
    GdTree tree = gd_tree_make();
    for (size_t i = 0; i < sizeof PORT / sizeof PORT[0]; i++) {
        bool changed = false;
        for (size_t c = 0; c < count; c++) {
            changed = changed || strcmp(PORT[i].path, changes[c].path) == 0;
        }
        if (!changed) {
            fx_add(&tree, PORT[i].path, PORT[i].text);
        }
    }
    for (size_t c = 0; c < count; c++) {
        if (changes[c].text != nullptr) {
            fx_add(&tree, changes[c].path, changes[c].text);
        }
    }
    GdVec found = fx_run(cfg, &tree);
    gd_tree_free(&tree);
    return found;
}

/* True when one finding names this rule at this path and line. */
static bool has(const GdVec *found, const char *rule, const char *path, int line) {
    for (size_t i = 0; i < found->count; i++) {
        const GdFinding *item = gd_vec_at(found, i);
        if (strcmp(item->rule, rule) == 0 && strcmp(item->path, path) == 0 && item->line == line) {
            return true;
        }
    }
    return false;
}

/* Changes one file and expects exactly one finding. */
static void expect_one(File change, const char *rule, const char *path, int line) {
    GdVec found = run(CFG_TIMING, &change, 1);
    CHECK_EQ(found.count, 1);
    CHECK(has(&found, rule, path, line));
    gd_vec_free(&found);
}

/* Changes one file and expects no finding. */
static void expect_clean(const char *cfg, File change) {
    GdVec found = run(cfg, &change, 1);
    CHECK_EQ(found.count, 0);
    gd_vec_free(&found);
}

static void test_good_port_passes(void) {
    GdVec found = run(CFG_TIMING, nullptr, 0);
    CHECK_EQ(found.count, 0);
    gd_vec_free(&found);
}

static void test_generator_use_is_stray(void) {
    expect_one((File){"src/boot.c", "void boot(void) { seed_set(1); }\n"
                                    "int f(void) { return draw_next(); }\n"},
               "milestone.stray", "src/boot.c", 2);
    expect_one((File){"src/boot.c", "void boot(void) { seed_set(1); }\n"
                                    "int f(void) { return draw_state; }\n"},
               "milestone.stray", "src/boot.c", 2);
    expect_one((File){"src/roll.h", "#define ROLL() draw_next()\n"}, "milestone.stray",
               "src/roll.h", 1);
    expect_one((File){"src/roll.c", "int first = draw_next();\n"}, "milestone.stray", "src/roll.c",
               1);
}

static void test_declarations_and_text_are_no_use(void) {
    expect_clean(CFG_TIMING, (File){"src/sdk.h", "extern int draw_next(void);\n"
                                                 "void SDL_Delay(int ms);\n"});
    expect_clean(CFG_TIMING, (File){"src/note.c", "// draw_next SDL_Delay\n"
                                                  "const char *n = \"draw_state\";\n"});
}

static void test_ad_hoc_wait_is_stray(void) {
    expect_one((File){"src/menu.c", "void menu(void) {\n    clock_wait(1);\n"
                                    "    SDL_Delay(1);\n}\n"},
               "milestone.stray", "src/menu.c", 3);
}

static void test_each_loop_goes_through_the_module(void) {
    expect_one((File){"src/menu.c", "void menu(void) { }\n"}, "milestone.unreached", "src/menu.c",
               0);
    expect_one((File){"src/play.c", "void clock_wait(int ms);\nvoid play(void) { }\n"},
               "milestone.unreached", "src/play.c", 0);
    expect_one((File){"src/play.c", nullptr}, "milestone.unreached", "src/play.c", 0);
}

static void test_seed_is_public_called_and_tested(void) {
    const File changes[] = {{"src/rng.c", "static void seed_set(int s) { }\n"},
                            {"src/boot.c", "void seed_set(int s);\nvoid boot(void) { }\n"},
                            {"tests/test_rng.c", "void t(void) { }\n"}};
    GdVec found = run(CFG_RNG, changes, 3);
    CHECK_EQ(found.count, 3);
    CHECK(has(&found, "milestone.entry", "src/rng.c", 0));
    CHECK(has(&found, "milestone.unreached", "src/rng.c", 0));
    CHECK(has(&found, "milestone.untested", "tests/test_rng.c", 0));
    gd_vec_free(&found);
}

static void test_missing_owner_and_test(void) {
    const File changes[] = {{"src/clock.c", nullptr}, {"tests/test_clock.c", nullptr}};
    GdVec found = run(CFG_TIMING, changes, 2);
    CHECK(has(&found, "milestone.owner", "src/clock.c", 0));
    CHECK(has(&found, "milestone.untested", "tests/test_clock.c", 0));
    gd_vec_free(&found);
}

static void test_timing_gate_holds_the_seam_gate(void) {
    const File open_seam = {"src/boot.c", "void boot(void) { }\n"};
    expect_one(open_seam, "milestone.unreached", "src/rng.c", 0);
    GdVec found = run(CFG_FAMILY, &open_seam, 1);
    CHECK_EQ(found.count, 1);
    gd_vec_free(&found);
    expect_clean(CFG_RNG, (File){"src/menu.c", "void menu(void) { SDL_Delay(1); }\n"});
}

static void test_empty_source_folder(void) {
    GdVec found = run(FX_CFG_CORE "milestone_dirs = gone\n"
                                  "rng_owner = src/rng.c\n"
                                  "rng_seed = seed_set\n"
                                  "rng_generator = draw_next\n"
                                  "rng_test = tests/test_rng.c\n"
                                  "checks = milestone.rng\n",
                      nullptr, 0);
    CHECK(has(&found, "milestone.sources", "gone", 0));
    gd_vec_free(&found);
}

/* Counts the config findings of a config that no tree can satisfy. */
static int config_findings(const char *cfg) {
    GdVec found = run(cfg, nullptr, 0);
    int count = fx_count(&found, "config.invalid");
    gd_vec_free(&found);
    return count;
}

static void test_wrong_config_is_refused(void) {
    CHECK_EQ(config_findings(FX_CFG_CORE "checks = milestone.rng\n"), 5);
    CHECK_EQ(config_findings(FX_CFG_CORE "checks = milestone.timing\n"), 10);
    CHECK_EQ(config_findings(FX_CFG_CORE "milestone_dirs = src\n"
                                         "rng_owner = src/rng.c\n"
                                         "rng_seed = 7seed\n"
                                         "rng_generator = draw-next\n"
                                         "rng_test = tests/test_rng.c\n"
                                         "checks = milestone.rng\n"),
             2);
    CHECK_EQ(config_findings(FX_CFG_CORE CFG_KEYS "checks = milestone.gone\n"), 1);
}

int main(void) {
    test_begin();
    test_good_port_passes();
    test_generator_use_is_stray();
    test_declarations_and_text_are_no_use();
    test_ad_hoc_wait_is_stray();
    test_each_loop_goes_through_the_module();
    test_seed_is_public_called_and_tested();
    test_missing_owner_and_test();
    test_timing_gate_holds_the_seam_gate();
    test_empty_source_folder();
    test_wrong_config_is_refused();
    return test_finish();
}
