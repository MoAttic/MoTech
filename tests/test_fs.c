#include "check.h"
#include "motech/config.h"
#include "motech/console.h"
#include "motech/cvar.h"
#include "motech/fs.h"
#include "motech/pack.h"

/*
 * Symbolic link escapes against the real disk. This is the one test that needs a real file
 * system, because only a real file system has links. It works in a fresh folder below the
 * current directory and removes it at the end.
 */

static const unsigned char PNG[33] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0,
                                      13,   'I', 'H', 'D', 'R',  0,    0,    0,    1, 0, 0,
                                      0,    1,   8,   6,   0,    0,    0,    0,    0, 0, 0};

static char g_root[64];

static const char *at(char *buf, size_t cap, const char *rel) {
    (void)snprintf(buf, cap, "%s/%s", g_root, rel);
    return buf;
}

static void put(const MoTechFs *fs, const char *rel, const void *data, size_t size) {
    CHECK_EQ(motech_fs_write_file(fs, g_root, rel, data, size), MOTECH_OK);
}

static void link_to(const char *target, const char *rel) {
    char path[256];
    CHECK_EQ(symlink(target, at(path, sizeof(path), rel)), 0);
}

static void count_names(void *user, const char *path, size_t layer) {
    (void)path;
    (void)layer;
    (*(int *)user)++;
}

static void test_fs_links(const MoTechFs *fs) {
    char p[256];
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "pack/base/images/real.png")), MOTECH_FS_FILE);
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "pack/base/images/evil.png")), MOTECH_FS_SYMLINK);
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "pack/base/images/sub")), MOTECH_FS_SYMLINK);
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "pack/base/images")), MOTECH_FS_DIR);
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "pack/none")), MOTECH_FS_MISSING);

    /* a link is never read, although its target is a valid file */
    void *data = nullptr;
    size_t size = 0;
    CHECK_EQ(fs->read(fs->self, at(p, sizeof(p), "pack/base/images/evil.png"), 1024, &data, &size),
             MOTECH_ERR_INVALID);
    CHECK(data == nullptr);
    CHECK_EQ(fs->read(fs->self, at(p, sizeof(p), "pack/base/images/real.png"), 1024, &data, &size),
             MOTECH_OK);
    CHECK_EQ(size, sizeof(PNG));
    free(data);

    /* containment finds a link in any component below the root */
    char root[256];
    (void)at(root, sizeof(root), "pack/base");
    CHECK(motech_fs_contained(fs, root, "images/real.png"));
    CHECK(motech_fs_contained(fs, root, "images/new.png"));
    CHECK(!motech_fs_contained(fs, root, "images/evil.png"));
    CHECK(!motech_fs_contained(fs, root, "images/sub/secret.png"));
    CHECK(!motech_fs_contained(fs, root, "images/sub"));
    CHECK(!motech_fs_contained(nullptr, root, "images"));

    /* a write never goes through a link, and the target keeps its bytes */
    char target[256];
    (void)at(target, sizeof(target), "cfg/link.cfg");
    CHECK_EQ(fs->write(fs->self, target, "stolen", 6), MOTECH_ERR_INVALID);
    CHECK_EQ(fs->read(fs->self, at(p, sizeof(p), "outside/target.cfg"), 64, &data, &size),
             MOTECH_OK);
    CHECK_STR((const char *)data, "keep");
    free(data);
}

static int stop_at_first(void *user, const char *name) {
    (void)name;
    (*(int *)user)++;
    return MOTECH_ERR_FULL;
}

