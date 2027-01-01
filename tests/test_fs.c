#include "check.h"
#include "motech/config.h"
#include "motech/console.h"
#include "motech/cvar.h"
#include "motech/fs.h"
#include "motech/pack.h"

#include <unistd.h>

#ifdef __linux__
#include <sys/stat.h>
#endif
#ifdef _WIN32
#include <direct.h>
#endif

/*
 * Symbolic link escapes against a real file system. This is the one test that needs one, because
 * only a real file system has links. It works in a fresh folder and removes it at the end. On Linux
 * that folder is in memory, since a busy disk can hold one rename past the time limit of the test.
 */

static const unsigned char PNG[33] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0,
                                      13,   'I', 'H', 'D', 'R',  0,    0,    0,    1, 0, 0,
                                      0,    1,   8,   6,   0,    0,    0,    0,    0, 0, 0};

static char g_root[64];

static const char *at(char *buf, size_t cap, const char *rel) {
    test_format(buf, cap, "%s/%s", g_root, rel);
    return buf;
}

static void put(const MoTechFs *fs, const char *rel, const void *data, size_t size) {
    CHECK_EQ(motech_fs_write_file(fs, g_root, rel, data, size), MOTECH_OK);
}

static void link_to(const char *target, const char *rel, bool folder) {
    char path[256];
    CHECK(test_host_symlink(target, at(path, sizeof(path), rel), folder));
}

/* The folders a fake table was asked to create, each with a bar after it. */
static int record_mkdir(void *self, const char *path) {
    test_append((char *)self, 256, path);
    test_append((char *)self, 256, "|");
    return MOTECH_OK;
}

/* A drive and the root of a drive exist, so only the folders below them are created. */
static void test_mkdirs_roots(void) {
    static const struct {
        const char *path;
        const char *made;
    } cases[] = {{"C:/save/cfg", "C:/save|C:/save/cfg|"},
                 {"d:/x", "d:/x|"},
                 {"C:", ""},
                 {"C:/", ""},
                 {"/a/b", "/a|/a/b|"},
                 {"a/b", "a|a/b|"},
                 {"C:x/y", "C:x|C:x/y|"}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char made[256] = "";
        const MoTechFs fake = {.self = made, .mkdir = record_mkdir};
        CHECK_EQ(motech_fs_mkdirs(&fake, cases[i].path), MOTECH_OK);
        CHECK_STR(made, cases[i].made);
    }
}

static MoTechFsKind all_missing(void *, const char *) {
    return MOTECH_FS_MISSING;
}

static int count_write(void *self, const char *, const void *, size_t) {
    (*(int *)self)++;
    return MOTECH_OK;
}

static int any_mkdir(void *, const char *) {
    return MOTECH_OK;
}

static int record_write(void *self, const char *path, const void *, size_t) {
    return record_mkdir(self, path);
}

