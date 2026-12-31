#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "gd_cli.h"
#include "gd_fixture.h"
#include "gd_host.h"

/*
 * The command line of the guard over a disk in memory. The functions of gd_host.h are fakes here,
 * so each case gives the config and the tree it reads and gets both streams back.
 */

enum { OUTPUT_BYTES = 8192, MAX_FILES = 8 };

/** One file of the fake disk. */
typedef struct FakeFile {
    const char *path;
    const char *text;
} FakeFile;

static const char *g_config;
static size_t g_config_len;
static FakeFile g_files[MAX_FILES];
static size_t g_file_count;
static char g_out[OUTPUT_BYTES];
static char g_err[OUTPUT_BYTES];

bool gd_host_read_file(const char *path, char **text, size_t *len) {
    if (strcmp(path, "guard.cfg") != 0) {
        return false;
    }
    char *copy = calloc(g_config_len + 1, 1);
    if (copy == nullptr) {
        return false;
    }
    memcpy(copy, g_config, g_config_len);
    *text = copy;
    *len = g_config_len;
    return true;
}

bool gd_host_read_input([[maybe_unused]] char **text, [[maybe_unused]] size_t *len) {
    return false;
}

bool gd_host_load_tree([[maybe_unused]] const char *root, [[maybe_unused]] const GdVec *skip,
                       GdTree *tree) {
    for (size_t i = 0; i < g_file_count; i++) {
        fx_add(tree, g_files[i].path, g_files[i].text);
    }
    gd_tree_sort(tree);
    return true;
}

bool gd_host_write_file([[maybe_unused]] const char *root, [[maybe_unused]] const char *rel,
                        [[maybe_unused]] const char *text, [[maybe_unused]] size_t len) {
    return false;
}

bool gd_host_remove_file([[maybe_unused]] const char *root, [[maybe_unused]] const char *rel) {
    return false;
}

static void put(const char *path, const char *text) {
    for (size_t i = 0; i < g_file_count; i++) {
        if (strcmp(g_files[i].path, path) == 0) {
            g_files[i].text = text;
            return;
        }
    }
    g_files[g_file_count++] = (FakeFile){path, text};
}

static void set_config(const char *text, size_t len) {
    g_config = text;
    g_config_len = len;
}

/** Runs the guard with a mode flag, or without one, into an output of out_bytes. */
static int run(const char *flag, size_t out_bytes) {
    memset(g_out, 0, sizeof g_out);
    memset(g_err, 0, sizeof g_err);
    GdStreams io = {.out = fmemopen(g_out, out_bytes, "w"),
                    .err = fmemopen(g_err, sizeof g_err, "w")};
    char name[] = "motech_guard";
    char path[] = "guard.cfg";
    char mode[32];
    test_format(mode, sizeof mode, "%s", flag == nullptr ? "" : flag);
    char *argv[] = {name, flag == nullptr ? path : mode, path};
    int code = gd_cli(flag == nullptr ? 2 : 3, argv, &io);
    /* A full output cannot be closed cleanly, and only a case with a small one makes it full. */
    bool closed = fclose(io.out) == 0;
    CHECK(closed || out_bytes < sizeof g_out);
    CHECK_EQ(fclose(io.err), 0);
    return code;
}

#define HAS(text) CHECK(strstr(g_err, (text)) != nullptr)
#define LACKS(text) CHECK(strstr(g_err, (text)) == nullptr)

#define SELECT_CFG                                                                                 \
    "root = .\nprofile = c23\nboundary_marker = m\nbaseline = base.txt\nclean_dirs = src\n"        \
    "suppress_dirs = src\nmax_complexity = 15\nduplicate_min_tokens = 40\n"

/* A tree that breaks the timing, c23 and clean checks. */
static void select_tree(void) {
    g_file_count = 0;
    put("src/a.c",
        "int w = 1920;\ndouble hz = 60.0;\n// NOLINT\nvoid f(void) {\n    (void)fclose(g);\n}\n");
    put("base.txt", "");
}

