#include "gd_host.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "gd_paths.h"
#include "gd_text.h"

/** Largest file the loader reads, in bytes. */
enum { GD_MAX_FILE_BYTES = 4 * 1024 * 1024, GD_DIR_MODE = 0755, GD_CHUNK_BYTES = 4096 };

/** Reads an open stream to its end, closes it and hands out the text. */
static bool gd_read_stream(FILE *file, char **text, size_t *len) {
    GdBuf buf = {.data = nullptr, .len = 0, .cap = 0};
    char chunk[GD_CHUNK_BYTES];
    while (feof(file) == 0 && ferror(file) == 0) {
        size_t got = fread(chunk, 1, sizeof chunk, file);
        gd_buf_add(&buf, chunk, got);
    }
    bool ok = ferror(file) == 0;
    ok = fclose(file) == 0 && ok;
    if (!ok) {
        gd_buf_free(&buf);
    } else if (buf.data == nullptr) {
        gd_buf_puts(&buf, "");
    }
    *text = buf.data;
    *len = buf.len;
    return ok;
}

bool gd_host_read_file(const char *path, char **text, size_t *len) {
    FILE *file = fopen(path, "rb");
    return file != nullptr && gd_read_stream(file, text, len);
}

bool gd_host_read_input(char **text, size_t *len) {
    return gd_read_stream(stdin, text, len);
}

/** True when a folder name is hidden from the loader: version control or a build folder. */
static bool gd_skip_name(const char *name, const GdVec *skip) {
    bool hidden = name[0] == '.' && strcmp(name, ".github") != 0;
    bool build = strcmp(name, "build") == 0 || gd_starts_with(name, "build-") ||
                 gd_starts_with(name, "build_");
    build = build || gd_starts_with(name, "cmake-build");
    return hidden || build || gd_list_has(skip, name);
}

/** Reports a path that no check saw. A path that vanished since the listing is no error. */
static bool gd_unread(const char *abs, const char *rel) {
    struct stat info;
    if (lstat(abs, &info) != 0 && errno == ENOENT) {
        return true;
    }
    (void)fprintf(stderr, "guard: cannot read %s\n", rel);
    return false;
}

/** True for a file whose text some check reads. */
static bool gd_is_checked_text(const char *rel) {
    static const char *const exts[] = {".md", ".yml", ".yaml", ".txt", ".cmake", ".sh"};
    bool text = gd_is_source_ext(rel, true);
    for (size_t i = 0; !text && i < sizeof exts / sizeof exts[0]; i++) {
        text = gd_ends_with(rel, exts[i]);
    }
    return text;
}

/** Loads one regular file into the tree under its relative path. Large data files stay out. */
static bool gd_load_file(const char *abs, const char *rel, size_t size, GdTree *tree) {
    if (size > GD_MAX_FILE_BYTES) {
        return !gd_is_checked_text(rel) || gd_unread(abs, rel);
    }
    char *text = nullptr;
    size_t len = 0;
    bool read = gd_host_read_file(abs, &text, &len);
    if (read) {
        gd_tree_add(tree, rel, text, len);
    }
    free(text);
    return read || gd_unread(abs, rel);
}

static bool gd_walk(const char *abs, const char *rel, const GdVec *skip, GdTree *tree);

/**
 * Refuses a symbolic link that stands for a folder or a checked file, since the build follows it
 * and no check would. A link that the loader would leave out anyway passes.
 */
static bool gd_visit_link(const char *abs, const char *rel, const GdVec *skip) {
    struct stat target;
    bool folder = stat(abs, &target) == 0 && S_ISDIR(target.st_mode);
    bool ignored = folder ? gd_skip_name(gd_basename(rel), skip) : !gd_is_checked_text(rel);
    if (!ignored) {
        (void)fprintf(stderr, "guard: a symbolic link is not checked: %s\n", rel);
    }
    return ignored;
}