/* No relative path climbs out of its root, and a refused write reaches no table function. */
static void test_climbing_paths(void) {
    int writes = 0;
    const MoTechFs fake = {.self = &writes, .kind = all_missing, .write = count_write};
    static const char *const bad[] = {"..", "../x", "a/../../x", "a/..", "a\\..\\x", "//.."};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(!motech_fs_contained(&fake, "root", bad[i]));
        CHECK_EQ(motech_fs_write_file(&fake, "root", bad[i], "x", 1), MOTECH_ERR_INVALID);
    }
    CHECK(motech_fs_contained(&fake, "root", "..a/b../.../."));
    CHECK_EQ(motech_fs_write_file(&fake, "root", "", "x", 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_fs_write_file(&fake, "root", "x", nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(writes, 0);

    /* a path past the size limit is refused, never cut */
    static char long_rel[5000];
    memset(long_rel, 'n', sizeof(long_rel) - 1);
    CHECK(!motech_fs_contained(&fake, "root", long_rel));
    CHECK_EQ(motech_fs_write_file(&fake, "root", long_rel, "x", 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_fs_mkdirs(&fake, long_rel), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_fs_mkdirs(&fake, ""), MOTECH_ERR_INVALID);
}

/* The paths a fake table was asked about, each with a bar after it. */
static MoTechFsKind record_kind(void *self, const char *path) {
    (void)record_mkdir(self, path);
    return MOTECH_FS_MISSING;
}

/* A path with no file name or no root is refused, and every separator ends a checked component. */
static void test_edge_names(void) {
    int writes = 0;
    const MoTechFs fake = {.self = &writes, .kind = all_missing, .write = count_write};
    static const char *const bad[] = {".", "a/", "a\\", "a/.", "/"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_fs_write_file(&fake, "root", bad[i], "x", 1), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_fs_write_file(&fake, "", "x", "x", 1), MOTECH_ERR_INVALID);
    CHECK(!motech_fs_contained(&fake, "", "x"));
    CHECK_EQ(writes, 0);

    char asked[256] = "";
    const MoTechFs spy = {.self = asked, .kind = record_kind};
    CHECK(motech_fs_contained(&spy, "r", "a\\b//c/"));
    CHECK_STR(asked, "r/a|r/a\\b|r/a\\b//c|");
}

static int stop_at_first(void *user, const char *name) {
    (void)name;
    (*(int *)user)++;
    return MOTECH_ERR_FULL;
}

/* A root that ends in a slash gets no second one, which Windows would read as a server name. */
static void test_slash_roots(void) {
    static const struct {
        const char *root;
        const char *rel;
        const char *asked;
    } cases[] = {{"/", "a", "/a|"}, {"/", "a/b", "/a|/a/b|"}, {"r/", "a", "r/a|"}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char asked[256] = "";
        const MoTechFs spy = {.self = asked, .kind = record_kind};
        CHECK(motech_fs_contained(&spy, cases[i].root, cases[i].rel));
        CHECK_STR(asked, cases[i].asked);
    }
    char made[256] = "";
    int writes = 0;
    const MoTechFs maker = {
        .self = made, .kind = all_missing, .mkdir = record_mkdir, .write = record_write};
    CHECK_EQ(motech_fs_write_file(&maker, "/", "x", "x", 1), MOTECH_OK);
    CHECK_EQ(motech_fs_write_file(&maker, "/", "a/x", "x", 1), MOTECH_OK);
    CHECK_EQ(motech_fs_write_file(&maker, "r/", "x", "x", 1), MOTECH_OK);
    CHECK_STR(made, "/x|/a|/a/x|r|r/x|");

    /* a relative path that starts with a separator would double the one of the root */
    const MoTechFs fake = {
        .self = &writes, .kind = all_missing, .mkdir = any_mkdir, .write = count_write};
    static const char *const bad[] = {"/x", "\\x"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(!motech_fs_contained(&fake, "/", bad[i]));
        CHECK_EQ(motech_fs_write_file(&fake, "/", bad[i], "x", 1), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(writes, 0);
}

static MoTechFsKind all_folders(void *, const char *) {
    return MOTECH_FS_DIR;
}

/* Below an existing root only the folders of the relative path are created. */
static void test_existing_root(void) {
    char made[256] = "";
    const MoTechFs maker = {
        .self = made, .kind = all_folders, .mkdir = record_mkdir, .write = record_write};
    CHECK_EQ(motech_fs_write_file(&maker, "/mnt/r", "x", "x", 1), MOTECH_OK);
    CHECK_EQ(motech_fs_write_file(&maker, "/mnt/r", "a/b/x", "x", 1), MOTECH_OK);
    CHECK_EQ(motech_fs_write_file(&maker, "r/", "a/x", "x", 1), MOTECH_OK);
    CHECK_STR(made, "/mnt/r/x|/mnt/r/a|/mnt/r/a/b|/mnt/r/a/b/x|r/a|r/a/x|");
}

/* A table whose folders or writes fail, with a count of what reached it. */
typedef struct Failing {
    int mkdirs, writes;
    int fail_mkdir_at; /* the call that fails, 0 for none */
    int write_status;
} Failing;

static int failing_mkdir(void *self, const char *) {
    Failing *f = self;
    return ++f->mkdirs == f->fail_mkdir_at ? MOTECH_ERR_IO : MOTECH_OK;
}

static int failing_write(void *self, const char *, const void *, size_t) {
    Failing *f = self;
    f->writes++;
    return f->write_status;
}

/* The first failure of a table stops the call and is returned as it is. */
static void test_table_failures(void) {
    Failing f = {.fail_mkdir_at = 2};
    const MoTechFs fake = {
        .self = &f, .kind = all_missing, .mkdir = failing_mkdir, .write = failing_write};
    CHECK_EQ(motech_fs_mkdirs(&fake, "a/b/c"), MOTECH_ERR_IO);
    CHECK_EQ(f.mkdirs, 2);
    f = (Failing){.fail_mkdir_at = 1};
    CHECK_EQ(motech_fs_write_file(&fake, "root", "a/x", "x", 1), MOTECH_ERR_IO);
    CHECK_EQ(f.writes, 0);
    f = (Failing){.write_status = MOTECH_ERR_FULL};
    CHECK_EQ(motech_fs_write_file(&fake, "root", "x", nullptr, 0), MOTECH_ERR_FULL);
    CHECK_EQ(f.writes, 1);

    f = (Failing){0};
    CHECK_EQ(motech_fs_mkdirs(nullptr, "a"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_fs_mkdirs(&fake, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_fs_write_file(nullptr, "root", "x", "x", 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_fs_write_file(&fake, nullptr, "x", "x", 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_fs_write_file(&fake, "root", nullptr, "x", 1), MOTECH_ERR_INVALID);
    CHECK(!motech_fs_contained(&fake, nullptr, "x"));
    CHECK(!motech_fs_contained(&fake, "root", nullptr));
    CHECK_EQ(f.mkdirs + f.writes, 0);
}

/* The longest path has 4095 bytes. One more is refused, never cut. */
static void test_path_limit(void) {
    Failing f = {0};
    const MoTechFs fake = {
        .self = &f, .kind = all_missing, .mkdir = failing_mkdir, .write = failing_write};
    static char rel[4097];
    memset(rel, 'n', 4093); /* "r/" and these are 4095 bytes */
    CHECK(motech_fs_contained(&fake, "r", rel));
    CHECK_EQ(motech_fs_write_file(&fake, "r", rel, "x", 1), MOTECH_OK);
    CHECK_EQ(f.writes, 1);
    rel[4093] = 'n';
    CHECK(!motech_fs_contained(&fake, "r", rel));
    CHECK_EQ(motech_fs_write_file(&fake, "r", rel, "x", 1), MOTECH_ERR_INVALID);
    CHECK_EQ(f.writes, 1);
    memset(rel, 'n', 4095);
    rel[4095] = 0;
    CHECK_EQ(motech_fs_mkdirs(&fake, rel), MOTECH_OK);
    rel[4095] = 'n';
    CHECK_EQ(motech_fs_mkdirs(&fake, rel), MOTECH_ERR_INVALID);
}

/* The check behind the refusal of a root, private to the disk of each system. */
bool motech_fs_is_root(const char *path);

/*
 * Every spelling of a root is named as one. No root is ever given to a removal here unless it holds
 * nothing, so a broken refusal can delete nothing.
 */
static void test_is_root(void) {
#ifdef _WIN32
    static const char *const roots[] = {"/",
                                        "\\",
                                        "C:/",
                                        "C:\\",
                                        "C:/.",
                                        "\\\\?\\C:\\",
                                        "\\\\?\\C:",
                                        "//?/C:/",
                                        "//server/share",
                                        "\\\\server\\share\\",
                                        "\\\\?\\UNC\\server\\share\\",
                                        "\\\\?\\Volume{0}\\"};
    static const char *const others[] = {
        "", "C:/a", "C:/a/b", "//server/share/a", "\\\\?\\C:\\a", "\\\\?\\UNC\\server\\share\\a"};
#else
    static const char *const roots[] = {"/", "//", "///", "/.", "//./"};
    static const char *const others[] = {"", ".", "a", "a/", "/a", "//a", "/.a"};
#endif
    for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); i++) {
        CHECK(motech_fs_is_root(roots[i]));
    }
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        CHECK(!motech_fs_is_root(others[i]));
    }
    CHECK(!motech_fs_is_root(nullptr));
}

#ifdef _WIN32
/* A removal of a root is refused. Only a drive and a share that do not exist are given to it. */
static void test_remove_roots(const MoTechFs *fs) {
    uint32_t used = _getdrives();
    char letter = 'Y';
    while (letter > 'C' && (used & (1U << (letter - 'A'))) != 0) {
        letter--;
    }
    if (letter <= 'C') {
        CHECK(false); /* never remove a drive that exists */
        return;
    }
    char slash[] = "?:/";
    char back[] = "?:\\";
    char full[] = "\\\\?\\?:\\";
    slash[0] = back[0] = full[4] = letter;
    const char *const paths[] = {slash, back, full, "//motech-no-host/share"};
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        CHECK_EQ(fs->remove_all(fs->self, paths[i]), MOTECH_ERR_INVALID);
    }
}
#endif

static bool change_folder(const char *path) {
#ifdef _WIN32
    return _chdir(path) == 0;
#else
    return chdir(path) == 0;
#endif
}

/* A removal of the current folder or the one above is refused before anything is deleted. */
static void test_remove_dots(const MoTechFs *fs) {
    char p[256];
    put(fs, "here/inner/keep", "keep", 4);
    if (!change_folder(at(p, sizeof(p), "here/inner"))) {
        CHECK(false); /* never remove "." from a folder the test does not own */
        return;
    }
    static const char *const dots[] = {".", "./", "./.", ".//.", "..", "../", "../."};
    for (size_t i = 0; i < sizeof(dots) / sizeof(dots[0]); i++) {
        CHECK_EQ(fs->remove_all(fs->self, dots[i]), MOTECH_ERR_INVALID);
        CHECK_EQ(fs->kind(fs->self, "keep"), MOTECH_FS_FILE);
    }
#ifdef _WIN32
    /* the system drops dots and spaces, and a drive alone names its current folder */
    char drive[] = "?:";
    drive[0] = (char)('A' + _getdrive() - 1);
    const char *const windows[] = {".\\", "...", ". ", drive};
    for (size_t i = 0; i < sizeof(windows) / sizeof(windows[0]); i++) {
        CHECK_EQ(fs->remove_all(fs->self, windows[i]), MOTECH_ERR_INVALID);
        CHECK_EQ(fs->kind(fs->self, "keep"), MOTECH_FS_FILE);
    }
#endif
    CHECK(change_folder("../../.."));
}

/* A listing never goes through a link, and a path ending in dots takes no other file with it. */
static void test_links_and_dots(const MoTechFs *fs) {
    char p[256];
    int seen = 0;
    put(fs, "dots/real/..tmp", "mine", 4);
    link_to("real", "dots/link", true);
    static const char *const through[] = {"dots/link", "dots/link/", "dots/link/."};
    for (size_t i = 0; i < sizeof(through) / sizeof(through[0]); i++) {
        CHECK_EQ(fs->list(fs->self, at(p, sizeof(p), through[i]), stop_at_first, &seen),
                 MOTECH_ERR_INVALID);
    }
    CHECK_EQ(seen, 0);
    static const char *const nameless[] = {"dots/real/.", "dots/real/.."};
    for (size_t i = 0; i < sizeof(nameless) / sizeof(nameless[0]); i++) {
        CHECK_EQ(fs->write(fs->self, at(p, sizeof(p), nameless[i]), "x", 1), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "dots/real/..tmp")), MOTECH_FS_FILE);
}

#ifdef _WIN32
/* No stream and no second spelling of a name is written, and a server is passed through. */
static void test_windows_names(const MoTechFs *fs) {
    char p[256];
    void *data = nullptr;
    size_t size = 0;
    put(fs, "win/file", "keep", 4);
    static const char *const streams[] = {"win/file:extra", "win/file::$DATA"};
    for (size_t i = 0; i < sizeof(streams) / sizeof(streams[0]); i++) {
        CHECK_EQ(fs->write(fs->self, at(p, sizeof(p), streams[i]), "x", 1), MOTECH_ERR_IO);
        CHECK_EQ(fs->read(fs->self, p, 64, &data, &size), MOTECH_ERR_IO);
        CHECK_EQ(fs->kind(fs->self, p), MOTECH_FS_MISSING);
    }
    static const char *const aliases[] = {"win/file.", "win/file ", "win./file", "win /file"};
    int seen = 0;
    for (size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); i++) {
        CHECK_EQ(fs->write(fs->self, at(p, sizeof(p), aliases[i]), "x", 1), MOTECH_ERR_INVALID);
        CHECK_EQ(fs->mkdir(fs->self, p), MOTECH_ERR_IO);
        CHECK_EQ(fs->read(fs->self, p, 64, &data, &size), MOTECH_ERR_IO);
        CHECK_EQ(fs->kind(fs->self, p), MOTECH_FS_MISSING);
        CHECK_EQ(fs->list(fs->self, p, stop_at_first, &seen), MOTECH_ERR_IO);
        CHECK_EQ(fs->remove_all(fs->self, p), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(fs->remove_all(fs->self, at(p, sizeof(p), "win./")), MOTECH_ERR_INVALID);
    CHECK_EQ(seen, 0);
    CHECK_EQ(fs->read(fs->self, at(p, sizeof(p), "win/file"), 4, &data, &size), MOTECH_OK);
    CHECK(data != nullptr && memcmp(data, "keep", 5) == 0);
    free(data);
    CHECK_EQ(fs->mkdir(fs->self, "//motech-no-host"), MOTECH_OK);
}
#endif

/* A private file shuts out every other user, also when it replaces a file that did not. */
static void test_private_file(const MoTechFs *fs) {
    char p[256];
    void *data = nullptr;
    size_t size = 0;
    put(fs, "private/sign_in", "open", 4);
    CHECK_EQ(fs->write_private(fs->self, at(p, sizeof(p), "private/sign_in"), "shut", 4),
             MOTECH_OK);
    CHECK(test_host_private(p));
    CHECK_EQ(fs->read(fs->self, p, 4, &data, &size), MOTECH_OK);
    CHECK(data != nullptr && memcmp(data, "shut", 5) == 0);
    free(data);
    link_to("sign_in", "private/link", false);
    CHECK_EQ(fs->write_private(fs->self, at(p, sizeof(p), "private/link"), "x", 1),
             MOTECH_ERR_INVALID);
}

/* A slash after a link never leads through it, and odd entries neither block nor survive. */
static void test_fs_edges(const MoTechFs *fs) {
    char p[256];
    void *data = nullptr;
    size_t size = 0;
    put(fs, "edge/real/keep", "keep", 4);
    link_to("real", "edge/link", true);
    /* a root that is a link takes new folders, a link below the root never does */
    CHECK_EQ(motech_fs_write_file(fs, at(p, sizeof(p), "edge/link"), "new/file", "x", 1),
             MOTECH_OK);
    CHECK_EQ(motech_fs_write_file(fs, g_root, "edge/link/other/file", "x", 1), MOTECH_ERR_IO);
    static const char *const through[] = {"edge/link/", "edge/link/.", "edge/link//./"};
    for (size_t i = 0; i < sizeof(through) / sizeof(through[0]); i++) {
        CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), through[i])), MOTECH_FS_SYMLINK);
        CHECK_EQ(fs->read(fs->self, p, 64, &data, &size), MOTECH_ERR_INVALID);
    }
    /* a slash after a file asks for a folder, so there is nothing to read */
    static const char *const past_file[] = {"edge/real/keep/", "edge/real/keep/.",
                                            "edge/real/keep//./"};
    for (size_t i = 0; i < sizeof(past_file) / sizeof(past_file[0]); i++) {
        CHECK_EQ(fs->read(fs->self, at(p, sizeof(p), past_file[i]), 64, &data, &size),
                 MOTECH_ERR_NOT_FOUND);
    }
    static const char *const above[] = {"edge/real/..", "edge/real/../", "edge/real/..//./"};
    for (size_t i = 0; i < sizeof(above) / sizeof(above[0]); i++) {
        CHECK_EQ(fs->remove_all(fs->self, at(p, sizeof(p), above[i])), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(fs->remove_all(fs->self, at(p, sizeof(p), "edge/link/")), MOTECH_OK);
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "edge/link")), MOTECH_FS_MISSING);
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "edge/real/keep")), MOTECH_FS_FILE);

    /* a path with no name at its end writes nothing and takes no other file with it */
    put(fs, "edge/real/.tmp", "mine", 4);
    CHECK_EQ(fs->write(fs->self, at(p, sizeof(p), "edge/real/"), "x", 1), MOTECH_ERR_INVALID);
    CHECK_EQ(fs->write(fs->self, "", "x", 1), MOTECH_ERR_INVALID);
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "edge/real/.tmp")), MOTECH_FS_FILE);
    CHECK_EQ(fs->write(fs->self, at(p, sizeof(p), "edge/n"), nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(fs->write(fs->self, p, nullptr, 0), MOTECH_OK);

    /* an empty folder where the temporary file goes is kept */
    CHECK_EQ(fs->mkdir(fs->self, at(p, sizeof(p), "edge/f.tmp")), MOTECH_OK);
    CHECK_EQ(fs->write(fs->self, at(p, sizeof(p), "edge/f"), "x", 1), MOTECH_ERR_IO);
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "edge/f.tmp")), MOTECH_FS_DIR);

