#include "motech/conformance.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "conformance_toy.h"
#include "motech/rng.h"
#include "motech/shared_random.h"

/**
 * @module Checks the random numbers against known answer vectors, and the seed contract of the
 * engine. A float MUST match its vector bit for bit.
 */

#define EXPECT_RNG(r, cond) motech_toy_expect((r), (cond), #cond, __LINE__)
#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))

constexpr uint64_t VECTOR_SEED = 0x1234567890ABCDEFu;
#define VECTOR_SEED_TEXT "1311768467294899695"
constexpr uint64_t MENU_KEY = 0x42FF01A2E311EE9Au;
constexpr uint64_t AUTHORITY_KEY = 0xE21C0B512D5026E7u;
/* The state of a fresh generator, one seeded with VECTOR_SEED and the key 0, after N draws. */
constexpr uint64_t STATE_AFTER_1 = 0x3A851D8DBD86DC4Cu;
constexpr uint64_t STATE_AFTER_6 = 0x519A7E2D39FB48B5u;
constexpr uint64_t STATE_AFTER_8 = 0x8E0971A0389040DFu;
constexpr uint64_t STATE_AFTER_12 = 0x06E7588635BA3133u;
constexpr uint64_t STATE_AFTER_16 = 0x7FC53F6C32E42187u;

constexpr size_t SEED_DRAWS = 4;
constexpr size_t RANGE_DRAWS = 12;
constexpr size_t LONG_DRAWS = 16;
constexpr size_t FLOAT_DRAWS = 6;
constexpr size_t KEYED_DRAWS = 3;
constexpr uint64_t STARTED_AUTHORITY_STATE = 0x32D9C517B5A9655Fu;
constexpr uint64_t ZERO_AUTHORITY_STATE = 0x96F03E7870018728u;
constexpr uint32_t ZERO_AUTHORITY_DRAW = 0x1F7C9AC0u;
constexpr uint32_t AUTHORITY_FIRST_DRAW = 0x55586913u;
constexpr uint32_t AUTHORITY_SECOND_DRAW = 0x6589C036u;
constexpr uint64_t AUTHORITY_MOVED_STATE = 0x6F48B88AB43E5D89u;
constexpr uint32_t AUTHORITY_THIRD_DRAW = 0xE6FDACF5u;
constexpr uint32_t SENTINEL = 0xA5A5A5A5u;
constexpr uint8_t SENTINEL_BYTE = 0xA5u;
constexpr float SENTINEL_FLOAT = 123.0f;
constexpr int ROLLBACK_STEPS = 600;
constexpr uint32_t ROLLBACK_ENTITIES = 8;
constexpr uint32_t ROLLBACK_TAG = 1;
constexpr uint64_t EARLY_STEPS = 3;

/** A label together with its expected key. */
typedef struct KeyVector {
    const char *label;
    uint64_t key;
} KeyVector;

static const KeyVector KEY_VECTORS[] = {
    {"", 0xCBF29CE484222325u},
    {"a", 0xAF63DC4C8601EC8Cu},
    {"foobar", 0x85944171F73967E8u},
    {"menu", MENU_KEY},
    {MOTECH_SHARED_RANDOM_AUTHORITY_LABEL, AUTHORITY_KEY},
};

/** A seed and key with the state and first draws they give. */
typedef struct SeedVector {
    uint64_t seed;
    uint64_t key;
    uint64_t state;
    uint32_t draws[SEED_DRAWS];
} SeedVector;

static const SeedVector SEED_VECTORS[] = {
    {0, 0, 0, {0xE220A839u, 0x6E789E6Au, 0x06C45D18u, 0xF88BB8A8u}},
    {VECTOR_SEED, 0, 0x9C4DA3D43E3C6037u, {0x19220DB7u, 0x1DAE857Bu, 0x40EE5A5Eu, 0x2E0BE2A9u}},
    {VECTOR_SEED, 1, 0x00D01BEA48593C82u, {0xADE2B484u, 0x00C69EB3u, 0xAC5D5F6Eu, 0xBFE11F58u}},
    {VECTOR_SEED,
     MENU_KEY,
     0xAB8C96AD7B0B6B49u,
     {0x947B4083u, 0x2A17261Eu, 0x0900FE2Bu, 0xE7D3577Cu}},
    {UINT64_MAX,
     UINT64_MAX,
     0x9D94E4DFFE69BA13u,
     {0x717E1E7Bu, 0x2E94C32Au, 0x730F2278u, 0xAA129608u}},
};

