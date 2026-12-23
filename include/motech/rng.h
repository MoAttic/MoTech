#ifndef MOTECH_RNG_H
#define MOTECH_RNG_H

#include <stdint.h>

#include "motech/status.h"

/**
 * @module Deterministic random numbers: the seed contract shared by the engine and its games.
 * The header builds as C23 and as C++17.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* The cvar that pins the seed of a run: decimal, 0 draws boot entropy. */
#define MOTECH_CVAR_G_RNGSEED "g_rngSeed"

/**
 * The named streams every game shares.
 * @behavior Separates gameplay draws from cosmetic and menu demo draws, so a draw made per
 * rendered frame never shifts a gameplay result.
 * @invariant Each value names its own sequence. A game may use further values for its own needs.
 */
typedef enum MoTechRngStream : uint32_t {
    MOTECH_RNG_STREAM_GAMEPLAY = 0,
    MOTECH_RNG_STREAM_COSMETIC = 1,
    MOTECH_RNG_STREAM_DEMO = 2
} MoTechRngStream;

/**
 * One generator. The caller owns it, and the same seed and stream always give the same sequence
 * on every run and platform.
 * @behavior Holds the whole state of a SplitMix64 sequence.
 * @invariant Only motech_rng_seed, motech_rng_restore and the draw functions change the state.
 */
typedef struct MoTechRng {
    uint64_t state;
} MoTechRng;

/**
 * Sets the seed of one stream.
 * @behavior Sets the state from the seed and the stream. A null generator is ignored.
 * @invariant Equal seed and stream give equal sequences.
 */
void motech_rng_seed(MoTechRng *rng, uint64_t seed, uint32_t stream);
/**
 * Takes a snapshot for a save or a replay.
 * @behavior Returns the whole state of the generator.
 * @invariant The generator must not be null and is not changed.
 */
[[nodiscard]] uint64_t motech_rng_snapshot(const MoTechRng *rng);
/**
 * Restores a snapshot.
 * @behavior The next draws repeat those that followed the snapshot. A null generator is ignored.
 * @invariant Every value is a valid snapshot.
 */
void motech_rng_restore(MoTechRng *rng, uint64_t snapshot);
/**
 * Draws 32 bits.
 * @behavior Advances the generator and returns the next value.
 * @invariant The generator must not be null.
 */
[[nodiscard]] uint32_t motech_rng_next_u32(MoTechRng *rng);
/**
 * Draws an unbiased number in a half open range.
 * @behavior Writes a value from min up to, not including, end.
 * @invariant An end at or below min, or a null argument, returns MOTECH_ERR_INVALID and draws
 * nothing.
 */
[[nodiscard]] int motech_rng_range_u32(MoTechRng *rng, uint32_t min, uint32_t end, uint32_t *out);
/**
 * Draws a unit float.
 * @behavior Advances the generator and returns a value from 0 up to, not including, 1.
 * @invariant The generator must not be null.
 */
[[nodiscard]] float motech_rng_unit_f32(MoTechRng *rng);
/**
 * Reads a seed from text.
 * @behavior Accepts decimal digits only, so no sign, space or suffix, from 0 to 2^64 - 1.
 * @invariant A refused text returns MOTECH_ERR_INVALID and leaves the seed unchanged.
 */
[[nodiscard]] int motech_rng_parse_seed(const char *text, uint64_t *seed);

#ifdef __cplusplus
}
#endif

#endif
