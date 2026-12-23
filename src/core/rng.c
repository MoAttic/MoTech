#include "motech/rng.h"

/* SplitMix64 (Steele, Lea and Flood): a 64 bit counter and a finalizer. Every state is valid. */
constexpr uint64_t GOLDEN_GAMMA = 0x9E3779B97F4A7C15u;
constexpr uint64_t MIX_FIRST = 0xBF58476D1CE4E5B9u;
constexpr uint64_t MIX_SECOND = 0x94D049BB133111EBu;
constexpr uint64_t DECIMAL = 10u;
constexpr unsigned MIX_FIRST_SHIFT_BITS = 30;
constexpr unsigned MIX_SECOND_SHIFT_BITS = 27;
constexpr unsigned MIX_LAST_SHIFT_BITS = 31;
constexpr unsigned DRAW_WORD_BITS = 32;
constexpr unsigned UNIT_DROPPED_BITS = 8;
constexpr float UNIT_STEP_PER_DRAW = 0x1p-24f;

/** The SplitMix64 finalizer: spreads every input bit over the whole word. */
static uint64_t mix64(uint64_t z) {
    z = (z ^ (z >> MIX_FIRST_SHIFT_BITS)) * MIX_FIRST;
    z = (z ^ (z >> MIX_SECOND_SHIFT_BITS)) * MIX_SECOND;
    return z ^ (z >> MIX_LAST_SHIFT_BITS);
}

void motech_rng_seed(MoTechRng *rng, uint64_t seed, uint32_t stream) {
    if (rng) {
        rng->state = mix64(mix64(seed) + stream);
    }
}

uint64_t motech_rng_snapshot(const MoTechRng *rng) {
    return rng->state;
}

void motech_rng_restore(MoTechRng *rng, uint64_t snapshot) {
    if (rng) {
        rng->state = snapshot;
    }
}

uint32_t motech_rng_next_u32(MoTechRng *rng) {
    rng->state += GOLDEN_GAMMA;
    return (uint32_t)(mix64(rng->state) >> DRAW_WORD_BITS);
}

int motech_rng_range_u32(MoTechRng *rng, uint32_t min, uint32_t end, uint32_t *out) {
    if (!rng || !out || end <= min) {
        return MOTECH_ERR_INVALID;
    }
    /* Lemire: multiply and shift, rejecting the few low values that would bias the result. */
    uint32_t span = end - min;
    uint32_t threshold = (0u - span) % span;
    uint64_t product = 0;
    do {
        product = (uint64_t)motech_rng_next_u32(rng) * span;
    } while ((uint32_t)product < threshold);
    *out = min + (uint32_t)(product >> DRAW_WORD_BITS);
    return MOTECH_OK;
}

float motech_rng_unit_f32(MoTechRng *rng) {
    /* The top 24 bits fill a float mantissa exactly, so 1.0 is never produced. */
    return (float)(motech_rng_next_u32(rng) >> UNIT_DROPPED_BITS) * UNIT_STEP_PER_DRAW;
}

int motech_rng_parse_seed(const char *text, uint64_t *seed) {
    if (!text || !seed || !*text) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t value = 0;
    for (const char *p = text; *p; p++) {
        if (*p < '0' || *p > '9') {
            return MOTECH_ERR_INVALID;
        }
        uint64_t digit = (uint64_t)(*p - '0');
        if (value > (UINT64_MAX - digit) / DECIMAL) {
            return MOTECH_ERR_INVALID;
        }
        value = value * DECIMAL + digit;
    }
    *seed = value;
    return MOTECH_OK;
}
