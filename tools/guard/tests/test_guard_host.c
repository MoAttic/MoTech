#include <unistd.h>

#include "check.h"
#include "gd_host.h"

/*
 * The loader against the real disk, since only a real disk has files past the size limit. It works
 * in a fresh folder below the current directory and removes it at the end.
 */

static char g_root[64];

/* Makes a sparse file one byte past the 4 MiB limit of the loader. */
static void put_large(const char *rel) {
    char path[128];
    (void)snprintf(path, sizeof(path), "%s/%s", g_root, rel);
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

int main(void) {
    test_begin();
    (void)snprintf(g_root, sizeof(g_root), "motech_guard_XXXXXX");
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
    CHECK(gd_host_remove_file(g_root, "data/big.wad"));
    CHECK(gd_host_remove_file(g_root, "vendor/b.c"));
    CHECK(gd_host_remove_file(g_root, "src/a.c"));
    CHECK_EQ(rmdir(g_root), 0);
    CHECK(!load(&files));
    return test_finish();
}