/** A whole number range with the values it draws and the final state. */
typedef struct RangeVector {
    uint32_t min;
    uint32_t end;
    size_t count;
    uint32_t values[RANGE_DRAWS];
    uint64_t state;
} RangeVector;

static const RangeVector RANGE_VECTORS[] = {
    {10, 16, RANGE_DRAWS, {10, 10, 11, 11, 11, 14, 14, 12, 15, 14, 12, 13}, STATE_AFTER_12},
    {0,
     0x80000001u,
     FLOAT_DRAWS,
     {0x0C9106DBu, 0x0ED742BDu, 0x1705F154u, 0x5770D9BAu, 0x697188DCu, 0x3E030684u},
     STATE_AFTER_8},
};

static const bool CHANCE_VALUES[LONG_DRAWS] = {true, true, false, true};
static const uint32_t CHANCE_ODDS[] = {21, 100};
static const uint32_t CERTAINTY_DENOMINATOR = 5;

/** A single argument float draw with the bits of its first results. */
typedef struct UnitVector {
    float (*draw)(MoTechRng *rng);
    uint32_t bits[FLOAT_DRAWS];
} UnitVector;

static const UnitVector UNIT_VECTORS[] = {
    {motech_rng_unit_f32,
     {0x3DC91068u, 0x3DED7428u, 0x3E81DCB4u, 0x3E382F88u, 0x3E9B5FA4u, 0x3F2EE1B3u}},
    {motech_rng_centered_f32,
     {0xBF4DBBE6u, 0xBF44A2F6u, 0xBEFC4698u, 0xBF23E83Cu, 0xBEC940B8u, 0x3EBB86CCu}},
};

typedef int (*FloatRangeFn)(MoTechRng *rng, float min, float end, float *out);

/** A bounded float draw with the bits of its results and the final state. */
typedef struct FloatVector {
    FloatRangeFn draw;
    float min;
    float end;
    uint32_t bits[FLOAT_DRAWS];
    uint64_t state;
} FloatVector;

static const FloatVector FLOAT_VECTORS[] = {
    {motech_rng_range_f32,
     -2.5f,
     7.25f,
     {0xBFC57A00u, 0xBFAF4D38u, 0xBCDD8280u, 0xBF3F0C24u, 0x3EEAE480u, 0x40852312u},
     STATE_AFTER_6},
    {motech_rng_range_f32,
     -0.1f,
     0.3f,
     {0xBD78BFADu, 0xBD5BA313u, 0x3ABEAE80u, 0xBCE5CE4Cu, 0x3CAF30E8u, 0x3E316920u},
     STATE_AFTER_6},
    {motech_rng_range_f32,
     1.0f,
     0x1.000002p0f,
     {0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u},
     STATE_AFTER_8},
    {motech_rng_triangular_f32,
     -2.5f,
     7.25f,
     {0xBFBA639Cu, 0xBEC5F838u, 0x4013D15Au, 0x40782C1Cu, 0x40C1F542u, 0x401CC290u},
     STATE_AFTER_12},
    {motech_rng_triangular_f32,
     -0.1f,
     0.3f,
     {0xBD6A3160u, 0xBC59E364u, 0x3DC74F3Du, 0x3E25874Bu, 0x3E80A0FEu, 0x3DD30C90u},
     STATE_AFTER_12},
};

static const uint32_t WEIGHTS[] = {1, 0, 3, 6};
static const uint32_t WEIGHTED_VALUES[LONG_DRAWS] = {0, 2, 2, 2, 2, 3, 3, 3,
                                                     3, 3, 2, 3, 3, 3, 3, 3};

/** A keyed generator request with its expected state and draws. */
typedef struct KeyedVector {
    uint64_t step;
    uint32_t entity;
    uint32_t tag;
    uint64_t state;
    uint32_t draws[KEYED_DRAWS];
} KeyedVector;

static const KeyedVector KEYED_VECTORS[] = {
    {1042, 3, 7, 0x513FC48E086FD4A8u, {0xB43C91C1u, 0xAF9E8DCAu, 0x2F79286Fu}},
    {1042, 3, 8, 0x81A8DF7A7174371Eu, {0x13BD1E1Du, 0x763BAECDu, 0x802AE8D6u}},
    {1042, 7, 3, 0x5E97BCBD8019424Bu, {0xB6BAE56Bu, 0x2897200Eu, 0x7135CC0Eu}},
    {1043, 3, 7, 0x934E9DF07BDB99E0u, {0x4C1CD6F6u, 0x88B1EE1Bu, 0x78C52440u}},
    {UINT64_MAX,
     UINT32_MAX,
     UINT32_MAX,
     0x30F620ABAAF15E6Cu,
     {0x96B1B63Cu, 0x2B5111EAu, 0x984CC1FFu}},
};

