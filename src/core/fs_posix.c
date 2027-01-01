#include "motech/file_view.h"
#include "motech/fs.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/**
 * @module The disk of a POSIX system behind the file system seam. It MUST keep every rule of the
 * table and never follow a symbolic link at the last part of a path.
 */

/* The longest path in bytes, with its NUL byte. */
constexpr size_t PATH_CAP = 4096;
constexpr char TMP_SUFFIX[] = ".tmp";
constexpr size_t FIRST_READ = 4096;
/* The access bits before the umask of the process takes some away. */
constexpr mode_t FILE_ACCESS = 0666;
constexpr mode_t PRIVATE_ACCESS = 0600;
constexpr mode_t DIR_ACCESS = 0777;
/* How many folders a removal holds open at once. */
constexpr int REMOVE_OPEN_DIRS = 16;

/**
 * Copies a path without the slashes and "." components at its end. A link followed by one of them
 * would be followed. Returns false when the path does not fit.
 */
static bool trim_end(const char *path, char out[PATH_CAP]) {
    size_t len = strlen(path);
    if (len >= PATH_CAP) {
        return false;
    }
    while (len > 1) {
        bool dot_entry = path[len - 1] == '.' && path[len - 2] == '/';
        if (path[len - 1] != '/' && !dot_entry) {
            break;
        }
        len--;
    }
    memcpy(out, path, len);
    out[len] = 0;
    return true;
}

