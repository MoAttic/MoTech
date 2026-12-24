#ifndef MOTECH_SIPHASH_H
#define MOTECH_SIPHASH_H

#include "motech/net.h"

/*
 * The private hash under the address cookie, so its test can prove the published vectors.
 */

/**
 * SipHash 2-4 with 128 bit output.
 * @behavior Hashes `size` bytes of `data` with a 16 byte key into 16 bytes.
 * @invariant The same key and message give the same bytes on every processor.
 */
void motech_siphash128(const uint8_t key[MOTECH_NET_COOKIE_SECRET_BYTES], const uint8_t *data,
                       size_t size, uint8_t out[MOTECH_NET_COOKIE_BYTES]);

#endif