/* The canonical bytes of the record of VECTOR_SEED right after the start. */
static const uint8_t STARTED_BYTES[MOTECH_SHARED_RANDOM_BYTES] = {
    0xEF, 0xCD, 0xAB, 0x90, 0x78, 0x56, 0x34, 0x12, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x5F, 0x65, 0xA9, 0xB5, 0x17, 0xC5, 0xD9, 0x32};
/* The same record after 3 advances and 2 authority draws. */
static const uint8_t MOVED_BYTES[MOTECH_SHARED_RANDOM_BYTES] = {
    0xEF, 0xCD, 0xAB, 0x90, 0x78, 0x56, 0x34, 0x12, 0x03, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x89, 0x5D, 0x3E, 0xB4, 0x8A, 0xB8, 0x48, 0x6F};

/** A pair of whole number arguments that must be refused. */
typedef struct BadPair {
    uint32_t first;
    uint32_t second;
} BadPair;

static const BadPair BAD_RANGES[] = {{5, 5}, {6, 5}};
static const BadPair BAD_ODDS[] = {{0, 0}, {1, 0}, {6, 5}};

/** A pair of float bounds that must be refused. */
typedef struct BadBounds {
    float min;
    float end;
} BadBounds;

static const BadBounds BAD_BOUNDS[] = {
    {1.0f, 1.0f},     {2.0f, 1.0f},      {NAN, 1.0f},         {0.0f, NAN},
    {0.0f, INFINITY}, {-INFINITY, 0.0f}, {-FLT_MAX, FLT_MAX},
};

static const uint32_t ZERO_WEIGHTS[] = {0, 0};
static const uint32_t HEAVY_WEIGHTS[] = {UINT32_MAX, 1};

/** Weights that must be refused, with their count. */
typedef struct BadWeights {
    const uint32_t *weights;
    uint32_t count;
} BadWeights;

static const BadWeights BAD_WEIGHTS[] = {{ZERO_WEIGHTS, 0}, {ZERO_WEIGHTS, 2}, {HEAVY_WEIGHTS, 2}};

static const char *const BAD_SEEDS[] = {"", "-1", "+1", " 1", "1 ", "1x", "18446744073709551616"};
static const size_t BAD_SIZES[] = {0, MOTECH_SHARED_RANDOM_BYTES - 1,
                                   MOTECH_SHARED_RANDOM_BYTES + 1};

/** Returns a generator at the start of the sequence the vectors call fresh. */
static MoTechRng fresh(void) {
    MoTechRng rng;
    motech_rng_seed(&rng, VECTOR_SEED, 0);
    return rng;
}

