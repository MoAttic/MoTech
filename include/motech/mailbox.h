#ifndef MOTECH_MAILBOX_H
#define MOTECH_MAILBOX_H

#include <stddef.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module Lock free sharing of one small value between the threads of a game. Exactly one thread
 * publishes and any thread reads. No call waits for a lock, so a slow reader never holds back the
 * writer.
 */

/* The largest value that a mailbox holds, in bytes. */
#define MOTECH_MAILBOX_MAX_BYTES 256u

/**
 * The latest published value of one writer.
 * @behavior Holds whole copies of the value for readers on any thread.
 * @invariant A reader always gets one whole value, never a mix of two.
 */
typedef struct MoTechMailbox MoTechMailbox;

/**
 * Makes a mailbox.
 * @behavior Returns a mailbox of values of the size that holds a copy of the initial one.
 * @invariant Returns null for a null initial value, a size that is 0, above
 * MOTECH_MAILBOX_MAX_BYTES or no multiple of 8, and without memory. The caller frees it with
 * motech_mailbox_destroy.
 */
[[nodiscard]] MoTechMailbox *motech_mailbox_create(const void *initial, size_t bytes);

/**
 * Frees a mailbox.
 * @behavior Releases the memory of the mailbox. A null mailbox is ignored.
 * @invariant No thread may use the mailbox during or after this call.
 */
void motech_mailbox_destroy(MoTechMailbox *box);

/**
 * The writer thread shows a value to the readers.
 * @behavior Publishes a copy of the value.
 * @invariant One thread only publishes into a mailbox. Returns MOTECH_ERR_INVALID and publishes
 * nothing for a null argument or a size that is not that of the mailbox.
 */
int motech_mailbox_publish(MoTechMailbox *box, const void *value, size_t bytes);

/**
 * Any thread reads the value.
 * @behavior Writes a copy of the latest published value.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing for a null argument or a size that is
 * not that of the mailbox.
 */
int motech_mailbox_read(const MoTechMailbox *box, void *out, size_t bytes);

#endif