/** Names what lies at a path without following a link. */
static MoTechFsKind posix_kind([[maybe_unused]] void *self, const char *path) {
    struct stat st;
    char trimmed[PATH_CAP];
    if (trim_end(path, trimmed) && lstat(trimmed, &st) == 0 && S_ISLNK(st.st_mode)) {
        return MOTECH_FS_SYMLINK;
    }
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

/** Doubles a read buffer, which always has one more byte than its capacity says. */
static bool grow(unsigned char **buf, size_t *cap) {
    if (*cap > SIZE_MAX / 2 - 1) {
        return false;
    }
    unsigned char *bigger = (unsigned char *)realloc(*buf, *cap * 2 + 1);
    if (bigger == nullptr) {
        return false;
    }
    *buf = bigger;
    *cap *= 2;
    return true;
}

/** Reads an open file to its end into a new buffer with one NUL byte after the data. */
static int read_stream(FILE *f, size_t max, void **data, size_t *size) {
    size_t cap = FIRST_READ;
    size_t len = 0;
    int rc = MOTECH_OK;
    unsigned char *buf = (unsigned char *)malloc(cap + 1);
    if (buf == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    while (rc == MOTECH_OK) {
        len += fread(buf + len, 1, cap - len, f);
        if (ferror(f) != 0) {
            rc = MOTECH_ERR_IO;
        } else if (len > max) {
            rc = MOTECH_ERR_FORMAT;
        } else if (len < cap) {
            break; /* a short read is the end of the file */
        } else if (!grow(&buf, &cap)) {
            rc = MOTECH_ERR_NOMEM;
        }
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

/** Reads a whole regular file and refuses a link. */
static int posix_read([[maybe_unused]] void *self, const char *path, size_t max, void **data,
                      size_t *size) {
    if (posix_kind(nullptr, path) == MOTECH_FS_SYMLINK) {
        return MOTECH_ERR_INVALID;
    }
    /* a pipe with no writer would hold a blocking open for ever */
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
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
    int rc = read_stream(f, max, data, size);
    if (fclose(f) != 0 && rc == MOTECH_OK) {
        free(*data);
        *data = nullptr;
        *size = 0;
        rc = MOTECH_ERR_IO;
    }
    return rc;
}

/** Tells whether a path ends in a name. Without one the temporary file would be some other file. */
static bool has_name(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *last = slash != nullptr ? slash + 1 : path;
    return last[0] != 0 && strcmp(last, ".") != 0 && strcmp(last, "..") != 0;
}

/** Names why a write failed: no room on the disk, or anything else. */
static int write_status(int error) {
    return error == ENOSPC || error == EDQUOT ? MOTECH_ERR_FULL : MOTECH_ERR_IO;
}

/** Ends a failed write: removes the temporary file and reports one that stayed behind. */
static int abandon_write(const char *tmp, int error) {
    return remove(tmp) == 0 ? write_status(error) : MOTECH_ERR_EXISTS;
}

/** Writes a new temporary file and removes it again when a byte is lost. */
static int write_new(const char *tmp, const void *data, size_t size, mode_t access) {
    (void)unlink(tmp); /* a stale temporary file never carries over, and a folder stays */
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, access);
    if (fd < 0) {
        return errno == ELOOP || errno == EMLINK ? MOTECH_ERR_INVALID : write_status(errno);
    }
    FILE *f = fdopen(fd, "wb");
    if (f == nullptr) {
        (void)close(fd);
        return abandon_write(tmp, 0);
    }
    bool ok = size == 0 || fwrite(data, 1, size, f) == size;
    int error = ok ? 0 : errno;
    if (fclose(f) != 0 && ok) {
        ok = false;
        error = errno;
    }
    return ok ? MOTECH_OK : abandon_write(tmp, error);
}

/** Replaces a file through a temporary file beside it and one rename. */
static int replace_file(const char *path, const void *data, size_t size, mode_t access) {
    char tmp[PATH_CAP + sizeof(TMP_SUFFIX)];
    bool missing_data = data == nullptr && size > 0;
    if (!has_name(path) || missing_data) {
        return MOTECH_ERR_INVALID;
    }
    size_t len = strlen(path);
    if (len > sizeof(tmp) - sizeof(TMP_SUFFIX)) {
        return MOTECH_ERR_INVALID;
    }
    memcpy(tmp, path, len);
    memcpy(tmp + len, TMP_SUFFIX, sizeof(TMP_SUFFIX));
    if (posix_kind(nullptr, path) == MOTECH_FS_SYMLINK ||
        posix_kind(nullptr, tmp) == MOTECH_FS_SYMLINK) {
        return MOTECH_ERR_INVALID;
    }
    int rc = write_new(tmp, data, size, access);
    if (rc != MOTECH_OK) {
        return rc;
    }
    return rename(tmp, path) == 0 ? MOTECH_OK : abandon_write(tmp, errno);
}

/** Moves a file over another one of the same disk. */
static int posix_move([[maybe_unused]] void *self, const char *from, const char *to) {
    MoTechFsKind source = posix_kind(nullptr, from);
    if (source == MOTECH_FS_SYMLINK || posix_kind(nullptr, to) == MOTECH_FS_SYMLINK) {
        return MOTECH_ERR_INVALID;
    }
    if (source != MOTECH_FS_FILE) {
        return MOTECH_ERR_NOT_FOUND;
    }
    return rename(from, to) == 0 ? MOTECH_OK : MOTECH_ERR_IO;
}

/** Replaces a file that takes its access from the umask of the process. */
static int posix_write([[maybe_unused]] void *self, const char *path, const void *data,
                       size_t size) {
    return replace_file(path, data, size, FILE_ACCESS);
}

/** Replaces a file that its owner alone can read. */
static int posix_write_private([[maybe_unused]] void *self, const char *path, const void *data,
                               size_t size) {
    return replace_file(path, data, size, PRIVATE_ACCESS);
}

/** Creates one folder and accepts one that exists. */
static int posix_mkdir([[maybe_unused]] void *self, const char *path) {
    if (mkdir(path, DIR_ACCESS) == 0 || posix_kind(nullptr, path) == MOTECH_FS_DIR) {
        return MOTECH_OK;
    }
    return MOTECH_ERR_IO;
}

/** Gives each name of a folder to the callback until it stops the listing. */
static int posix_list([[maybe_unused]] void *self, const char *dir, MoTechFsNameFn fn, void *user) {
    if (posix_kind(nullptr, dir) == MOTECH_FS_SYMLINK) {
        return MOTECH_ERR_INVALID;
    }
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

/** Removes one entry of a tree walk, a folder after everything below it. */
static int remove_entry(const char *path, [[maybe_unused]] const struct stat *sb,
                        [[maybe_unused]] int flag, [[maybe_unused]] struct FTW *ftw) {
    return remove(path);
}

bool motech_fs_is_root(const char *path);

/**
 * Tells whether a path names the root. It is no part of the public API: test_fs declares it too, to
 * prove the refusal without ever giving a root to a removal.
 */
bool motech_fs_is_root(const char *path) {
    char trimmed[PATH_CAP];
    return path != nullptr && trim_end(path, trimmed) && strcmp(trimmed, "/") == 0;
}

/** Removes a file, a link or a whole folder and never enters the target of a link. */
static int posix_remove_all([[maybe_unused]] void *self, const char *path) {
    char trimmed[PATH_CAP];
    if (!trim_end(path, trimmed) || motech_fs_is_root(trimmed)) {
        return MOTECH_ERR_INVALID; /* a root would take the whole disk with it */
    }
    const char *slash = strrchr(trimmed, '/');
    const char *last = slash != nullptr ? slash + 1 : trimmed;
    if (strcmp(last, ".") == 0 || strcmp(last, "..") == 0) {
        return MOTECH_ERR_INVALID; /* it names the current folder or one above, and no entry */
    }
    struct stat st;
    if (lstat(trimmed, &st) != 0) {
        /* only an absent path is already removed */
        return errno == ENOENT || errno == ENOTDIR ? MOTECH_OK : MOTECH_ERR_IO;
    }
    if (!S_ISDIR(st.st_mode)) {
        return unlink(trimmed) == 0 ? MOTECH_OK : MOTECH_ERR_IO; /* a link goes, not its target */
    }
    return nftw(trimmed, remove_entry, REMOVE_OPEN_DIRS, FTW_DEPTH | FTW_PHYS) == 0 ? MOTECH_OK
                                                                                    : MOTECH_ERR_IO;
}

const MoTechFs *motech_fs_host(void) {
    static const MoTechFs table = {
        .kind = posix_kind,
        .read = posix_read,
        .write = posix_write,
        .mkdir = posix_mkdir,
        .list = posix_list,
        .remove_all = posix_remove_all,
        .write_private = posix_write_private,
        .move = posix_move,
    };
    return &table;
}

/** An open file: its descriptor, its size and its mapping. */
struct MoTechFileView {
    int fd;
    uint64_t size;
    void *bytes; /* the mapping, or nullptr */
};

/** Takes the facts of an open descriptor and maps it where asked. */
static int fill_view(MoTechFileView *view, bool map) {
    struct stat st;
    if (fstat(view->fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        return MOTECH_ERR_IO;
    }
    view->size = (uint64_t)st.st_size;
    if (map && view->size > 0 && view->size <= SIZE_MAX) {
        void *bytes = mmap(nullptr, (size_t)view->size, PROT_READ, MAP_PRIVATE, view->fd, 0);
        view->bytes = bytes == MAP_FAILED ? nullptr : bytes;
    }
    return MOTECH_OK;
}

int motech_file_view_open(const char *path, bool map, MoTechFileView **out) {
    if (path == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechFileView *view = (MoTechFileView *)calloc(1, sizeof *view);
    if (view == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    /* a pipe with no writer would hold a blocking open for ever */
    view->fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (view->fd < 0) {
        int error = errno;
        free(view);
        return error == ENOENT || error == ENOTDIR ? MOTECH_ERR_NOT_FOUND : MOTECH_ERR_IO;
    }
    int status = fill_view(view, map);
    if (status == MOTECH_OK) {
        *out = view;
    } else {
        motech_file_view_close(view);
    }
    return status;
}

void motech_file_view_close(MoTechFileView *view) {
    if (view == nullptr) {
        return;
    }
    if (view->bytes != nullptr) {
        (void)munmap(view->bytes, (size_t)view->size);
    }
    (void)close(view->fd);
    free(view);
}

uint64_t motech_file_view_size(const MoTechFileView *view) {
    return view->size;
}

const uint8_t *motech_file_view_bytes(const MoTechFileView *view) {
    return (const uint8_t *)view->bytes;
}

int motech_file_view_read(const MoTechFileView *view, uint64_t at, void *out, size_t size) {
    if (view == nullptr || at > view->size || size > view->size - at) {
        return MOTECH_ERR_INVALID;
    }
    uint8_t *to = (uint8_t *)out;
    for (size_t done = 0; done < size;) {
        ssize_t got = pread(view->fd, to + done, size - done, (off_t)(at + done));
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            return MOTECH_ERR_IO;
        }
        done += (size_t)got;
    }
    return MOTECH_OK;
}
