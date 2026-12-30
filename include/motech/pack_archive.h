#ifndef MOTECH_PACK_ARCHIVE_H
#define MOTECH_PACK_ARCHIVE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The reader of a pack that is one stored ZIP archive. It reads through a seam of the
 * caller, so a host maps the file, reads it from disk or holds it in memory. A compressed,
 * encrypted, split or 64 bit archive is refused, and so is a name that is no pack path.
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
 * @behavior Holds the sorted names of its files and where each lies.
 * @invariant It reads no content before motech_archive_read asks for it.
 */
typedef struct MoTechArchive MoTechArchive;

/**
 * Opens an archive.
 * @behavior Reads the directory at the end of the archive. A folder entry is passed over.
 * @invariant Returns MOTECH_ERR_FORMAT for a broken directory, a name that
 * motech_pack_path_valid refuses and one that stands twice, MOTECH_ERR_UNSUPPORTED for a
 * compressed, encrypted, split or 64 bit archive, MOTECH_ERR_NOMEM without memory,
 * MOTECH_ERR_INVALID for a null argument and else the status of the source. A refused call leaves
 * no archive.
 */
[[nodiscard]] int motech_archive_open(const MoTechArchiveSource *source, MoTechArchive **out);

/**
 * Closes an archive.
 * @behavior Frees the directory. The source stays with the caller.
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
 * @behavior Returns true when the archive holds the path.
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
 * Releases a buffer of motech_archive_read.
 * @behavior Frees the bytes.
 * @invariant A nullptr is accepted.
 */
void motech_archive_free(void *data);

#endif