#ifdef __linux__
    /* a pipe with no writer is refused at once, and a removal really removes it */
    CHECK_EQ(mkfifo(at(p, sizeof(p), "edge/pipe"), 0600), 0);
    CHECK_EQ(fs->read(fs->self, p, 64, &data, &size), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(fs->remove_all(fs->self, p), MOTECH_OK);
    CHECK_EQ(access(p, F_OK), -1);
#endif
    CHECK(data == nullptr);

#ifdef _WIN32
    /* a backslash separates here, and the system would drop a last part of dots */
    CHECK_EQ(fs->remove_all(fs->self, at(p, sizeof(p), "edge\\real\\..")), MOTECH_ERR_INVALID);
    CHECK_EQ(fs->write(fs->self, at(p, sizeof(p), "edge/real\\"), "x", 1), MOTECH_ERR_INVALID);
    CHECK_EQ(fs->write(fs->self, at(p, sizeof(p), "edge/real/."), "x", 1), MOTECH_ERR_INVALID);
    CHECK_EQ(fs->read(fs->self, at(p, sizeof(p), "edge/real/keep\\"), 64, &data, &size),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(fs->kind(fs->self, at(p, sizeof(p), "edge/real/keep")), MOTECH_FS_FILE);
#endif

    /* a path the disk refuses is not reported as removed */
    char name[400];
    memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = 0;
    CHECK_EQ(fs->remove_all(fs->self, name), MOTECH_ERR_IO);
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

/* Content comes back byte for byte with a NUL after it, and `max` is the last size that fits. */
static void test_fs_content(const MoTechFs *fs) {
    static const char TEXT[] = "one\r\ntwo\n\x1a end";
    const size_t size = sizeof(TEXT) - 1;
    char path[256];
    char tmp[256];
    (void)at(path, sizeof(path), "cfg/gr\xc3\xbc\xc3\x9f.txt");
    (void)at(tmp, sizeof(tmp), "cfg/gr\xc3\xbc\xc3\x9f.txt.tmp");
    void *data = nullptr;
    size_t got = 0;
    CHECK_EQ(fs->write(fs->self, tmp, "stale", 5), MOTECH_OK);
    CHECK_EQ(fs->write(fs->self, path, "a much longer first version", 27), MOTECH_OK);
    CHECK_EQ(fs->write(fs->self, path, TEXT, size), MOTECH_OK);
    CHECK_EQ(fs->kind(fs->self, tmp), MOTECH_FS_MISSING);
    CHECK_EQ(fs->read(fs->self, path, size - 1, &data, &got), MOTECH_ERR_FORMAT);
    CHECK(data == nullptr);
    CHECK_EQ(fs->read(fs->self, path, size, &data, &got), MOTECH_OK);
    CHECK_EQ(got, size);
    CHECK(data != nullptr && memcmp(data, TEXT, size + 1) == 0);
    free(data);
    data = nullptr;
    CHECK_EQ(fs->write(fs->self, path, "", 0), MOTECH_OK);
    CHECK_EQ(fs->read(fs->self, path, 0, &data, &got), MOTECH_OK);
    CHECK_EQ(got, 0u);
    free(data);
    data = nullptr;
    CHECK_EQ(fs->read(fs->self, g_root, size, &data, &got), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(fs->remove_all(fs->self, path), MOTECH_OK);
    CHECK_EQ(fs->remove_all(fs->self, path), MOTECH_OK);
}

/* A move replaces a file in one step, and a reader that has the old one open keeps it. */
static void test_fs_move(const MoTechFs *fs) {
    char from[256];
    char to[256];
    char p[256];
    void *data = nullptr;
    size_t size = 0;
    put(fs, "move/new", "new", 3);
    put(fs, "move/old", "old", 3);
    (void)at(from, sizeof(from), "move/new");
    (void)at(to, sizeof(to), "move/old");
    void *held = test_host_hold(to);
    CHECK(held != nullptr);
#ifdef _WIN32
    CHECK_EQ(fs->move(fs->self, from, to), MOTECH_ERR_IO);
    CHECK(held != nullptr && test_host_held(held, "old"));
    CHECK_EQ(fs->move(fs->self, from, to), MOTECH_OK);
#else
    CHECK_EQ(fs->move(fs->self, from, to), MOTECH_OK);
    CHECK(held != nullptr && test_host_held(held, "old"));
#endif
    CHECK_EQ(fs->kind(fs->self, from), MOTECH_FS_MISSING);
    CHECK_EQ(fs->read(fs->self, to, 3, &data, &size), MOTECH_OK);
    CHECK(data != nullptr && memcmp(data, "new", 4) == 0);
    free(data);
    CHECK_EQ(fs->move(fs->self, from, to), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(fs->move(fs->self, at(p, sizeof(p), "move"), to), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(fs->move(fs->self, to, at(p, sizeof(p), "move/none/file")), MOTECH_ERR_IO);
    link_to("old", "move/link", false);
    CHECK_EQ(fs->move(fs->self, at(p, sizeof(p), "move/link"), from), MOTECH_ERR_INVALID);
    CHECK_EQ(fs->move(fs->self, to, at(p, sizeof(p), "move/link")), MOTECH_ERR_INVALID);
    CHECK_EQ(fs->kind(fs->self, to), MOTECH_FS_FILE);
}

/*
 * A name the disk refuses is a failure and says so. The open call of the Node file system of
 * Emscripten cuts each part of a path to 255 bytes, so no name is refused there.
 */
static void test_fs_long_names([[maybe_unused]] const MoTechFs *fs) {
#ifndef __EMSCRIPTEN__
    char name[400];
    memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = 0;
    void *data = nullptr;
    size_t size = 0;
    int seen = 0;
    CHECK_EQ(fs->read(fs->self, name, 64, &data, &size), MOTECH_ERR_IO);
    CHECK(data == nullptr);
    CHECK_EQ(fs->list(fs->self, name, stop_at_first, &seen), MOTECH_ERR_IO);
    CHECK_EQ(seen, 0);
#ifndef _WIN32
    /* 4096 bytes still reach the disk, which refuses the name */
    char longest[4097];
    memset(longest, 'n', sizeof(longest) - 1);
    longest[sizeof(longest) - 1] = 0;
    CHECK_EQ(fs->write(fs->self, longest, "x", 1), MOTECH_ERR_IO);
#endif
#endif
}

/* Only an absent path is not found. */
static void test_fs_failures(const MoTechFs *fs) {
    char p[256];
    void *data = nullptr;
    size_t size = 0;
    int seen = 0;
    CHECK_EQ(fs->read(fs->self, at(p, sizeof(p), "cfg/none.cfg"), 64, &data, &size),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(fs->read(fs->self, at(p, sizeof(p), "cfg/placeholder/x"), 64, &data, &size),
             MOTECH_ERR_NOT_FOUND);
    CHECK(data == nullptr);
    CHECK_EQ(fs->list(fs->self, at(p, sizeof(p), "none"), stop_at_first, &seen),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(seen, 0);
    CHECK_EQ(fs->list(fs->self, at(p, sizeof(p), "cfg"), stop_at_first, &seen), MOTECH_ERR_FULL);
    CHECK_EQ(seen, 1);
#ifndef _WIN32
    /* a path longer than 4096 bytes is refused before it reaches the disk */
    char longest[4098];
    memset(longest, 'n', sizeof(longest) - 1);
    longest[sizeof(longest) - 1] = 0;
    CHECK_EQ(fs->write(fs->self, longest, "x", 1), MOTECH_ERR_INVALID);
#endif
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
    motech_config_set_fs(cfg, motech_fs_host());

    CHECK_EQ(motech_config_save(cfg, "ok.cfg"), MOTECH_OK);
    CHECK_EQ(motech_fs_host()->kind(nullptr, at(p, sizeof(p), "cfg/ok.cfg")), MOTECH_FS_FILE);

    /* a link to a folder or a file outside the config folder cannot be written */
    CHECK_EQ(motech_config_save(cfg, "out/stolen.cfg"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_fs_host()->kind(nullptr, at(p, sizeof(p), "outside/stolen.cfg")),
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

/* Moves to the file system in memory. Without one the test stays in the current folder. */
static void enter_memory_folder(void) {
#ifdef __linux__
    if (chdir("/dev/shm") != 0) {
        (void)fprintf(stderr, "no /dev/shm, the test uses the current folder\n");
    }
#endif
}

int main(void) {
    test_begin();
    enter_memory_folder();
    if (!test_host_scratch_dir(g_root, sizeof(g_root))) {
        (void)fprintf(stderr, "cannot create the scratch folder\n");
        return 1;
    }
    const MoTechFs *fs = motech_fs_host();
    put(fs, "outside/secret.png", PNG, sizeof(PNG));
    put(fs, "outside/target.cfg", "keep", 4);
    put(fs, "pack/base/images/real.png", PNG, sizeof(PNG));
    put(fs, "pack/mods/placeholder/x", "x", 1);
    put(fs, "cfg/placeholder", "x", 1);
    link_to("../../../outside/secret.png", "pack/base/images/evil.png", false);
    link_to("../../../outside", "pack/base/images/sub", true);
    link_to("../../outside", "pack/mods/evilmod", true);
    link_to("../outside", "cfg/out", true);
    link_to("../outside/target.cfg", "cfg/link.cfg", false);

    test_private_file(fs);
    test_mkdirs_roots();
    test_climbing_paths();
    test_edge_names();
    test_slash_roots();
    test_existing_root();
    test_table_failures();
    test_path_limit();
    test_is_root();
#ifdef _WIN32
    test_remove_roots(fs);
#endif
    test_remove_dots(fs);
    test_fs_edges(fs);
    test_links_and_dots(fs);
#ifdef _WIN32
    test_windows_names(fs);
#endif
    test_fs_links(fs);
    test_fs_content(fs);
    test_fs_move(fs);
    test_fs_long_names(fs);
    test_fs_failures(fs);
    test_vfs_links(fs);
    test_config_links();
    test_remove_link(fs);

    CHECK_EQ(fs->remove_all(fs->self, g_root), MOTECH_OK);
    CHECK_EQ(fs->kind(fs->self, g_root), MOTECH_FS_MISSING);
    return test_finish();
}