/** Returns the bit pattern of a float. */
static uint32_t bits_of(float value) {
    uint32_t bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

/** Compares the label keys and the seeded sequences with their vectors. */
static void check_seeding(MoTechConformance *r) {
    for (size_t i = 0; i < COUNT_OF(KEY_VECTORS); i++) {
        EXPECT_RNG(r, motech_rng_key(KEY_VECTORS[i].label) == KEY_VECTORS[i].key);
    }
    for (size_t i = 0; i < COUNT_OF(SEED_VECTORS); i++) {
        const SeedVector *v = &SEED_VECTORS[i];
        MoTechRng rng;
        motech_rng_seed(&rng, v->seed, v->key);
        EXPECT_RNG(r, rng.state == v->state);
        for (size_t d = 0; d < SEED_DRAWS; d++) {
            EXPECT_RNG(r, motech_rng_next_u32(&rng) == v->draws[d]);
        }
    }
}

/** Compares the unbiased whole number draws with their vectors. */
static void check_ranges(MoTechConformance *r) {
    for (size_t i = 0; i < COUNT_OF(RANGE_VECTORS); i++) {
        const RangeVector *v = &RANGE_VECTORS[i];
        MoTechRng rng = fresh();
        for (size_t d = 0; d < v->count; d++) {
            uint32_t out = SENTINEL;
            EXPECT_RNG(r, motech_rng_range_u32(&rng, v->min, v->end, &out) == MOTECH_OK);
            EXPECT_RNG(r, out == v->values[d]);
        }
        EXPECT_RNG(r, rng.state == v->state);
    }
}

/** Checks that one certain or impossible question answers and still draws once. */
static void check_certainty(MoTechConformance *r, uint32_t numerator, bool want) {
    MoTechRng rng = fresh();
    bool out = !want;
    EXPECT_RNG(r, motech_rng_chance(&rng, numerator, CERTAINTY_DENOMINATOR, &out) == MOTECH_OK);
    EXPECT_RNG(r, out == want);
    EXPECT_RNG(r, rng.state == STATE_AFTER_1);
}

/** Compares the whole number odds with their vectors. */
static void check_chance(MoTechConformance *r) {
    MoTechRng rng = fresh();
    for (size_t i = 0; i < LONG_DRAWS; i++) {
        bool out = !CHANCE_VALUES[i];
        EXPECT_RNG(r, motech_rng_chance(&rng, CHANCE_ODDS[0], CHANCE_ODDS[1], &out) == MOTECH_OK);
        EXPECT_RNG(r, out == CHANCE_VALUES[i]);
    }
    EXPECT_RNG(r, rng.state == STATE_AFTER_16);
    check_certainty(r, 0, false);
    check_certainty(r, CERTAINTY_DENOMINATOR, true);
}

/** Compares the unit and centered floats with their bit patterns. */
static void check_unit_floats(MoTechConformance *r) {
    for (size_t i = 0; i < COUNT_OF(UNIT_VECTORS); i++) {
        MoTechRng rng = fresh();
        for (size_t d = 0; d < FLOAT_DRAWS; d++) {
            EXPECT_RNG(r, bits_of(UNIT_VECTORS[i].draw(&rng)) == UNIT_VECTORS[i].bits[d]);
        }
        EXPECT_RNG(r, rng.state == STATE_AFTER_6);
    }
}

/** Compares the range and triangular floats with their bit patterns. */
static void check_bounded_floats(MoTechConformance *r) {
    for (size_t i = 0; i < COUNT_OF(FLOAT_VECTORS); i++) {
        const FloatVector *v = &FLOAT_VECTORS[i];
        MoTechRng rng = fresh();
        for (size_t d = 0; d < FLOAT_DRAWS; d++) {
            float out = SENTINEL_FLOAT;
            EXPECT_RNG(r, v->draw(&rng, v->min, v->end, &out) == MOTECH_OK);
            EXPECT_RNG(r, bits_of(out) == v->bits[d]);
        }
        EXPECT_RNG(r, rng.state == v->state);
    }
}

/** Compares the weighted picks with their vector. */
static void check_weighted(MoTechConformance *r) {
    MoTechRng rng = fresh();
    for (size_t i = 0; i < LONG_DRAWS; i++) {
        uint32_t out = SENTINEL;
        EXPECT_RNG(r, motech_rng_weighted_u32(&rng, WEIGHTS, COUNT_OF(WEIGHTS), &out) == MOTECH_OK);
        EXPECT_RNG(r, out == WEIGHTED_VALUES[i]);
    }
    EXPECT_RNG(r, rng.state == STATE_AFTER_16);
}

/** Refused whole number ranges and odds write and draw nothing. */
static void check_refused_whole(MoTechConformance *r) {
    MoTechRng rng = fresh();
    const uint64_t start = rng.state;
    uint32_t out = SENTINEL;
    bool answer = true;
    for (size_t i = 0; i < COUNT_OF(BAD_RANGES); i++) {
        EXPECT_RNG(r, motech_rng_range_u32(&rng, BAD_RANGES[i].first, BAD_RANGES[i].second, &out) ==
                          MOTECH_ERR_INVALID);
    }
    for (size_t i = 0; i < COUNT_OF(BAD_ODDS); i++) {
        EXPECT_RNG(r, motech_rng_chance(&rng, BAD_ODDS[i].first, BAD_ODDS[i].second, &answer) ==
                          MOTECH_ERR_INVALID);
    }
    EXPECT_RNG(r, motech_rng_range_u32(nullptr, 0, 1, &out) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, motech_rng_range_u32(&rng, 0, 1, nullptr) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, motech_rng_chance(nullptr, 0, 1, &answer) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, motech_rng_chance(&rng, 0, 1, nullptr) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, out == SENTINEL && answer);
    EXPECT_RNG(r, rng.state == start);
}

/** Refused float bounds and null arguments of one bounded draw write and draw nothing. */
static void check_refused_floats(MoTechConformance *r, FloatRangeFn draw) {
    MoTechRng rng = fresh();
    const uint64_t start = rng.state;
    float out = SENTINEL_FLOAT;
    for (size_t i = 0; i < COUNT_OF(BAD_BOUNDS); i++) {
        EXPECT_RNG(r, draw(&rng, BAD_BOUNDS[i].min, BAD_BOUNDS[i].end, &out) == MOTECH_ERR_INVALID);
    }
    EXPECT_RNG(r, draw(nullptr, 0.0f, 1.0f, &out) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, draw(&rng, 0.0f, 1.0f, nullptr) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, bits_of(out) == bits_of(SENTINEL_FLOAT));
    EXPECT_RNG(r, rng.state == start);
}

/** Refused weights write and draw nothing. */
static void check_refused_weights(MoTechConformance *r) {
    MoTechRng rng = fresh();
    const uint64_t start = rng.state;
    uint32_t out = SENTINEL;
    for (size_t i = 0; i < COUNT_OF(BAD_WEIGHTS); i++) {
        EXPECT_RNG(r, motech_rng_weighted_u32(&rng, BAD_WEIGHTS[i].weights, BAD_WEIGHTS[i].count,
                                              &out) == MOTECH_ERR_INVALID);
    }
    EXPECT_RNG(r, motech_rng_weighted_u32(nullptr, WEIGHTS, 1, &out) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, motech_rng_weighted_u32(&rng, nullptr, 1, &out) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, motech_rng_weighted_u32(&rng, WEIGHTS, 1, nullptr) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, out == SENTINEL);
    EXPECT_RNG(r, rng.state == start);
}

/** Refused seed texts leave the seed unchanged, and the largest seed is read. */
static void check_seed_text(MoTechConformance *r) {
    uint64_t seed = VECTOR_SEED;
    for (size_t i = 0; i < COUNT_OF(BAD_SEEDS); i++) {
        EXPECT_RNG(r, motech_rng_parse_seed(BAD_SEEDS[i], &seed) == MOTECH_ERR_INVALID);
    }
    EXPECT_RNG(r, motech_rng_parse_seed(nullptr, &seed) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, motech_rng_parse_seed(VECTOR_SEED_TEXT, nullptr) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, seed == VECTOR_SEED);
    EXPECT_RNG(r, motech_rng_parse_seed("18446744073709551615", &seed) == MOTECH_OK);
    EXPECT_RNG(r, seed == UINT64_MAX);
}

/** Checks the start vectors and the advance of the step counter. */
static void check_shared_start(MoTechConformance *r) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, VECTOR_SEED);
    EXPECT_RNG(r, shared.seed == VECTOR_SEED && shared.step == 0);
    EXPECT_RNG(r, shared.authority.state == STARTED_AUTHORITY_STATE);
    const uint64_t authority = shared.authority.state;
    motech_shared_random_advance(&shared);
    EXPECT_RNG(r, shared.step == 1);
    EXPECT_RNG(r, shared.seed == VECTOR_SEED && shared.authority.state == authority);
    motech_shared_random_start(&shared, 0);
    EXPECT_RNG(r, shared.step == 0);
    EXPECT_RNG(r, shared.authority.state == ZERO_AUTHORITY_STATE);
    MoTechRng *authority_stream = motech_shared_random_authority(&shared);
    EXPECT_RNG(r, motech_rng_next_u32(authority_stream) == ZERO_AUTHORITY_DRAW);
}

