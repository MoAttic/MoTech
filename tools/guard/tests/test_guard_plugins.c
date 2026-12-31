#include "gd_fixture.h"

/* The base config with one public header and the plugin folder. */
static const char *const CFG = FX_CFG_BASE "include_root = include\n"
                                           "include_prefix = motech/\n"
                                           "cmake_file = CMakeLists.txt\n"
                                           "cmake_prefix = motech_\n"
                                           "plugin_dir = plugins\n"
                                           "service_names = zqservice\n"
                                           "module = net\n"
                                           "header = motech/net.h net\n"
                                           "source = src/net.c net\n";

#define PROFILE "motech_lint_profile(TARGET p TIER 0)\n"
static const char *const BUILD =
    "project(P)\nadd_subdirectory(\"${MOTECH_SOURCE_DIR}\" motech)\n" PROFILE;

/* A repository with one good plugin. The arguments replace one file each, or stay null. */
typedef struct Change {
    const char *path;
    const char *text;
} Change;

static int count(Change change, const char *rule) {
    const Change files[] = {
        {"CMakeLists.txt", "project(MoTech)\n# plugins build alone\n"},
        {"base.txt", ""},
        {"include/motech/net.h", "#ifndef MOTECH_NET_H\n#define MOTECH_NET_H\n#endif\n"},
        {"src/net.c", "#include \"motech/net.h\"\n"},
        {"plugins/udp/CMakeLists.txt", BUILD},
        {"plugins/udp/include/motech_udp.h", "#include \"motech/net.h\"\n"},
        {"plugins/udp/src/base.h", "#include \"motech_udp.h\"\n"},
        {"plugins/udp/src/udp.c",
         "#include \"base.h\"\n#include <motech/net.h>\n#include <monocypher.h>\n"},
    };
    GdTree tree = gd_tree_make();
    bool replaced = false;
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        bool same = change.path != nullptr && strcmp(change.path, files[i].path) == 0;
        replaced = replaced || same;
        if (!same) {
            fx_add(&tree, files[i].path, files[i].text);
        } else if (change.text != nullptr) {
            fx_add(&tree, change.path, change.text);
        }
    }
    if (change.path != nullptr && !replaced) {
        fx_add(&tree, change.path, change.text);
    }
    GdVec found = fx_run(CFG, &tree);
    int n = fx_count(&found, rule);
    CHECK_EQ(fx_count_prefix(&found, "plugin."), n); /* no other plugin rule fires */
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return n;
}

static void test_good_plugin(void) {
    CHECK_EQ(count((Change){nullptr, nullptr}, "plugin."), 0);
}

static void test_public_headers_only(void) {
    const char *const rule = "plugin.public-headers-only";
    const char *const path = "plugins/udp/src/udp.c";
    CHECK_EQ(count((Change){path, "#include \"motech/internal.h\"\n"}, rule), 1);
    CHECK_EQ(count((Change){path, "#include <motech/internal.h>\n"}, rule), 1);
    CHECK_EQ(count((Change){"plugins/udp/src/udp.cpp", "#include \"motech/gone.h\"\n"}, rule), 1);
    CHECK_EQ(count((Change){"plugins/udp/tests/t.c", "#include \"motech/gone.h\"\n"}, rule), 1);
}

static void test_own_folder(void) {
    const char *const rule = "plugin.own-folder";
    const char *const path = "plugins/udp/src/udp.c";
    CHECK_EQ(count((Change){path, "#include \"../../../src/internal.h\"\n"}, rule), 1);
    CHECK_EQ(count((Change){path, "#include <../src/internal.h>\n"}, rule), 1);
    CHECK_EQ(count((Change){path, "#include \"internal.h\"\n"}, rule), 1);
    CHECK_EQ(count((Change){path, "#include \"src/base.h\"\n"}, rule), 0);
    CHECK_EQ(count((Change){path, "#include \"ase.h\"\n"}, rule), 1); /* a tail is no name */
    CHECK_EQ(count((Change){path, "#include </repo/src/internal.h>\n"}, rule), 1);
}