static int select_run(const char *config, const char *flag) {
    set_config(config, strlen(config));
    return run(flag, sizeof g_out);
}

static void test_all_checks_run(void) {
    select_tree();
    CHECK_EQ(select_run(SELECT_CFG "checks = timing c23 clean\n", nullptr), GD_EXIT_FINDINGS);
    HAS("magic.resolution");
    HAS("magic.hz");
    HAS("c23.no-warning-suppression");
    HAS("clean.undocumented");
    HAS("clean.no-void-error-discard");
}

static void test_one_rule_runs_alone(void) {
    select_tree();
    CHECK_EQ(select_run(SELECT_CFG "checks = clean.no-void-error-discard\n", nullptr),
             GD_EXIT_FINDINGS);
    HAS("src/a.c:5: clean.no-void-error-discard");
    HAS("guard: 1 finding");
}

static void test_a_baseline_allows_its_debt(void) {
    select_tree();
    const char *config = SELECT_CFG "checks = clean.no-void-error-discard\n";
    CHECK_EQ(select_run(config, "--baseline"), GD_EXIT_OK);
    CHECK_STR(g_out, "clean.no-void-error-discard src/a.c 1\n");
    put("base.txt", "clean.no-void-error-discard src/a.c 1\n");
    CHECK_EQ(select_run(config, nullptr), GD_EXIT_OK);
}

static void test_several_checks(void) {
    select_tree();
    CHECK_EQ(select_run(SELECT_CFG "checks = c23 clean.no-void-error-discard\n", nullptr),
             GD_EXIT_FINDINGS);
    HAS("c23.no-warning-suppression");
    HAS("clean.no-void-error-discard");
    LACKS(": magic.");
    LACKS(": clean.undocumented");
}

static void test_a_group_of_checks(void) {
    select_tree();
    CHECK_EQ(select_run(SELECT_CFG "checks = clean\n", nullptr), GD_EXIT_FINDINGS);
    HAS("clean.undocumented");
    HAS("clean.no-void-error-discard");
    LACKS(": magic.");
    LACKS(": c23.");
}

static void test_an_unknown_check_is_refused(void) {
    select_tree();
    CHECK_EQ(select_run(SELECT_CFG "checks = timing bogus\n", nullptr), GD_EXIT_USAGE);
    HAS("unknown check \"bogus\"");
    HAS("clean.no-void-error-discard");
}

static void test_the_checks_key_is_required(void) {
    select_tree();
    CHECK_EQ(select_run(SELECT_CFG, nullptr), GD_EXIT_USAGE);
    HAS("missing required key checks");
}

/* A baseline that was not written must not end in success. */
static void test_a_full_output_fails(void) {
    select_tree();
    const char *config = SELECT_CFG "checks = clean.no-void-error-discard\n";
    set_config(config, strlen(config));
    CHECK_EQ(run("--baseline", 4), GD_EXIT_FINDINGS);
    HAS("cannot write the baseline");
}

/* A config with a NUL byte must not be read only up to that byte. */
static void test_a_nul_byte_is_refused(void) {
    static const char config[] = SELECT_CFG "checks = clean\n\0\nbogus = 1\n";
    select_tree();
    set_config(config, sizeof config - 1);
    CHECK_EQ(run(nullptr, sizeof g_out), GD_EXIT_USAGE);
    HAS("holds a NUL byte");
}

#define RULES_CFG                                                                                  \
    "root = .\nprofile = cpp\nboundary_marker = m\nbaseline = base.txt\nclean_dirs = src\n"        \
    "source_dirs = src\nsuppress_dirs = src\nsymbol_prefix = p_\ngame_features = zapshadow\n"      \
    "layer = engine\ngame_names = onegame\nconsole_names = onebox\nport_prefixes = zq_\n"          \
    "genre_words = zqgenre\n"                                                                      \
    "checks = c23 clean safety boundary\nmax_complexity = 15\nduplicate_min_tokens = 40\n"