/** Compares one keyed generator of the record with its vector. */
static void check_keyed_vector(MoTechConformance *r, const MoTechSharedRandom *shared,
                               const KeyedVector *v) {
    MoTechRng rng = motech_shared_random_keyed(shared, v->step, v->entity, v->tag);
    EXPECT_RNG(r, rng.state == v->state);
    for (size_t d = 0; d < KEYED_DRAWS; d++) {
        EXPECT_RNG(r, motech_rng_next_u32(&rng) == v->draws[d]);
    }
}

/** Keyed draws match in any order, around authority draws, and leave the record alone. */
static void check_keyed(MoTechConformance *r) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, VECTOR_SEED);
    const MoTechSharedRandom before = shared;
    for (size_t i = 0; i < COUNT_OF(KEYED_VECTORS); i++) {
        check_keyed_vector(r, &shared, &KEYED_VECTORS[i]);
    }
    EXPECT_RNG(r, memcmp(&shared, &before, sizeof(shared)) == 0);
    (void)motech_rng_next_u32(motech_shared_random_authority(&shared));
    for (size_t i = COUNT_OF(KEYED_VECTORS); i > 0; i--) {
        check_keyed_vector(r, &shared, &KEYED_VECTORS[i - 1]);
    }
}

/** Compares the canonical bytes of the record with the expected ones. */
static void check_bytes(MoTechConformance *r, const MoTechSharedRandom *shared,
                        const uint8_t *want) {
    uint8_t bytes[MOTECH_SHARED_RANDOM_BYTES] = {0};
    EXPECT_RNG(r, motech_shared_random_write(shared, bytes) == MOTECH_OK);
    EXPECT_RNG(r, memcmp(bytes, want, sizeof(bytes)) == 0);
}

