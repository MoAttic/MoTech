#ifndef MOTECH_PACK_CRC32_H
#define MOTECH_PACK_CRC32_H

#include <stddef.h>
#include <stdint.h>

/**
 * @module The CRC-32 of ZIP and PNG files (polynomial 0xEDB88320), eight bytes a step by tables
 * that the compiler fills.
 */

/**
 * Carries a checksum on.
 * @behavior Returns the checksum of the bytes before, whose checksum is sum, and of these. 0 is
 * the checksum of no bytes.
 * @invariant Equal bytes give equal sums on every processor, however they are cut into calls.
 */
uint32_t motech_crc32(uint32_t sum, const uint8_t *bytes, size_t size);

#endif
