#ifndef MOTECH_RNG_H
#define MOTECH_RNG_H

#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module Deterministic random numbers: one generator, its keys and the distribution helpers that
 * every layer shares. The simulation MUST draw through motech/shared_random.h. A client or UI
 * module keeps a MoTechRng of its own and never saves it with the match.
 */

/*
 * Rules that hold for every function below.
 *
 * Failure: a function that returns a status checks its arguments first. A refused call returns
 * MOTECH_ERR_INVALID, writes nothing and draws nothing. A function that returns a value or void
 * has no way to refuse, so its pointers must not be null.
 *
 * Floats: every float operation is a single IEEE 754 binary32 add, subtract or multiply, rounded
 * to nearest. An implementation never fuses two of them and never keeps extra precision.
 *
 * Vectors: each @vector line is a known answer that every platform and every other implementation
 * must reproduce. "Fresh" means a generator that motech_rng_seed just started with the seed
 * 0x1234567890ABCDEF and the key 0. Floats are given by their bit patterns.
 */

/* The cvar that pins the seed of a run: decimal, 0 draws boot entropy. */
#define MOTECH_CVAR_G_RNGSEED "g_rngSeed"

/**
 * One generator of random numbers. The caller owns it, and the same seed and key always give the
 * same sequence on every run and platform.
 * @behavior Holds the whole state of a SplitMix64 sequence in 8 bytes.
 * @invariant It is plain data, so a copy replays the draws of the original. Every state is valid.
 */
typedef struct MoTechRng {
    uint64_t state;
} MoTechRng;

static_assert(sizeof(MoTechRng) == sizeof(uint64_t), "a generator is exactly 8 bytes");

/**
 * Turns a text label into a key at start up, so each Local module owns a sequence of its own.
 * @behavior Returns the 64 bit FNV-1a hash of the bytes of the label, without its terminator.
 * @invariant The label must not be null. Equal labels give equal keys on every platform. The label
 * "motech.shared.authority" belongs to the Shared layer.
 * @vector "" gives 0xCBF29CE484222325, "a" gives 0xAF63DC4C8601EC8C.
 * @vector "foobar" gives 0x85944171F73967E8, "menu" gives 0x42FF01A2E311EE9A.
 */
[[nodiscard]] uint64_t motech_rng_key(MOTECH_NONNULL(const char *) label);
/**
 * Starts a sequence from the seed of the run and a key.
 * @behavior Sets the state to mix(mix(seed) + key), where mix is the SplitMix64 finalizer.
 * @invariant The generator must not be null. Equal seed and key give equal sequences, and two keys
 * under one seed never give the same state.
 * @vector Seed 0, key 0: state 0, draws 0xE220A839, 0x6E789E6A, 0x06C45D18, 0xF88BB8A8.
 * @vector Seed 0x1234567890ABCDEF, key 0: state 0x9C4DA3D43E3C6037, draws 0x19220DB7, 0x1DAE857B,
 * 0x40EE5A5E, 0x2E0BE2A9.
 * @vector Seed 0x1234567890ABCDEF, key 1: state 0x00D01BEA48593C82, draws 0xADE2B484, 0x00C69EB3,
 * 0xAC5D5F6E, 0xBFE11F58.
 * @vector Seed 0x1234567890ABCDEF, key of "menu": state 0xAB8C96AD7B0B6B49, draws 0x947B4083,
 * 0x2A17261E, 0x0900FE2B, 0xE7D3577C.
 * @vector Seed and key 0xFFFFFFFFFFFFFFFF: state 0x9D94E4DFFE69BA13, draws 0x717E1E7B, 0x2E94C32A,
 * 0x730F2278, 0xAA129608.
 */
void motech_rng_seed(MOTECH_NONNULL(MoTechRng *) rng, uint64_t seed, uint64_t key);
/**
 * Draws 32 bits.
 * @behavior Advances the generator by one step and returns the high 32 bits of its mixed state.
 * @invariant The generator must not be null. Every other draw is built from this one.
 */
[[nodiscard]] uint32_t motech_rng_next_u32(MOTECH_NONNULL(MoTechRng *) rng);
/**
 * Draws an unbiased whole number in a half open range.
 * @behavior Writes a value from min up to, not including, end. A draw that would bias the result
 * is rejected and drawn again.
 * @invariant An end at or below min, or a null argument, is refused.
 * @vector Fresh, 10 to 16: 10, 10, 11, 11, 11, 14, 14, 12, 15, 14, 12, 13 in 12 draws, then state
 * 0x06E7588635BA3133.
 * @vector Fresh, 0 to 0x80000001: 0x0C9106DB, 0x0ED742BD, 0x1705F154, 0x5770D9BA, 0x697188DC,
 * 0x3E030684 in 8 draws, then state 0x8E0971A0389040DF.
 */
