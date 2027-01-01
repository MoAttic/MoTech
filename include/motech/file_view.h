#ifndef MOTECH_FILE_VIEW_H
#define MOTECH_FILE_VIEW_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module A file of the disk opened for reading at any place, mapped into memory where asked and
 * the system allows it. It is for a file too large to read whole.
 */

/**
 * An open file.
 * @behavior Holds the file, its size and its mapping when it has one.
 * @invariant The size never changes while it is open. Several threads may read it at once.
 */
typedef struct MoTechFileView MoTechFileView;

/**
 * Opens a regular file for reading.
 * @behavior Follows a symbolic link. With map the bytes are mapped into memory on a POSIX system
 * that gives the mapping, and else every read asks the disk.
 * @invariant Returns MOTECH_ERR_NOT_FOUND when absent, MOTECH_ERR_IO when it does not open or is
 * no regular file, MOTECH_ERR_NOMEM without memory and MOTECH_ERR_INVALID for a null argument.
 * A refused call leaves no view. No child process inherits the file.
 */
[[nodiscard]] int motech_file_view_open(const char *path, bool map, MoTechFileView **out);

/**
 * Closes a file.
 * @behavior Unmaps and closes it.
 * @invariant A nullptr is accepted.
 */
void motech_file_view_close(MoTechFileView *view);

/**
 * Sizes a file.
 * @behavior Returns the bytes of the file when it was opened.
 * @invariant The result never changes.
 */
uint64_t motech_file_view_size(const MoTechFileView *view);

/**
 * Lends the mapping.
 * @behavior Returns every byte of the file, or nullptr when it is not mapped.
 * @invariant The bytes live as long as the view and are never written.
 */
MOTECH_NULLABLE(const uint8_t *) motech_file_view_bytes(const MoTechFileView *view);

/**
 * Reads a range.
 * @behavior Copies size bytes from an offset of the file to out.
 * @invariant Returns MOTECH_ERR_INVALID for a range past the end and MOTECH_ERR_IO when the disk
 * gives fewer bytes.
 */
[[nodiscard]] int motech_file_view_read(const MoTechFileView *view, uint64_t at, void *out,
                                        size_t size);

#endif
