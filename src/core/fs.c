#include "motech/fs.h"

#include <stdio.h>
#include <string.h>

constexpr size_t PATH_CAP = 4096;
/* The length of a drive name such as "C:". */
constexpr size_t DRIVE_LEN = 2;

/** Tells whether a path starts at a drive, as in "C:" or "C:/save". */
static bool has_drive(const char *path) {
    bool upper = path[0] >= 'A' && path[0] <= 'Z';
    bool lower = path[0] >= 'a' && path[0] <= 'z';
    bool letter = upper || lower;
    if (!letter || path[1] != ':') {
        return false;
    }
    return path[DRIVE_LEN] == 0 || path[DRIVE_LEN] == '/';
}

/** Tells whether a byte of a path separates two components. */
static bool is_separator(char c) {
    return c == '/' || c == '\\';
}

/**
 * Writes `<root>/<rel>` of a root that is not empty, with no second slash after a root that ends in
 * one. Returns false when the path does not fit, or when the join makes it start with two
 * separators that the root does not have, which Windows reads as the name of a server.
 */
static bool join(const char *root, const char *rel, char out[PATH_CAP]) {
    const char *slash = root[strlen(root) - 1] == '/' ? "" : "/";
    if (snprintf(out, PATH_CAP, "%s%s%s", root, slash, rel) >= (int)PATH_CAP) {
        return false;
    }
    bool server = is_separator(out[0]) && is_separator(out[1]);
    if (!server) {
        return true;
    }
    return is_separator(root[0]) && is_separator(root[1]);
}

/** Tells whether a relative path has a ".." component, which would climb out of its root. */
static bool climbs(const char *rel) {
    for (const char *p = rel; *p != 0;) {
        size_t n = strcspn(p, "/\\");
        if (n == 2 && p[0] == '.' && p[1] == '.') {
            return true;
        }
        p += n;
        p += *p != 0 ? 1 : 0;
    }
    return false;
}

/** Tells whether the last component of a relative path names a file: not empty and not ".". */
static bool names_file(const char *rel) {
    const char *last = rel;
    for (const char *p = rel; *p != 0; p++) {
        if (*p == '/' || *p == '\\') {
            last = p + 1;
        }
    }
    return last[0] != 0 && strcmp(last, ".") != 0;
}

/** True when the byte is the last one of a name, by either separator. */
static bool ends_name(const char *byte) {
    if (*byte == '/' || *byte == '\\') {
        return false;
    }
    return byte[1] == 0 || byte[1] == '/' || byte[1] == '\\';
}

bool motech_fs_contained(const MoTechFs *fs, const char *root, const char *rel) {
    /* an empty root would turn "<root>/<rel>" into a path from the root of the disk */
    char buf[PATH_CAP];
    bool refused = fs == nullptr || root == nullptr || rel == nullptr;
    refused = refused || root[0] == 0 || climbs(rel);
    if (refused || !join(root, rel, buf)) {
        return false;
    }
    size_t used = strlen(buf) - strlen(rel);
    /*
     * Look at the path up to every separator. A backslash separates on Windows and is part of a
     * name elsewhere, so the bytes stay as given and both readings are checked.
     */
    for (const char *p = rel; *p != 0; p++) {
        buf[used++] = *p;
        if (ends_name(p)) {
            buf[used] = 0;
            if (fs->kind(fs->self, buf) == MOTECH_FS_SYMLINK) {
                return false;
            }
        }
    }
    return true;
}

int motech_fs_mkdirs(const MoTechFs *fs, const char *path) {
    bool unnamed = fs == nullptr || path == nullptr || path[0] == 0;
    if (unnamed || strlen(path) >= PATH_CAP) {
        return MOTECH_ERR_INVALID;
    }
    char buf[PATH_CAP];
    memcpy(buf, path, strlen(path) + 1);
    char *first = buf + 1; /* a slash at the start is the root, which exists */
    if (has_drive(buf)) {
        if (strlen(buf) <= DRIVE_LEN + 1) {
            return MOTECH_OK;
        }
        first = buf + DRIVE_LEN + 1;
    }
    for (char *p = first; *p != 0; p++) {
        if (*p == '/') {
            *p = 0;
            int rc = fs->mkdir(fs->self, buf);
            *p = '/';
            if (rc != MOTECH_OK) {
                return rc;
            }
        }
    }
    return fs->mkdir(fs->self, buf);
}

/**
 * Creates the folders of `dir`, which is `root` or lies below it. An existing root and its parents
 * are the caller's and are never created again, since a junction or a mounted folder among them
 * reads as a link. A missing root is created with its parents.
 */
static int make_below(const MoTechFs *fs, const char *root, char *dir) {
    if (fs->kind(fs->self, root) == MOTECH_FS_MISSING) {
        return motech_fs_mkdirs(fs, dir);
    }
    size_t len = strlen(root);
    char *p = dir + (root[len - 1] == '/' ? len - 1 : len);
    while (*p != 0) {
        p++; /* past the slash */
        p += strcspn(p, "/");
        char kept = *p;
        *p = 0;
        int rc = fs->mkdir(fs->self, dir);
        *p = kept;
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

/** Creates the folders that hold the file at `path`, which lies below `root`. */
static int make_parents(const MoTechFs *fs, const char *root, const char *path) {
    char dir[PATH_CAP];
    memcpy(dir, path, strlen(path) + 1);
    char *slash = strrchr(dir, '/');
    if (slash == nullptr || slash == dir) {
        return MOTECH_OK;
    }
    *slash = 0;
    return make_below(fs, root, dir);
}

int motech_fs_write_file(const MoTechFs *fs, const char *root, const char *rel, const void *data,
                         size_t size) {
    bool missing_data = data == nullptr && size > 0;
    bool refused = fs == nullptr || root == nullptr || rel == nullptr;
    refused = refused || root[0] == 0 || !names_file(rel);
    if (refused || climbs(rel) || missing_data) {
        return MOTECH_ERR_INVALID;
    }
    char path[PATH_CAP];
    if (!join(root, rel, path)) {
        return MOTECH_ERR_INVALID;
    }
    int rc = make_parents(fs, root, path);
    return rc == MOTECH_OK ? fs->write(fs->self, path, data, size) : rc;
}
