#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "gd_docs.h"
#include "gd_host.h"

/*
 * The loader against the real disk, since only a real disk has files past the size limit. It works
 * in a fresh folder below the current directory and removes it at the end.
 */

static char g_root[64];

/* Makes a sparse file one byte past the 4 MiB limit of the loader. */
static void put_large(const char *rel) {
    char path[128];
    test_format(path, sizeof(path), "%s/%s", g_root, rel);
    CHECK(gd_host_write_file(g_root, rel, "", 0));
    CHECK_EQ(truncate(path, 4L * 1024 * 1024 + 1), 0);
}

static bool load(size_t *files) {
    GdVec skip = gd_list_make();
    gd_list_add(&skip, "vendor");
    GdTree tree = gd_tree_make();
    bool ok = gd_host_load_tree(g_root, &skip, &tree);
    *files = tree.files.count;
    gd_tree_free(&tree);
    gd_list_free(&skip);
    return ok;
}

/* A folder chain deeper than a path of the loader holds, so no name below it may be cut short. */
static void test_long_paths(void) {
    enum { PART = 200, DEEP = 3 };
    char part[PART + 1];
    memset(part, 'a', PART);
    part[PART] = '\0';
    char rel[DEEP * (PART + 1) + 1];
    test_format(rel, sizeof(rel), "%s/%s/%s", part, part, part);
    CHECK(!gd_host_write_file(g_root, rel, "", 0));
    CHECK(!gd_host_remove_file(g_root, rel));

    char path[sizeof(g_root) + sizeof(rel)];
    size_t ends[DEEP];
    size_t used = (size_t)snprintf(path, sizeof(path), "%s", g_root);
    for (int i = 0; i < DEEP; i++) {
        used += (size_t)snprintf(path + used, sizeof(path) - used, "/%s", part);
        ends[i] = used;
        CHECK_EQ(mkdir(path, 0755), 0);
    }
    size_t files = 0;
    CHECK(!load(&files));
    for (int i = DEEP - 1; i >= 0; i--) {
        path[ends[i]] = '\0';
        CHECK_EQ(rmdir(path), 0);
    }
}

/* A folder opens as a file and then fails to read, and hands out nothing. */
static void test_unreadable_file(void) {
    char *text = nullptr;
    size_t len = 0;
    CHECK(!gd_host_read_file(g_root, &text, &len));
    CHECK(text == nullptr);
}

/* A leftover page that cannot be removed fails the generate run. */
static void test_generate_reports_a_kept_leftover(void) {
    CHECK(gd_host_write_file(g_root, "docs/src/core/old.md/keep", "", 0));
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    CHECK(gd_config_parse(&cfg, "t.cfg",
                          "root = .\nprofile = c23\nboundary_marker = m\nbaseline = b\n"
                          "clean_dirs = src\nsource_dirs = src\nsymbol_prefix = m_\nchecks = docs\n"
                          "docs_dir = docs\ninclude_root = include\n",
                          &found));
    GdTree tree = gd_tree_make();
    gd_tree_add(&tree, "docs/src/core/old.md", "old\n", 4);
    GdCtx ctx = {.tree = &tree, .cfg = &cfg};
    CHECK_EQ(gd_generate_docs(&ctx, g_root), -1);
    gd_tree_free(&tree);
    gd_config_free(&cfg);
    gd_vec_free(&found);
    CHECK(gd_host_remove_file(g_root, "docs/src/core/old.md/keep"));
    (void)gd_host_remove_file(g_root, "docs/PointerHazards.md");
}

/* A link that would hide a source or a folder from every check fails the load. */
static void test_links_hide_nothing(void) {
    static const struct {
        const char *link;
        const char *target;
        bool loads;
    } cases[] = {{"src/l.c", "a.c", false}, {"src/dir", ".", false}, {"src/l.bin", "a.c", true}};
    CHECK(gd_host_write_file(g_root, "src/a.c", "int a;\n", 7));
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char path[128];
        test_format(path, sizeof(path), "%s/%s", g_root, cases[i].link);
        CHECK_EQ(symlink(cases[i].target, path), 0);
        size_t files = 0;
        CHECK(load(&files) == cases[i].loads);
        CHECK_EQ(unlink(path), 0);
    }
    CHECK(gd_host_remove_file(g_root, "src/a.c"));
}

/* Only a build folder is left out, not every folder whose name starts like one. */
static void test_build_folders(void) {
    const char *const rel[] = {"builder/a.c", "build/b.c", "build-asan/c.c", "cmake-build-x/d.c"};
    for (size_t i = 0; i < sizeof rel / sizeof rel[0]; i++) {
        CHECK(gd_host_write_file(g_root, rel[i], "int a;\n", 7));
    }
    size_t files = 0;
    CHECK(load(&files));
    CHECK_EQ(files, 1u);
    for (size_t i = 0; i < sizeof rel / sizeof rel[0]; i++) {
        CHECK(gd_host_remove_file(g_root, rel[i]));
    }
}

int main(void) {
    test_begin();
    test_format(g_root, sizeof(g_root), "motech_guard_XXXXXX");
    if (mkdtemp(g_root) == nullptr) {
        (void)fprintf(stderr, "cannot create the scratch folder\n");
        return 1;
    }
    size_t files = 0;
    CHECK(gd_host_write_file(g_root, "src/a.c", "int a;\n", 7));
    CHECK(gd_host_write_file(g_root, "vendor/b.c", "int b;\n", 7));
    CHECK(load(&files));
    CHECK_EQ(files, 1u);

    /* a large data file stays out, and no check would read it */
    put_large("data/big.wad");
    CHECK(load(&files));
    CHECK_EQ(files, 1u);

    /* a source that no check could see fails the load, and the rest is still loaded */
    put_large("src/big.c");
    CHECK(!load(&files));
    CHECK_EQ(files, 1u);

    CHECK(gd_host_remove_file(g_root, "src/big.c"));
    /* the hygiene scan reads build scripts too */
    put_large("cmake/big.cmake");
    CHECK(!load(&files));
    CHECK(gd_host_remove_file(g_root, "cmake/big.cmake"));
    CHECK(gd_host_remove_file(g_root, "data/big.wad"));
    CHECK(gd_host_remove_file(g_root, "vendor/b.c"));
    CHECK(gd_host_remove_file(g_root, "src/a.c"));
    test_links_hide_nothing();
    test_build_folders();
    test_long_paths();
    test_unreadable_file();
    test_generate_reports_a_kept_leftover();
    CHECK_EQ(rmdir(g_root), 0);
    CHECK(!load(&files));
    return test_finish();
}
