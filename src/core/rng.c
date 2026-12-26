#include <float.h>

#include "motech/rng.h"

#ifdef __FAST_MATH__
#error "the random helpers need strict IEEE 754 floats, so build without fast math"
#endif
static_assert(FLT_EVAL_METHOD == 0, "the random helpers need float math without extra precision");

/* SplitMix64 (Steele, Lea and Flood): a 64 bit counter and a finalizer. Every state is valid. */
constexpr uint64_t GOLDEN_GAMMA = 0x9E3779B97F4A7C15u;
constexpr uint64_t MIX_FIRST = 0xBF58476D1CE4E5B9u;
constexpr uint64_t MIX_SECOND = 0x94D049BB133111EBu;
/* 64 bit FNV-1a. */
constexpr uint64_t KEY_OFFSET = 0xCBF29CE484222325u;
constexpr uint64_t KEY_PRIME = 0x100000001B3u;
constexpr uint64_t DECIMAL = 10u;
constexpr unsigned MIX_FIRST_SHIFT_BITS = 30;
constexpr unsigned MIX_SECOND_SHIFT_BITS = 27;
constexpr unsigned MIX_LAST_SHIFT_BITS = 31;
constexpr unsigned DRAW_WORD_BITS = 32;
constexpr unsigned UNIT_DROPPED_BITS = 8;
constexpr float UNIT_STEP_PER_DRAW = 0x1p-24f;
constexpr float HALF = 0.5f;

/** The SplitMix64 finalizer: spreads every input bit over the whole word. */
static uint64_t mix64(uint64_t z) {
    z = (z ^ (z >> MIX_FIRST_SHIFT_BITS)) * MIX_FIRST;
    z = (z ^ (z >> MIX_SECOND_SHIFT_BITS)) * MIX_SECOND;
    return z ^ (z >> MIX_LAST_SHIFT_BITS);
}

uint64_t motech_rng_key(const char *label) {
    uint64_t hash = KEY_OFFSET;
    for (const char *p = label; *p; p++) {
        hash = (hash ^ (unsigned char)*p) * KEY_PRIME;
    }
    return hash;
}

void motech_rng_seed(MoTechRng *rng, uint64_t seed, uint64_t key) {
    rng->state = mix64(mix64(seed) + key);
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

int motech_rng_chance(MoTechRng *rng, uint32_t numerator, uint32_t denominator, bool *out) {
    bool unusable = !rng || !out || denominator == 0;
    if (unusable || numerator > denominator) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t draw = 0;
    int status = motech_rng_range_u32(rng, 0, denominator, &draw);
    if (status == MOTECH_OK) {
        *out = draw < numerator;
    }
    return status;
}

float motech_rng_unit_f32(MoTechRng *rng) {
    /* The top 24 bits fill a float mantissa exactly, so 1.0 is never produced. */
    return (float)(motech_rng_next_u32(rng) >> UNIT_DROPPED_BITS) * UNIT_STEP_PER_DRAW;
}

int motech_rng_range_f32(MoTechRng *rng, float min, float end, float *out) {
    /* Each test is false for a bound that is not a number. */
    bool unusable = !rng || !out || !(min < end);
    if (unusable || !(end - min <= FLT_MAX)) {
        return MOTECH_ERR_INVALID;
    }
    float span = end - min;
    float value = min;
    do {
        float offset = motech_rng_unit_f32(rng) * span;
        value = min + offset;
    } while (value >= end);
    *out = value;
    return MOTECH_OK;
}

float motech_rng_centered_f32(MoTechRng *rng) {
    float doubled = motech_rng_unit_f32(rng) * 2.0f;
    return doubled - 1.0f;
}

int motech_rng_triangular_f32(MoTechRng *rng, float min, float end, float *out) {
    if (!out) {
        return MOTECH_ERR_INVALID;
    }
    /* The first range draw refuses every other bad argument before it draws. */
    float first = min;
    float second = min;
    int status = motech_rng_range_f32(rng, min, end, &first);
    if (status == MOTECH_OK) {
        status = motech_rng_range_f32(rng, min, end, &second);
    }
    if (status != MOTECH_OK) {
        return status;
    }
    float gap = second - first;
    float half_gap = gap * HALF;
    *out = first + half_gap;
    return MOTECH_OK;
}

int motech_rng_weighted_u32(MoTechRng *rng, const uint32_t *weights, uint32_t count,
                            uint32_t *out) {
    if (!rng || !weights || !out) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t sum = 0;
    for (uint32_t i = 0; i < count; i++) {
        sum += weights[i];
    }
    if (sum == 0 || sum > UINT32_MAX) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t draw = 0;
    int status = motech_rng_range_u32(rng, 0, (uint32_t)sum, &draw);
    if (status != MOTECH_OK) {
        return status;
    }
    uint32_t index = 0;
    uint64_t running = weights[0];
    while (draw >= running) {
        running += weights[++index];
    }
    *out = index;
    return MOTECH_OK;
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