/** Checks the authority stream and the canonical bytes before and after it moves. */
static void check_authority(MoTechConformance *r) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, VECTOR_SEED);
    check_bytes(r, &shared, STARTED_BYTES);
    for (uint64_t i = 0; i < EARLY_STEPS; i++) {
        motech_shared_random_advance(&shared);
    }
    MoTechRng *authority = motech_shared_random_authority(&shared);
    EXPECT_RNG(r, authority == &shared.authority);
    EXPECT_RNG(r, motech_rng_next_u32(authority) == AUTHORITY_FIRST_DRAW);
    EXPECT_RNG(r, motech_rng_next_u32(authority) == AUTHORITY_SECOND_DRAW);
    EXPECT_RNG(r, authority->state == AUTHORITY_MOVED_STATE);
    check_bytes(r, &shared, MOVED_BYTES);
    EXPECT_RNG(r, motech_rng_next_u32(authority) == AUTHORITY_THIRD_DRAW);
}

/** Refused reads and writes leave the record and the bytes unchanged. */
static void check_refused_record(MoTechConformance *r) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, 0);
    const MoTechSharedRandom before = shared;
    uint8_t bytes[MOTECH_SHARED_RANDOM_BYTES + 1] = {0};
    for (size_t i = 0; i < COUNT_OF(BAD_SIZES); i++) {
        EXPECT_RNG(r, motech_shared_random_read(&shared, bytes, BAD_SIZES[i]) == MOTECH_ERR_FORMAT);
    }
    EXPECT_RNG(r, motech_shared_random_read(nullptr, bytes, MOTECH_SHARED_RANDOM_BYTES) ==
                      MOTECH_ERR_INVALID);
    EXPECT_RNG(r, motech_shared_random_read(&shared, nullptr, MOTECH_SHARED_RANDOM_BYTES) ==
                      MOTECH_ERR_INVALID);
    EXPECT_RNG(r, memcmp(&shared, &before, sizeof(shared)) == 0);
    memset(bytes, SENTINEL_BYTE, sizeof(bytes));
    EXPECT_RNG(r, motech_shared_random_write(nullptr, bytes) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, motech_shared_random_write(&shared, nullptr) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, bytes[0] == SENTINEL_BYTE);
}

/** The state part of the record brings it back, and refuses nulls and a cut save. */
static void check_state_part(MoTechConformance *r) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, VECTOR_SEED);
    MoTechStatePart part = {0};
    EXPECT_RNG(r, motech_shared_random_state_part(nullptr, &part) == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, motech_shared_random_state_part(&shared, nullptr) == MOTECH_ERR_INVALID);
    const int made = motech_shared_random_state_part(&shared, &part);
    EXPECT_RNG(r, made == MOTECH_OK);
    if (made != MOTECH_OK) {
        return;
    }
    uint8_t saved[MOTECH_SHARED_RANDOM_BYTES] = {0};
    size_t size = 0;
    uint64_t start = 0;
    uint64_t hash = 0;
    EXPECT_RNG(r, part.save(part.self, saved, sizeof(saved), &size) == MOTECH_OK);
    EXPECT_RNG(r, size == sizeof(saved) && part.hash(part.self, &start) == MOTECH_OK);
    (void)motech_rng_next_u32(motech_shared_random_authority(&shared));
    EXPECT_RNG(r, part.hash(part.self, &hash) == MOTECH_OK && hash != start);
    EXPECT_RNG(r, part.restore(part.self, saved, size - 1) == MOTECH_ERR_FORMAT);
    EXPECT_RNG(r, shared.authority.state != STARTED_AUTHORITY_STATE);
    EXPECT_RNG(r, part.restore(part.self, saved, size) == MOTECH_OK);
    EXPECT_RNG(r, part.hash(part.self, &hash) == MOTECH_OK && hash == start);
    EXPECT_RNG(r, shared.authority.state == STARTED_AUTHORITY_STATE);
}