[[nodiscard]] int motech_rng_range_u32(MoTechRng *rng, uint32_t min, uint32_t end, uint32_t *out);
/**
 * Answers a question with exact whole number odds.
 * @behavior Writes true with odds of exactly numerator in denominator: the range draw from 0 to
 * denominator is below numerator. Certain and impossible odds draw too, so the odds never decide
 * how far the generator moves.
 * @invariant A denominator of 0, a numerator above the denominator or a null argument is refused.
 * @vector Fresh, 21 in 100: 1, 1, 0, 1, then twelve times 0, in 16 draws, then state
 * 0x7FC53F6C32E42187.
 * @vector Fresh, 0 in 5 gives false and 5 in 5 gives true, each in 1 draw, then state
 * 0x3A851D8DBD86DC4C.
 */
[[nodiscard]] int motech_rng_chance(MoTechRng *rng, uint32_t numerator, uint32_t denominator,
                                    bool *out);
/**
 * Draws a unit float.
 * @behavior Returns the high 24 bits of one draw times 2^-24: from 0 up to, not including, 1.
 * @invariant The generator must not be null. Every result is exact.
 * @vector Fresh: 0x3DC91068, 0x3DED7428, 0x3E81DCB4, 0x3E382F88, 0x3E9B5FA4, 0x3F2EE1B3.
 */
[[nodiscard]] float motech_rng_unit_f32(MOTECH_NONNULL(MoTechRng *) rng);
/**
 * Draws a float in a half open range.
 * @behavior Writes min + unit * (end - min), from min up to, not including, end. A result that
 * rounds up to end is rejected and drawn again.
 * @invariant An end at or below min, a bound that is not a number, a width that is not finite or a
 * null argument is refused.
 * @vector Fresh, -2.5 to 7.25: 0xBFC57A00, 0xBFAF4D38, 0xBCDD8280, 0xBF3F0C24, 0x3EEAE480,
 * 0x40852312 in 6 draws.
 * @vector Fresh, -0.1f to 0.3f: 0xBD78BFAD, 0xBD5BA313, 0x3ABEAE80, 0xBCE5CE4C, 0x3CAF30E8,
 * 0x3E316920 in 6 draws, then state 0x519A7E2D39FB48B5. A fused multiply add fails this line.
 * @vector Fresh, 0x3F800000 to 0x3F800001: six times 0x3F800000 in 8 draws, then state
 * 0x8E0971A0389040DF.
 */
[[nodiscard]] int motech_rng_range_f32(MoTechRng *rng, float min, float end, float *out);
/**
 * Draws a float centered on zero.
 * @behavior Returns unit * 2 - 1: from -1 up to, not including, 1.
 * @invariant The generator must not be null. Every result is exact.
 * @vector Fresh: 0xBF4DBBE6, 0xBF44A2F6, 0xBEFC4698, 0xBF23E83C, 0xBEC940B8, 0x3EBB86CC.
 */
[[nodiscard]] float motech_rng_centered_f32(MOTECH_NONNULL(MoTechRng *) rng);
/**
 * Draws a float that favours the middle of a half open range.
 * @behavior Draws a, then b, as motech_rng_range_f32 does, and writes their mean as
 * a + (b - a) * 0.5.
 * @invariant The result is never below min and never reaches end. The refusals are those of
 * motech_rng_range_f32.
 * @vector Fresh, -2.5 to 7.25: 0xBFBA639C, 0xBEC5F838, 0x4013D15A, 0x40782C1C, 0x40C1F542,
 * 0x401CC290 in 12 draws.
 * @vector Fresh, -0.1f to 0.3f: 0xBD6A3160, 0xBC59E364, 0x3DC74F3D, 0x3E25874B, 0x3E80A0FE,
 * 0x3DD30C90 in 12 draws, then state 0x06E7588635BA3133.
 */
[[nodiscard]] int motech_rng_triangular_f32(MoTechRng *rng, float min, float end, float *out);
/**
 * Picks an index by weight.
 * @behavior Draws one range value from 0 to the sum of the weights and writes the first index
 * whose running sum exceeds it. An index with weight 0 is never picked.
 * @invariant A count of 0, a sum of 0, a sum above 0xFFFFFFFF or a null argument is refused.
 * @vector Fresh, weights 1, 0, 3, 6: 0, 2, 2, 2, 2, 3, 3, 3, 3, 3, 2, 3, 3, 3, 3, 3 in 16 draws,
 * then state 0x7FC53F6C32E42187.
 */
[[nodiscard]] int motech_rng_weighted_u32(MoTechRng *rng, const uint32_t *weights, uint32_t count,
                                          uint32_t *out);
/**
 * Reads a seed from text.
 * @behavior Accepts decimal digits only, so no sign, space or suffix, from 0 to 2^64 - 1.
 * @invariant A refused text returns MOTECH_ERR_INVALID and leaves the seed unchanged.
 */
[[nodiscard]] int motech_rng_parse_seed(const char *text, uint64_t *seed);

#endif
