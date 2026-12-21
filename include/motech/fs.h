#ifndef MOTECH_FS_H
#define MOTECH_FS_H

#include <stddef.h>

#include "motech/status.h"

/*
 * File system seam. Every disk access of the engine goes through one of these
 * tables, so a test can lend an in memory table and never touch the disk.
 * motech_fs_posix is the real one. Paths use '/' and are passed through as given.
 */
typedef enum MoTechFsKind { MOTECH_FS_MISSING = 0, MOTECH_FS_FILE, MOTECH_FS_DIR } MoTechFsKind;

/* Called once per entry name of a folder. A nonzero return stops the listing and is returned. */
typedef int (*MoTechFsNameFn)(void *user, const char *name);

typedef struct MoTechFs {
    void *self;
    MoTechFsKind (*kind)(void *self, const char *path);
    /*
     * Reads a whole file into a heap buffer with one extra NUL byte, free() it.
     * MOTECH_ERR_NOT_FOUND when absent, MOTECH_ERR_FORMAT when larger than `max`.
     */
    int (*read)(void *self, const char *path, size_t max, void **data, size_t *size);
    /* Replaces a file in one step. The parent folder must exist. */
    int (*write)(void *self, const char *path, const void *data, size_t size);
    /* Creates one folder. The parent must exist. An existing folder is success. */
    int (*mkdir)(void *self, const char *path);
    /* Lists the names of a folder, without "." and "..". */
    int (*list)(void *self, const char *dir, MoTechFsNameFn fn, void *user);
    /* Removes a file or a folder with everything below it. A missing path is success. */
    int (*remove_all)(void *self, const char *path);
} MoTechFs;

/* The real disk. */
[[nodiscard]] const MoTechFs *motech_fs_posix(void);

/* Creates `path` and every missing parent folder. */
int motech_fs_mkdirs(const MoTechFs *fs, const char *path);
/* Writes `<root>/<rel>`, creating the parent folders first. */
int motech_fs_write_file(const MoTechFs *fs, const char *root, const char *rel, const void *data,
                         size_t size);

#endif