/** Every number a replayed run of the simulation draws. */
typedef struct Trace {
    uint32_t keyed[ROLLBACK_STEPS];
    uint32_t authority[ROLLBACK_STEPS];
} Trace;

/** Runs the steps of a match, drawing keyed and authority numbers at each. */
static void run_steps(MoTechSharedRandom *shared, Trace *trace) {
    for (int i = 0; i < ROLLBACK_STEPS; i++) {
        motech_shared_random_advance(shared);
        MoTechRng rng = motech_shared_random_keyed(shared, shared->step,
                                                   (uint32_t)i % ROLLBACK_ENTITIES, ROLLBACK_TAG);
        trace->keyed[i] = motech_rng_next_u32(&rng);
        trace->authority[i] = motech_rng_next_u32(motech_shared_random_authority(shared));
    }
}

/** A loaded record draws the same numbers and ends in the same bytes. */
static void check_rollback(MoTechConformance *r) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, VECTOR_SEED);
    motech_shared_random_advance(&shared);
    (void)motech_rng_next_u32(motech_shared_random_authority(&shared));
    uint8_t saved[MOTECH_SHARED_RANDOM_BYTES] = {0};
    uint8_t first_end[MOTECH_SHARED_RANDOM_BYTES] = {0};
    uint8_t second_end[MOTECH_SHARED_RANDOM_BYTES] = {0};
    Trace first;
    Trace second;
    EXPECT_RNG(r, motech_shared_random_write(&shared, saved) == MOTECH_OK);
    run_steps(&shared, &first);
    EXPECT_RNG(r, motech_shared_random_write(&shared, first_end) == MOTECH_OK);
    EXPECT_RNG(r, motech_shared_random_read(&shared, saved, sizeof(saved)) == MOTECH_OK);
    run_steps(&shared, &second);
    EXPECT_RNG(r, motech_shared_random_write(&shared, second_end) == MOTECH_OK);
    EXPECT_RNG(r, memcmp(first.keyed, second.keyed, sizeof(first.keyed)) == 0);
    EXPECT_RNG(r, memcmp(first.authority, second.authority, sizeof(first.authority)) == 0);
    EXPECT_RNG(r, memcmp(first_end, second_end, sizeof(first_end)) == 0);
}

int motech_conformance_shared_random(MoTechConformance *r) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    check_seeding(r);
    check_ranges(r);
    check_chance(r);
    check_unit_floats(r);
    check_bounded_floats(r);
    check_weighted(r);
    check_refused_whole(r);
    check_refused_floats(r, motech_rng_range_f32);
    check_refused_floats(r, motech_rng_triangular_f32);
    check_refused_weights(r);
    check_seed_text(r);
    check_shared_start(r);
    check_keyed(r);
    check_authority(r);
    check_refused_record(r);
    check_state_part(r);
    check_rollback(r);
    return motech_toy_verdict(r);
}

/** Accepts the hook of the probe GameMod, which boot must never reach. */
static int probe_init(void *self, const MoTechHost *host) {
    (void)self;
    (void)host;
    return MOTECH_OK;
}

/** Stands in for the shutdown of the probe GameMod. */
static void probe_shutdown(void *self) {
    (void)self;
}

/** Stands in for the tick and render of the probe GameMod. */
static void probe_step(void *self, double value) {
    (void)self;
    (void)value;
}

/** Stands in for the input hook of the probe GameMod. */
static void probe_input(void *self, const MoTechInputEvent *event) {
    (void)self;
    (void)event;
}

/** Stands in for the state hook of the probe GameMod, which holds none. */
static int probe_state(void *self, MoTechStateSet *out) {
    (void)self;
    *out = (MoTechStateSet){0};
    return MOTECH_OK;
}

/** Stands in for the event hook of the probe GameMod. */
static void probe_event(void *self, const MoTechTickEvent *event) {
    (void)self;
    (void)event;
}

/** Drops the log lines of the probe engine, whose refusal is expected. */
static void quiet_log(void *user, int level, const char *message) {
    (void)user;
    (void)level;
    (void)message;
}