/** Loads one entry of a folder and everything below it. */
static bool gd_visit(const char *abs, const char *rel, const GdVec *skip, GdTree *tree) {
    struct stat info;
    if (lstat(abs, &info) != 0) {
        return gd_unread(abs, rel);
    }
    if (S_ISLNK(info.st_mode)) {
        return gd_visit_link(abs, rel, skip);
    }
    if (S_ISDIR(info.st_mode)) {
        return gd_skip_name(gd_basename(rel), skip) || gd_walk(abs, rel, skip, tree);
    }
    return !S_ISREG(info.st_mode) || gd_load_file(abs, rel, (size_t)info.st_size, tree);
}

/**
 * Joins two parts into a buffer of GD_PATH_CAP bytes. A path that does not fit is named and
 * refused, since a cut path would name another file or none.
 */
static bool gd_join_whole(const char *left, const char *right, char *out) {
    size_t slash = left[0] != '\0' ? 1 : 0;
    if (strlen(left) + slash + strlen(right) >= GD_PATH_CAP) {
        (void)fprintf(stderr, "guard: path too long: %s/%s\n", left, right);
        return false;
    }
    gd_join(left, right, out, GD_PATH_CAP);
    return true;
}

/** Walks one folder and everything below it. Goes on after a failure, to report every one. */
static bool gd_walk(const char *abs, const char *rel, const GdVec *skip, GdTree *tree) {
    DIR *dir = opendir(abs);
    if (dir == nullptr) {
        return gd_unread(abs, rel);
    }
    bool ok = true;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (entry == nullptr) {
            break;
        }
        const char *name = entry->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
            continue;
        }
        char child_abs[GD_PATH_CAP];
        char child_rel[GD_PATH_CAP];
        bool fits = gd_join_whole(abs, name, child_abs) && gd_join_whole(rel, name, child_rel);
        ok = fits && gd_visit(child_abs, child_rel, skip, tree) && ok;
    }
    if (errno != 0) {
        ok = gd_unread(abs, rel) && ok;
    }
    (void)closedir(dir);
    return ok;
}

bool gd_host_load_tree(const char *root, const GdVec *skip, GdTree *tree) {
    struct stat info;
    if (stat(root, &info) != 0 || !S_ISDIR(info.st_mode)) {
        return false;
    }
    bool ok = gd_walk(root, "", skip, tree);
    gd_tree_sort(tree);
    return ok;
}

/** Creates every folder of a path, one level at a time. */
static bool gd_make_dirs(const char *path) {
    char partial[GD_PATH_CAP];
    gd_copy(partial, sizeof partial, path);
    for (size_t i = 1; partial[i] != '\0'; i++) {
        if (partial[i] != '/') {
            continue;
        }
        partial[i] = '\0';
        if (mkdir(partial, GD_DIR_MODE) != 0 && errno != EEXIST) {
            return false;
        }
        partial[i] = '/';
    }
    return true;
}

bool gd_host_write_file(const char *root, const char *rel, const char *text, size_t len) {
    char path[GD_PATH_CAP];
    if (!gd_join_whole(root, rel, path) || !gd_make_dirs(path)) {
        return false;
    }
    FILE *file = fopen(path, "wb");
    if (file == nullptr) {
        return false;
    }
    bool ok = fwrite(text, 1, len, file) == len;
    return fclose(file) == 0 && ok;
}

bool gd_host_remove_file(const char *root, const char *rel) {
    char path[GD_PATH_CAP];
    if (!gd_join_whole(root, rel, path) || remove(path) != 0) {
        return false;
    }
    char dir[GD_PATH_CAP];
    gd_dirname(rel, dir, sizeof dir);
    while (dir[0] != '\0') {
        gd_join(root, dir, path, sizeof path);
        if (rmdir(path) != 0) {
            break;
        }
        char parent[GD_PATH_CAP];
        gd_dirname(dir, parent, sizeof parent);
        gd_copy(dir, sizeof dir, parent);
    }
    return true;
}
