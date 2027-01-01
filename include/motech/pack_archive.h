#ifndef MOTECH_PACK_ARCHIVE_H
#define MOTECH_PACK_ARCHIVE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/fs.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The reader of a stored ZIP archive, such as a pack. It opens a file of the disk, which it
 * maps into memory where the system allows it, or reads through a seam of the caller. A compressed,
 * encrypted, split or 64 bit archive is refused, and so is a name that could leave its folder.
 */

/**
 * Where the bytes of an archive come from.
 * @behavior Copies size bytes from an offset of the archive to out and returns MOTECH_OK.
 * @invariant The reader never asks for bytes past size. The source outlives the archive.
 */
typedef struct MoTechArchiveSource {
    void *self;
    uint64_t size;
    int (*read)(void *self, uint64_t at, void *out, size_t size);
} MoTechArchiveSource;

/**
 * An open archive.
 * @behavior Holds the sorted names of its files, a hash table over them and where each lies.
 * @invariant It reads no content before motech_archive_read asks for it.
 */
typedef struct MoTechArchive MoTechArchive;

/**
 * Opens an archive.
 * @behavior Reads the directory at the end of the archive. A folder entry is passed over.
 * @invariant Returns MOTECH_ERR_FORMAT for a broken directory, a name that stands twice and one
 * that is longer than 255 bytes, starts with a slash, holds a backslash or a NUL byte or has an
 * empty, "." or ".." part, MOTECH_ERR_UNSUPPORTED for a
 * compressed, encrypted, split or 64 bit archive, MOTECH_ERR_NOMEM without memory,
 * MOTECH_ERR_INVALID for a null argument and else the status of the source. A refused call leaves
 * no archive.
 */
[[nodiscard]] int motech_archive_open(const MoTechArchiveSource *source, MoTechArchive **out);

/**
 * Opens an archive file of the disk.
 * @behavior As motech_archive_open. With map the file is mapped into memory where the system gives
 * it, and else each read asks the disk. The archive owns the file.
 * @invariant Returns the statuses of motech_archive_open and of motech_file_view_open. Several
 * threads may read the archive at once.
 */
[[nodiscard]] int motech_archive_open_file(const char *path, bool map, MoTechArchive **out);

/**
 * Closes an archive.
 * @behavior Frees the directory and closes a file that it owns. The source of the caller stays.
 * @invariant A nullptr is accepted.
 */
void motech_archive_close(MoTechArchive *archive);

/**
 * Counts the files.
 * @behavior Returns the number of files in the archive.
 * @invariant The count never changes while the archive is open.
 */
size_t motech_archive_count(const MoTechArchive *archive);

/**
 * Names a file.
 * @behavior Returns the path at the index, in the order of the bytes of the names.
 * @invariant Returns nullptr past the end. The name lives as long as the archive.
 */
MOTECH_NULLABLE(const char *) motech_archive_name(const MoTechArchive *archive, size_t index);

/**
 * Looks for a file.
 * @behavior Returns true when the archive holds the path, found by its hash.
 * @invariant The case of the path counts.
 */
bool motech_archive_holds(const MoTechArchive *archive, const char *path);

/**
 * Reads a file.
 * @behavior Writes a new buffer with the bytes and one NUL byte after them, and the size without
 * it.
 * @invariant Returns MOTECH_ERR_NOT_FOUND for a path it lacks, MOTECH_ERR_FULL for a file above
 * most and MOTECH_ERR_FORMAT when the bytes do not have the checksum of the directory. The caller
 * releases the buffer with motech_archive_free.
 */
[[nodiscard]] int motech_archive_read(const MoTechArchive *archive, const char *path, size_t most,
                                      void **data, size_t *size);

/**
 * Reads a file without its checksum.
 * @behavior As motech_archive_read, at the cost of the copy alone. It is for an archive that was
 * proven, such as by motech_archive_verify.
 * @invariant Returns the statuses of motech_archive_read. Changed content is returned as it is.
 */
[[nodiscard]] int motech_archive_read_unchecked(const MoTechArchive *archive, const char *path,
                                                size_t most, void **data, size_t *size);

/**
 * Looks for a folder.
 * @behavior Returns true when a file lies below the folder. "" is the root, which always stands.
 * @invariant The folder has no slash at either end.
 */
bool motech_archive_holds_dir(const MoTechArchive *archive, const char *dir);

/**
 * Lists a folder.
 * @behavior Gives the name of each file and folder directly below dir once, "" for the root, in
 * the order of the names of the files. A name that is a file and a folder is given once.
 * @invariant A nonzero return of fn stops the listing and is returned. A folder that the archive
 * lacks gives MOTECH_OK and no name. MOTECH_ERR_INVALID for a null argument.
 */
[[nodiscard]] int motech_archive_list(const MoTechArchive *archive, const char *dir,
                                      MoTechFsNameFn fn, void *user);

/**
 * Proves every file.
 * @behavior Checks the own head, the bounds and the checksum of each file.
 * @invariant Returns MOTECH_ERR_FORMAT for a broken file, MOTECH_ERR_NOMEM without memory,
 * MOTECH_ERR_INVALID for a null archive and else the status of the source. When bad is not nullptr
 * it receives the name of the file that failed, or nullptr when none did.
 */
[[nodiscard]] int motech_archive_verify(const MoTechArchive *archive, const char **bad);

/**
 * Releases a buffer of motech_archive_read or motech_archive_read_unchecked.
 * @behavior Frees the bytes.
 * @invariant A nullptr is accepted.
 */
void motech_archive_free(void *data);

#endif