/* A tree that breaks each C smell rule once. Every finding names its file, line and rule. */
static void test_every_smell_is_found(void) {
    g_file_count = 0;
    put("base.txt", "");
    put("CMakeLists.txt", "add_compile_options(-w)\nadd_compile_options(-Wno-error=format)\n"
                          "add_compile_options(-fno-strict-aliasing)\n");
    put("flags.cmake", "set(CMAKE_C_FLAGS \"-w\")\n");
    put("src/a.c", "/** Breaks every smell rule once. */\n"
                   "static void p_bad(FILE *f, float x) {\n"
                   "    (void)(uintptr_t)fclose(f);\n"
                   "    static_cast<void>(static_cast<int>(fclose(f)));\n"
                   "    unsigned long n = 0;\n"
                   "    n = *(uint32_t *)&x;\n"
                   "}\n"
                   "extern void p_elsewhere(void);\n"
                   "static __inline__ void p_fast(void);\n"
                   "#line 7\n"
                   "static void p_grab(void) {\n"
                   "    char *q = malloc(4);\n"
                   "    q[0] = 0;\n"
                   "}\n"
                   "/** Stacks a choice and mixes operators. */\n"
                   "static int p_pick(int a, int b, int c) {\n"
                   "    bool any = a && b || c;\n"
                   "    return any ? a : b ? c : 0;\n"
                   "}\n");
    put("src/b.cpp", "extern \"C\" int p_more(int value);\n");
    put("src/light.glsl", "float p_reach(float x);\nfloat p_zap_shadow(float x);\n");
    set_config(RULES_CFG, strlen(RULES_CFG));
    CHECK_EQ(run(nullptr, sizeof g_out), GD_EXIT_FINDINGS);
    static const char *const wanted[] = {
        "CMakeLists.txt:1: c23.no-warning-suppression",
        "CMakeLists.txt:2: c23.no-warning-suppression",
        "CMakeLists.txt:3: clean.no-pointer-punning",
        "flags.cmake:1: c23.no-warning-suppression",
        "src/a.c:3: clean.no-void-error-discard",
        "src/a.c:4: clean.no-void-error-discard",
        "src/a.c:5: clean.no-bare-long",
        "src/a.c:6: clean.no-pointer-punning",
        "src/a.c:8: clean.no-local-extern",
        "src/a.c:9: c23.no-compiler-ext",
        "src/a.c:10: c23.no-compiler-ext",
        "src/a.c:12: safety.unchecked-allocation",
        "src/a.c:17: clean.boolean-chain: ",
        "src/a.c:18: clean.ternary",
        "src/b.cpp:1: clean.no-local-extern",
        "src/light.glsl:2: boundary.game-feature",
    };
    for (size_t i = 0; i < sizeof wanted / sizeof wanted[0]; i++) {
        HAS(wanted[i]);
    }
}

static void test_a_clean_tree_passes(void) {
    g_file_count = 0;
    put("base.txt", "");
    put("CMakeLists.txt", "add_compile_options(-Wall -Wno-unused) # -w and -fno-strict-aliasing\n");
    put("src/a.c", "/** Keeps every smell rule. */\n"
                   "static void p_good(float x) {\n"
                   "    unsigned long long wide = 0;\n"
                   "    long double exact = 0;\n"
                   "    memcpy(&wide, &x, sizeof x);\n"
                   "}\n"
                   "extern int p_count;\n");
    set_config(RULES_CFG, strlen(RULES_CFG));
    CHECK_EQ(run(nullptr, sizeof g_out), GD_EXIT_OK);
}

int main(void) {
    test_begin();
    test_all_checks_run();
    test_one_rule_runs_alone();
    test_a_baseline_allows_its_debt();
    test_several_checks();
    test_a_group_of_checks();
    test_an_unknown_check_is_refused();
    test_the_checks_key_is_required();
    test_a_full_output_fails();
    test_a_nul_byte_is_refused();
    test_every_smell_is_found();
    test_a_clean_tree_passes();
    return test_finish();
}