/* Only an absent path is not found. A name the disk refuses is a failure and says so. */
static void test_fs_failures(const MoTechFs *fs) {
    char name[400];
    memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = 0;
    char p[256];
    void *data = nullptr;
    size_t size = 0;
    int seen = 0;
    CHECK_EQ(fs->read(fs->self, at(p, sizeof(p), "cfg/none.cfg"), 64, &data, &size),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(fs->read(fs->self, at(p, sizeof(p), "cfg/placeholder/x"), 64, &data, &size),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(fs->read(fs->self, name, 64, &data, &size), MOTECH_ERR_IO);
    CHECK(data == nullptr);
    CHECK_EQ(fs->list(fs->self, at(p, sizeof(p), "none"), stop_at_first, &seen),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(fs->list(fs->self, name, stop_at_first, &seen), MOTECH_ERR_IO);
    CHECK_EQ(seen, 0);
    CHECK_EQ(fs->list(fs->self, at(p, sizeof(p), "cfg"), stop_at_first, &seen), MOTECH_ERR_FULL);
    CHECK_EQ(seen, 1);
}

static void test_vfs_links(const MoTechFs *fs) {
    char p[256];
    MoTechVfs *vfs = motech_vfs_create();
    motech_vfs_set_fs(vfs, fs);
    CHECK_EQ(motech_vfs_mount(vfs, at(p, sizeof(p), "pack"), nullptr, 0), MOTECH_OK);

    CHECK(motech_vfs_exists(vfs, "images/real.png"));
    CHECK(!motech_vfs_exists(vfs, "images/evil.png"));
    CHECK(!motech_vfs_exists(vfs, "images/sub/secret.png"));
    void *data = nullptr;
    size_t size = 0;
    CHECK_EQ(motech_vfs_read(vfs, "images/evil.png", &data, &size), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_vfs_read(vfs, "images/sub/secret.png", &data, &size), MOTECH_ERR_NOT_FOUND);
    CHECK(data == nullptr);
    CHECK_EQ(motech_vfs_read(vfs, "images/real.png", &data, &size), MOTECH_OK);
    motech_vfs_free(data);

    /* listing and validation see the real file only */
    int listed = 0;
    CHECK_EQ(motech_vfs_list(vfs, nullptr, count_names, &listed), MOTECH_OK);
    CHECK_EQ(listed, 1);
    size_t problems = 9;
    CHECK_EQ(motech_vfs_validate(vfs, nullptr, nullptr, &problems), MOTECH_OK);
    CHECK_EQ(problems, 0u);

    /* a mod folder that is a link is refused, and the mount stays all or nothing */
    const char *const mods[] = {"evilmod"};
    CHECK_EQ(motech_vfs_remount(vfs, at(p, sizeof(p), "pack"), mods, 1), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_vfs_layer_count(vfs), 1u);
    CHECK_EQ(motech_vfs_generation(vfs), 0u);
    CHECK_EQ(motech_vfs_add_layer(vfs, "evil", at(p, sizeof(p), "pack/mods/evilmod")),
             MOTECH_ERR_NOT_FOUND);

    /* a manifest of the real content is stable across a remount */
    MoTechDigest a;
    MoTechDigest b;
    CHECK_EQ(motech_vfs_manifest(vfs, &a), MOTECH_OK);
    CHECK_EQ(motech_vfs_remount(vfs, at(p, sizeof(p), "pack"), nullptr, 0), MOTECH_OK);
    CHECK_EQ(motech_vfs_manifest(vfs, &b), MOTECH_OK);
    CHECK(motech_pack_digest_equal(&a, &b));
    motech_vfs_destroy(vfs);
}

static void test_config_links(void) {
    char dir[256];
    char p[256];
    (void)at(dir, sizeof(dir), "cfg");
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    MoTechConfig *cfg = motech_config_create(con, cvars, dir);
    CHECK(cfg != nullptr);
    motech_config_set_fs(cfg, motech_fs_posix());

    CHECK_EQ(motech_config_save(cfg, "ok.cfg"), MOTECH_OK);
    CHECK_EQ(motech_fs_posix()->kind(nullptr, at(p, sizeof(p), "cfg/ok.cfg")), MOTECH_FS_FILE);

    /* a link to a folder or a file outside the config folder cannot be written */
    CHECK_EQ(motech_config_save(cfg, "out/stolen.cfg"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_fs_posix()->kind(nullptr, at(p, sizeof(p), "outside/stolen.cfg")),
             MOTECH_FS_MISSING);
    CHECK_EQ(motech_config_save(cfg, "link.cfg"), MOTECH_ERR_INVALID);
    char *text = nullptr;
    CHECK_EQ(motech_config_read_file(cfg, "link.cfg", &text), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_read_file(cfg, "out/target.cfg", &text), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_save(cfg, "../stolen.cfg"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_config_save(cfg, "notes.txt"), MOTECH_ERR_INVALID);

    motech_config_destroy(cfg);
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

static void test_remove_link(const MoTechFs *fs) {
    char p[256];
    char link[256];
    (void)at(link, sizeof(link), "pack/base/images/sub");
    CHECK_EQ(fs->remove_all(fs->self, link), MOTECH_OK);
    CHECK_EQ(fs->kind(fs->self, link), MOTECH_FS_MISSING);
    /* the folder the link pointed to is untouched */
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "outside/secret.png")), MOTECH_FS_FILE);
}

int main(void) {
    test_begin();
    (void)snprintf(g_root, sizeof(g_root), "motech_fs_XXXXXX");
    if (mkdtemp(g_root) == nullptr) {
        (void)fprintf(stderr, "cannot create the scratch folder\n");
        return 1;
    }
    const MoTechFs *fs = motech_fs_posix();
    put(fs, "outside/secret.png", PNG, sizeof(PNG));
    put(fs, "outside/target.cfg", "keep", 4);
    put(fs, "pack/base/images/real.png", PNG, sizeof(PNG));
    put(fs, "pack/mods/placeholder/x", "x", 1);
    put(fs, "cfg/placeholder", "x", 1);
    link_to("../../../outside/secret.png", "pack/base/images/evil.png");
    link_to("../../../outside", "pack/base/images/sub");
    link_to("../../outside", "pack/mods/evilmod");
    link_to("../outside", "cfg/out");
    link_to("../outside/target.cfg", "cfg/link.cfg");

    test_fs_links(fs);
    test_fs_failures(fs);
    test_vfs_links(fs);
    test_config_links();
    test_remove_link(fs);

    CHECK_EQ(fs->remove_all(fs->self, g_root), MOTECH_OK);
    CHECK_EQ(fs->kind(fs->self, g_root), MOTECH_FS_MISSING);
    return test_finish();
}
