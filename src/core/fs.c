#include "motech/fs.h"

#include <stdio.h>
#include <string.h>

constexpr size_t PATH_CAP = 4096;
/* The length of a drive name such as "C:". */
constexpr size_t DRIVE_LEN = 2;

/** Tells whether a path starts at a drive, as in "C:" or "C:/save". */
static bool has_drive(const char *path) {
    bool letter = (path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z');
    return letter && path[1] == ':' && (path[DRIVE_LEN] == 0 || path[DRIVE_LEN] == '/');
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

bool motech_fs_contained(const MoTechFs *fs, const char *root, const char *rel) {
    /* an empty root would turn "<root>/<rel>" into a path from the root of the disk */
    if (fs == nullptr || root == nullptr || rel == nullptr || root[0] == 0 ||
        strlen(root) + strlen(rel) + 2 >= PATH_CAP || climbs(rel)) {
        return false;
    }
    char buf[PATH_CAP];
    size_t used = strlen(root);
    memcpy(buf, root, used + 1);
    buf[used++] = '/';
    /*
     * Look at the path up to every separator. A backslash separates on Windows and is part of a
     * name elsewhere, so the bytes stay as given and both readings are checked.
     */
    for (const char *p = rel; *p != 0; p++) {
        buf[used++] = *p;
        bool ends = *p != '/' && *p != '\\' && (p[1] == 0 || p[1] == '/' || p[1] == '\\');
        if (ends) {
            buf[used] = 0;
            if (fs->kind(fs->self, buf) == MOTECH_FS_SYMLINK) {
                return false;
            }
        }
    }
    return true;
}

int motech_fs_mkdirs(const MoTechFs *fs, const char *path) {
    if (fs == nullptr || path == nullptr || path[0] == 0 || strlen(path) >= PATH_CAP) {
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

int motech_fs_write_file(const MoTechFs *fs, const char *root, const char *rel, const void *data,
                         size_t size) {
    if (fs == nullptr || root == nullptr || rel == nullptr || root[0] == 0 || !names_file(rel) ||
        climbs(rel) || (data == nullptr && size > 0)) {
        return MOTECH_ERR_INVALID;
    }
    char path[PATH_CAP];
    if (snprintf(path, sizeof(path), "%s/%s", root, rel) >= (int)sizeof(path)) {
        return MOTECH_ERR_INVALID;
    }
    char dir[PATH_CAP];
    memcpy(dir, path, strlen(path) + 1);
    char *slash = strrchr(dir, '/');
    if (slash != nullptr && slash != dir) {
        *slash = 0;
        int rc = motech_fs_mkdirs(fs, dir);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return fs->write(fs->self, path, data, size);
}
