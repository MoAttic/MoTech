#ifndef MOTECH_SHARED_RANDOM_H
#define MOTECH_SHARED_RANDOM_H

#include <stddef.h>
#include <stdint.h>

#include "motech/rng.h"
#include "motech/safety.h"
#include "motech/state.h"
#include "motech/status.h"

/**
 * @module The Shared layer of the random numbers: everything the simulation decides. One record
 * lives inside the simulation state and travels with every snapshot. Client, UI and renderer code
 * MUST NOT include this header.
 */

/*
 * Which draw to use.
 *
 * Keyed: code that a predicted input command can reach. The client, the host and a replayed tick
 * build the same key and receive the same numbers, in any call order.
 *
 * Authority: code that only the host runs, such as bot decisions. It is one plain sequence, so a
 * client never draws from it, and neither does a replay of predicted commands.
 *
 * A tag is a value of an enum that the game defines, one value per call site. Two call sites that
 * share a tag, a step and an entity receive the same numbers.
 *
 * The pointer and vector rules of motech/rng.h hold here too.
 */

/* The size of the canonical byte form, in bytes. */
#define MOTECH_SHARED_RANDOM_BYTES 24u
/* The label whose key starts the authority stream. No other sequence may use it. */
#define MOTECH_SHARED_RANDOM_AUTHORITY_LABEL "motech.shared.authority"

/**
 * The random state of one match.
 * @behavior Holds the match seed, the step counter and the authority stream.
 * @invariant It is plain data of exactly 24 bytes without padding. Its memory order is that of the
 * machine, so a save, a packet or a state hash uses motech_shared_random_write.
 */
typedef struct MoTechSharedRandom {
    uint64_t seed;
    uint64_t step;
    MoTechRng authority;
} MoTechSharedRandom;

static_assert(sizeof(MoTechSharedRandom) == MOTECH_SHARED_RANDOM_BYTES,
              "the shared record is exactly 24 bytes");

/**
 * Starts a match. The reseed hook of the game calls it.
 * @behavior Stores the seed, sets the step to 0 and seeds the authority stream with the key of
 * MOTECH_SHARED_RANDOM_AUTHORITY_LABEL.
 * @invariant The record must not be null. Equal seeds give equal records.
 * @vector The authority key is 0xE21C0B512D5026E7.
 * @vector Seed 0x1234567890ABCDEF: authority state 0x32D9C517B5A9655F.
 * @vector Seed 0: authority state 0x96F03E7870018728, first draw 0x1F7C9AC0.
 */
void motech_shared_random_start(MOTECH_NONNULL(MoTechSharedRandom *) shared, uint64_t seed);
/**
 * Moves to the next step. The simulation calls it once, at the top of each fixed tick.
 * @behavior Adds 1 to the step.
 * @invariant The record must not be null. The seed and the authority stream do not change.
 */
void motech_shared_random_advance(MOTECH_NONNULL(MoTechSharedRandom *) shared);
/**
 * Returns a generator for one key. World code passes the current step of the record. Predicted
 * participant code passes the sequence number of its input command.
 * @behavior Seeds a generator with the match seed and the step. It then seeds the result with the
 * state of that generator and the key (entity << 32) | tag.
 * @invariant The record must not be null and is not changed. Equal seed, step, entity and tag give
 * equal generators, whatever was drawn before.
 * @vector Seed 0x1234567890ABCDEF, step 1042, entity 3, tag 7: state 0x513FC48E086FD4A8, draws
 * 0xB43C91C1, 0xAF9E8DCA, 0x2F79286F.
 * @vector Same seed, step 1042, entity 3, tag 8: state 0x81A8DF7A7174371E, draws 0x13BD1E1D,
 * 0x763BAECD, 0x802AE8D6.
 * @vector Same seed, step 1042, entity 7, tag 3: state 0x5E97BCBD8019424B, draws 0xB6BAE56B,
 * 0x2897200E, 0x7135CC0E.
 * @vector Same seed, step 1043, entity 3, tag 7: state 0x934E9DF07BDB99E0, draws 0x4C1CD6F6,
 * 0x88B1EE1B, 0x78C52440.
 * @vector Same seed, step 0xFFFFFFFFFFFFFFFF, entity and tag 0xFFFFFFFF: state 0x30F620ABAAF15E6C,
 * draws 0x96B1B63C, 0x2B5111EA, 0x984CC1FF.
 */
[[nodiscard]] MoTechRng motech_shared_random_keyed(MOTECH_NONNULL(const MoTechSharedRandom *)
                                                       shared,
                                                   uint64_t step, uint32_t entity, uint32_t tag);
/**
 * Returns the stream for code that only the host runs.
 * @behavior Returns a pointer to the authority stream inside the record, so every draw from it
 * lands in the next snapshot.
 * @invariant The record must not be null. The pointer lives as long as the record.
 * @vector Seed 0x1234567890ABCDEF: draws 0x55586913, 0x6589C036, then state 0x6F48B88AB43E5D89,
 * then draw 0xE6FDACF5.
 */
[[nodiscard]] MoTechRng *motech_shared_random_authority(MOTECH_NONNULL(MoTechSharedRandom *)
                                                            shared MOTECH_BORROWED);
/**
 * Writes the canonical byte form for a save, a packet or a state hash.
 * @behavior Writes MOTECH_SHARED_RANDOM_BYTES bytes: the seed, the step and the authority state,
 * each as 8 bytes with the lowest byte first.
 * @invariant The bytes are equal on every platform. A null argument returns MOTECH_ERR_INVALID and
 * writes nothing. The caller provides room for all bytes.
 * @vector Seed 0x1234567890ABCDEF after start: EF CD AB 90 78 56 34 12 00 00 00 00 00 00 00 00
 * 5F 65 A9 B5 17 C5 D9 32.
 * @vector The same record after 3 advances and 2 authority draws: EF CD AB 90 78 56 34 12
 * 03 00 00 00 00 00 00 00 89 5D 3E B4 8A B8 48 6F.
 */
[[nodiscard]] int motech_shared_random_write(const MoTechSharedRandom *shared, uint8_t *bytes);
/**
 * Reads the canonical byte form back.
 * @behavior Restores the seed, the step and the authority stream, so every later draw repeats those
 * that followed the write.
 * @invariant A null argument returns MOTECH_ERR_INVALID and a size other than
 * MOTECH_SHARED_RANDOM_BYTES returns MOTECH_ERR_FORMAT. A refused call leaves the record unchanged.
 */
[[nodiscard]] int motech_shared_random_read(MoTechSharedRandom *shared, const uint8_t *bytes,
                                            size_t size);
/**
 * Makes the part "random" of the tick state.
 * @behavior Fills a part that saves, restores and hashes the canonical bytes of the record.
 * @invariant The record outlives the part. A null argument returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_shared_random_state_part(MoTechSharedRandom *shared, MoTechStatePart *out);

#endif