static const MoTechGameModApi HOOKLESS_MOD = {
    .table = MOTECH_TABLE_HEADER(MoTechGameModApi),
    .init = probe_init,
    .shutdown = probe_shutdown,
    .tick = probe_step,
    .render = probe_step,
    .on_input = probe_input,
    .state = probe_state,
    .on_event = probe_event,
};

/** A second engine refuses a GameMod whose only missing callback is reseed. */
static void check_missing_hook(MoTechConformance *r) {
    const MoTechEngineConfig config = {.table = MOTECH_TABLE_HEADER(MoTechEngineConfig),
                                       .log = quiet_log};
    MoTechEngine *probe = motech_engine_create(&config);
    EXPECT_RNG(r, probe != nullptr);
    if (!probe) {
        return;
    }
    const MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                                   .kind = MOTECH_PLUGIN_GAMEMOD,
                                   .api_size = (uint32_t)sizeof(HOOKLESS_MOD),
                                   .name = "hookless",
                                   .api = &HOOKLESS_MOD};
    EXPECT_RNG(r, motech_engine_register_plugin(probe, &info) == MOTECH_OK);
    EXPECT_RNG(r, motech_engine_boot(probe) == MOTECH_ERR_CONTRACT);
    EXPECT_RNG(r, strstr(motech_engine_contract_error(probe), "reseed") != nullptr);
    motech_engine_destroy(probe);
}

/** The engine takes a pinned seed, refuses malformed ones and draws entropy at 0. */
static void check_seed_cvar(MoTechConformance *r, MoTechEngine *engine) {
    MoTechCvarRegistry *cvars = motech_engine_cvars(engine);
    EXPECT_RNG(r, motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, VECTOR_SEED_TEXT) == MOTECH_OK);
    motech_toy_settle(r, engine);
    EXPECT_RNG(r, motech_engine_rng_seed(engine) == VECTOR_SEED);
    for (size_t i = 0; i < COUNT_OF(BAD_SEEDS); i++) {
        EXPECT_RNG(r, motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, BAD_SEEDS[i]) ==
                          MOTECH_ERR_INVALID);
    }
    EXPECT_RNG(r, motech_engine_rng_seed(engine) == VECTOR_SEED);
    EXPECT_RNG(r, motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, "0") == MOTECH_OK);
    motech_toy_settle(r, engine);
    const uint64_t entropy = motech_engine_rng_seed(engine);
    EXPECT_RNG(r, entropy != 0 && motech_engine_rng_seed(engine) == entropy);
}

/** A reset reaches the reseed hook of the booted game. */
static void check_reset(MoTechConformance *r, MoTechEngine *engine) {
    const MoTechPluginInfo *info =
        motech_plugin_find(motech_engine_plugins(engine), MOTECH_PLUGIN_GAMEMOD);
    const MoTechGameModApi *mod = info ? (const MoTechGameModApi *)info->api : nullptr;
    EXPECT_RNG(r, mod != nullptr && mod->reseed != nullptr);
    EXPECT_RNG(r, motech_console_has_command(motech_engine_console(engine), "rng_reset"));
    EXPECT_RNG(r, motech_engine_reset_rng(engine) == MOTECH_OK);
}

/** Runs the engine seed checks, then restores the seed and reseeds the game from it. */
static void check_engine_seed(MoTechConformance *r, MoTechEngine *engine) {
    MoTechCvarRegistry *cvars = motech_engine_cvars(engine);
    const MoTechCvar *cvar = motech_cvar_find(cvars, MOTECH_CVAR_G_RNGSEED);
    EXPECT_RNG(r, cvar != nullptr);
    if (!cvar) {
        return;
    }
    const size_t size = strlen(cvar->string) + 1;
    char *saved = (char *)malloc(size);
    EXPECT_RNG(r, saved != nullptr);
    if (!saved) {
        return;
    }
    memcpy(saved, cvar->string, size);
    check_seed_cvar(r, engine);
    check_reset(r, engine);
    EXPECT_RNG(r, motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, saved) == MOTECH_OK);
    EXPECT_RNG(r, motech_engine_reset_rng(engine) == MOTECH_OK);
    motech_toy_settle(r, engine);
    free(saved);
}

int motech_conformance_rng(MoTechConformance *r, MoTechEngine *engine) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    (void)motech_conformance_shared_random(r);
    EXPECT_RNG(r, engine != nullptr);
    if (engine) {
        check_engine_seed(r, engine);
        check_missing_hook(r);
    }
    return motech_toy_verdict(r);
}