static void test_engine_names_no_plugin(void) {
    const char *const rule = "plugin.engine-names-plugin";
    CHECK_EQ(count((Change){"src/net.c", "#include \"motech_udp.h\"\n"}, rule), 1);
    CHECK_EQ(count((Change){"src/net.c", "#include <motech_udp.h>\n"}, rule), 1);
    CHECK_EQ(count((Change){"src/net.c", "#include \"plugins/udp/src/base.h\"\n"}, rule), 1);
    CHECK_EQ(count((Change){"CMakeLists.txt", "add_subdirectory(plugins/udp)\n"}, rule), 1);
    CHECK_EQ(count((Change){"src/net.c", "#include \"../plugins/udp/src/base.h\"\n"}, rule), 1);
}

/* No file of the engine names a service, in any spelling, in a comment or in its path. */
static void test_engine_names_no_service(void) {
    const char *const rule = "plugin.engine-names-service";
    const char *const path = "src/net.c";
    CHECK_EQ(count((Change){path, "/* for ZqService */\n"}, rule), 1);
    CHECK_EQ(count((Change){path, "static int zq_service_id;\n"}, rule), 1);
    CHECK_EQ(count((Change){"include/motech/zqservice.h", "\n"}, rule), 1);
    CHECK_EQ(count((Change){"CMakeLists.txt", "# zqservice\n"}, rule), 1);
    CHECK_EQ(count((Change){"plugins/udp/src/udp.c", "/* zqservice */\n"}, rule), 0);
    CHECK_EQ(count((Change){path, "/* a service */\n"}, rule), 0);
}

static void test_builds_alone(void) {
    const char *const rule = "plugin.builds-alone";
    const char *const build = "plugins/udp/CMakeLists.txt";
    CHECK_EQ(count((Change){build, nullptr}, rule), 1);
    CHECK_EQ(count((Change){build, "project(P)\n" PROFILE}, rule), 1);
    CHECK_EQ(count((Change){build, "add_subdirectory(${MOTECH_SOURCE_DIR}/../x)\n" PROFILE}, rule),
             1);
    CHECK_EQ(count((Change){"plugins/new/CMakeLists.txt", BUILD}, rule), 1); /* no header */
    CHECK_EQ(count((Change){build, PROFILE "add_subdirectory(${MOTECH_SOURCE_DIR} m)\n"
                                           "include_directories(${CMAKE_CURRENT_SOURCE_DIR}/..)\n"},
                   rule),
             1);
}

static void test_lint_profile(void) {
    const char *const rule = "plugin.lint-profile";
    const char *const build = "plugins/udp/CMakeLists.txt";
    CHECK_EQ(count((Change){build, "add_subdirectory(${MOTECH_SOURCE_DIR} m)\n"}, rule), 1);
    CHECK_EQ(count((Change){build, "add_subdirectory(${MOTECH_SOURCE_DIR} m)\n# " PROFILE}, rule),
             1);
    CHECK_EQ(count((Change){build, "add_subdirectory(${MOTECH_SOURCE_DIR} m)\nmy_" PROFILE}, rule),
             1);
}

/* A comment neither hides an include line nor satisfies or breaks the build file rule. */
static void test_comments_hide_nothing(void) {
    const char *const path = "plugins/udp/src/udp.c";
    CHECK_EQ(count((Change){path, "/* x */ #include \"motech/internal.h\"\n"},
                   "plugin.public-headers-only"),
             1);
    CHECK_EQ(count((Change){path, "#include /* x */ \"internal.h\"\n"}, "plugin.own-folder"), 1);
    CHECK_EQ(count((Change){"src/net.c", "/* x */ #include <motech_udp.h>\n"},
                   "plugin.engine-names-plugin"),
             1);
    const char *const build = "plugins/udp/CMakeLists.txt";
    CHECK_EQ(
        count((Change){build, PROFILE "project(P) # MOTECH_SOURCE_DIR\n"}, "plugin.builds-alone"),
        1);
    CHECK_EQ(
        count((Change){build, "# not ../x\nadd_subdirectory(${MOTECH_SOURCE_DIR} m)\n" PROFILE},
              "plugin.builds-alone"),
        0);
}

int main(void) {
    test_begin();
    test_comments_hide_nothing();
    test_good_plugin();
    test_public_headers_only();
    test_own_folder();
    test_engine_names_no_plugin();
    test_engine_names_no_service();
    test_builds_alone();
    test_lint_profile();
    return test_finish();
}
