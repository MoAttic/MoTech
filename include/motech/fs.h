#ifndef MOTECH_FS_H
#define MOTECH_FS_H

#include <stddef.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The file system seam. Every disk access of the engine MUST go through one table.
 */

/**
 * What lives at a path.
 * @behavior Tells a missing path, a file, a folder and a symbolic link apart.
 * @invariant MOTECH_FS_MISSING is 0, so a zeroed kind means no entry. The kind of a link is
 * MOTECH_FS_SYMLINK and the link is never followed.
 */
typedef enum MoTechFsKind {
    MOTECH_FS_MISSING = 0,
    MOTECH_FS_FILE,
    MOTECH_FS_DIR,
    MOTECH_FS_SYMLINK
} MoTechFsKind;

/* Called once per entry name of a folder. A nonzero return stops the listing and is returned. */
typedef int (*MoTechFsNameFn)(void *user, const char *name);

/**
 * File system seam. A test can lend an in memory table and never touch the disk.
 * motech_fs_host is the real one. Paths are UTF-8 and use '/' on every system. On Windows the real
 * one refuses a path that names an alternate data stream, or has any name that ends in a dot or a
 * space, which Windows would drop. There kind gives MOTECH_FS_MISSING and the other calls
 * MOTECH_ERR_IO, but write and remove_all give MOTECH_ERR_INVALID for such a name.
 * @behavior Bundles the file operations of the engine behind one function table.
 * @invariant Every disk access of the engine goes through a table of this type.
 */
typedef struct MoTechFs {
    void *self;
    MoTechFsKind (*kind)(void *self, const char *path);
    /*
     * Reads a whole file into a heap buffer with one extra NUL byte, free() it.
     * MOTECH_ERR_NOT_FOUND when absent, MOTECH_ERR_IO when it cannot be opened or read,
     * MOTECH_ERR_FORMAT when larger than `max`, MOTECH_ERR_NOMEM without memory and
     * MOTECH_ERR_INVALID when the path is a symbolic link, which is never followed.
     */
    int (*read)(void *self, const char *path, size_t max, void **data, size_t *size);
    /* Replaces a file in one step. The parent folder must exist. A symbolic link at the path
     * or at the temporary file is refused with MOTECH_ERR_INVALID. MOTECH_ERR_FULL tells that the
     * disk has no room left, and the old file stays. */
    int (*write)(void *self, const char *path, const void *data, size_t size);
    /* Creates one folder. The parent must exist. An existing folder is success. */
    int (*mkdir)(void *self, const char *path);
    /* Lists the names of a folder, without "." and "..". MOTECH_ERR_NOT_FOUND when absent,
     * MOTECH_ERR_IO when the folder cannot be read to its end and MOTECH_ERR_INVALID when the
     * path is a symbolic link, which is never followed. */
    int (*list)(void *self, const char *dir, MoTechFsNameFn fn, void *user);
    /* Removes a file or a folder with everything below it. A missing path is success. A path that
     * names the current folder or one above, such as "." or "a/..", or a root, such as "/" and on
     * Windows a drive, a volume or a share, returns MOTECH_ERR_INVALID and removes nothing. */
    int (*remove_all)(void *self, const char *path);
    /* Writes as write does, into a file that only the user of the process can read, such as a sign
     * in. A file that others could read before is replaced, never reused. */
    int (*write_private)(void *self, const char *path, const void *data, size_t size);
    /* Moves a file to another path in one step and replaces the file there, so no moment has
     * neither and a reader that holds the old one open keeps it. Both paths lie on one volume and
     * the folder of `to` must exist. MOTECH_ERR_NOT_FOUND when `from` is no file,
     * MOTECH_ERR_INVALID for a symbolic link at either path and MOTECH_ERR_IO when the system
     * refuses, such as Windows for a file that is open. A refused call changes nothing. */
    int (*move)(void *self, const char *from, const char *to);
} MoTechFs;

/**
 * The real disk.
 * @behavior Returns the table that reads and writes the real file system.
 * @invariant The table is static, never nullptr and never freed.
 */
[[nodiscard]] MOTECH_NONNULL(const MoTechFs *) motech_fs_host(void);

/**
 * Checks that no component of `rel` below `root` is a symbolic link.
 * @behavior Returns true when every existing component of `<root>/<rel>` below the root is not
 * a link. A component that does not exist yet passes. The root itself is not checked.
 * @invariant A link at any component below the root, a ".." component and an empty root give
 * false, so a path cannot leave the root. A backslash ends a component too. So does a `rel` that
 * would make the path start with two separators the root does not have.
 */
bool motech_fs_contained(const MoTechFs *fs, const char *root, const char *rel);
/**
 * Creates `path` and every missing parent folder.
 * @behavior Makes the whole folder chain and succeeds when it already exists. A drive root such
 * as `C:/` counts as present and is never created.
 * @invariant An existing folder of the chain is left as it is. A null argument, an empty path and
 * a path of 4096 bytes or more return MOTECH_ERR_INVALID.
 */
int motech_fs_mkdirs(const MoTechFs *fs, const char *path);
/**
 * Writes `<root>/<rel>`, creating the parent folders first.
 * @behavior Stores the bytes in one file below the root. Below an existing root only the folders of
 * `rel` are created, so a root behind a junction or a mounted folder takes files. A missing root is
 * created with its parents.
 * @invariant The file is replaced in one step through the table, never appended. An empty `root`,
 * a `rel` that ends in no file name, a ".." component and null data with a size return
 * MOTECH_ERR_INVALID and touch nothing. A `root` that ends in '/' gets no second one, and a `rel`
 * that would make the path start with two separators the root does not have is refused the same
 * way, since Windows would read them as a server name.
 */
int motech_fs_write_file(const MoTechFs *fs, const char *root, const char *rel, const void *data,
                         size_t size);

#endif
