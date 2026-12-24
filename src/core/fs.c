#include "motech/fs.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

constexpr size_t PATH_CAP = 4096;
constexpr size_t FIRST_READ = 4096;

static MoTechFsKind posix_kind(void *self, const char *path) {
    (void)self;
    struct stat st;
    if (lstat(path, &st) != 0) {
        return MOTECH_FS_MISSING;
    }
    if (S_ISLNK(st.st_mode)) {
        return MOTECH_FS_SYMLINK;
    }
    if (S_ISDIR(st.st_mode)) {
        return MOTECH_FS_DIR;
    }
    return S_ISREG(st.st_mode) ? MOTECH_FS_FILE : MOTECH_FS_MISSING;
}

/** Names why a path did not open: a link, nothing there, or a failure to reach it. */
static int open_status(int error) {
    if (error == ELOOP || error == EMLINK) {
        return MOTECH_ERR_INVALID;
    }
    return error == ENOENT || error == ENOTDIR ? MOTECH_ERR_NOT_FOUND : MOTECH_ERR_IO;
}

static int posix_read(void *self, const char *path, size_t max, void **data, size_t *size) {
    (void)self;
    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) {
        return open_status(errno);
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        (void)close(fd);
        return MOTECH_ERR_NOT_FOUND;
    }
    FILE *f = fdopen(fd, "rb");
    if (f == nullptr) {
        (void)close(fd);
        return MOTECH_ERR_NOMEM;
    }
    size_t cap = FIRST_READ;
    size_t len = 0;
    int rc = MOTECH_OK;
    unsigned char *buf = (unsigned char *)malloc(cap + 1);
    while (rc == MOTECH_OK && buf != nullptr) {
        len += fread(buf + len, 1, cap - len, f);
        if (ferror(f) != 0) {
            rc = MOTECH_ERR_IO;
        } else if (len > max) {
            rc = MOTECH_ERR_FORMAT;
        } else if (len < cap) {
            break; /* a short read is the end of the file */
        } else if (cap > SIZE_MAX / 2) {
            rc = MOTECH_ERR_NOMEM;
        } else {
            cap *= 2;
            unsigned char *bigger = (unsigned char *)realloc(buf, cap + 1);
            if (bigger == nullptr) {
                rc = MOTECH_ERR_NOMEM;
            } else {
                buf = bigger;
            }
        }
    }
    (void)fclose(f);
    if (buf == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    if (rc != MOTECH_OK) {
        free(buf);
        return rc;
    }
    buf[len] = 0;
    *data = buf;
    *size = len;
    return MOTECH_OK;
}

static int posix_write(void *self, const char *path, const void *data, size_t size) {
    (void)self;
    char tmp[PATH_CAP + 8];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) {
        return MOTECH_ERR_INVALID;
    }
    if (posix_kind(nullptr, path) == MOTECH_FS_SYMLINK ||
        posix_kind(nullptr, tmp) == MOTECH_FS_SYMLINK) {
        return MOTECH_ERR_INVALID;
    }
    (void)remove(tmp); /* a stale temporary file never carries over */
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0666);
    if (fd < 0) {
        return errno == ELOOP || errno == EMLINK ? MOTECH_ERR_INVALID : MOTECH_ERR_IO;
    }
    FILE *f = fdopen(fd, "wb");
    if (f == nullptr) {
        (void)close(fd);
        (void)remove(tmp);
        return MOTECH_ERR_IO;
    }
    bool ok = fwrite(data, 1, size, f) == size;
    ok = (fclose(f) == 0) && ok;
    if (!ok || rename(tmp, path) != 0) {
        (void)remove(tmp);
        return MOTECH_ERR_IO;
    }
    return MOTECH_OK;
}

static int posix_mkdir(void *self, const char *path) {
    (void)self;
    if (mkdir(path, 0777) == 0 || posix_kind(nullptr, path) == MOTECH_FS_DIR) {
        return MOTECH_OK;
    }
    return MOTECH_ERR_IO;
}

static int posix_list(void *self, const char *dir, MoTechFsNameFn fn, void *user) {
    (void)self;
    DIR *d = opendir(dir);
    if (d == nullptr) {
        return open_status(errno);
    }
    int rc = MOTECH_OK;
    while (rc == MOTECH_OK) {
        errno = 0; /* only errno tells a failed readdir from the end of the folder */
        const struct dirent *ent = readdir(d);
        if (ent == nullptr) {
            rc = errno != 0 ? MOTECH_ERR_IO : MOTECH_OK;
            break;
        }
        if (strcmp(ent->d_name, ".") != 0 && strcmp(ent->d_name, "..") != 0) {
            rc = fn(user, ent->d_name);
        }
    }
    (void)closedir(d);
    return rc;
}

static int remove_entry(const char *path, [[maybe_unused]] const struct stat *sb,
                        [[maybe_unused]] int flag, [[maybe_unused]] struct FTW *ftw) {
    return remove(path);
}

static int posix_remove_all(void *self, const char *path) {
    (void)self;
    MoTechFsKind kind = posix_kind(nullptr, path);
    if (kind == MOTECH_FS_MISSING) {
        return MOTECH_OK;
    }
    if (kind == MOTECH_FS_SYMLINK) {
        return remove(path) == 0 ? MOTECH_OK : MOTECH_ERR_IO; /* the link goes, never its target */
    }
    return nftw(path, remove_entry, 16, FTW_DEPTH | FTW_PHYS) == 0 ? MOTECH_OK : MOTECH_ERR_IO;
}

const MoTechFs *motech_fs_posix(void) {
    static const MoTechFs table = {nullptr,     posix_kind, posix_read,      posix_write,
                                   posix_mkdir, posix_list, posix_remove_all};
    return &table;
}

bool motech_fs_contained(const MoTechFs *fs, const char *root, const char *rel) {
    if (fs == nullptr || root == nullptr || rel == nullptr ||
        strlen(root) + strlen(rel) + 2 >= PATH_CAP) {
        return false;
    }
    char buf[PATH_CAP];
    size_t used = strlen(root);
    memcpy(buf, root, used + 1);
    for (const char *p = rel; *p != 0;) {
        size_t n = strcspn(p, "/");
        if (n > 0) {
            buf[used++] = '/';
            memcpy(buf + used, p, n);
            used += n;
            buf[used] = 0;
            if (fs->kind(fs->self, buf) == MOTECH_FS_SYMLINK) {
                return false;
            }
        }
        p += n;
        p += *p == '/' ? 1 : 0;
    }
    return true;
}

int motech_fs_mkdirs(const MoTechFs *fs, const char *path) {
    if (fs == nullptr || path == nullptr || path[0] == 0 || strlen(path) >= PATH_CAP) {
        return MOTECH_ERR_INVALID;
    }
    char buf[PATH_CAP];
    memcpy(buf, path, strlen(path) + 1);
    for (char *p = buf + 1; *p != 0; p++) {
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
    if (fs == nullptr || root == nullptr || rel == nullptr) {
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
