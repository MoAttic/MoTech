#ifndef MOTECH_PACK_FAULT_H
#define MOTECH_PACK_FAULT_H

#include <stddef.h>

/**
 * @module The reason why a reader refuses a document of a pack, in words for the person who made
 * the pack. A game puts the name of the file before it.
 */

/* The bytes of a reason, the NUL included. */
constexpr size_t MOTECH_PACK_FAULT_BYTES = 192;

/**
 * The reason of a refusal.
 * @behavior Holds what the reader found first.
 * @invariant The caller hands over an empty one. The text is always terminated, and it stays empty
 * when nothing was refused or when memory ran out.
 */
typedef struct MoTechPackFault {
    char text[MOTECH_PACK_FAULT_BYTES];
} MoTechPackFault;

#endif
