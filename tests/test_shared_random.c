#include "check.h"
#include "motech/shared_random.h"

/* The match seed of the known answer vectors. */
constexpr uint64_t SEED = 0x1234567890ABCDEFu;
/* How many draws each keyed vector lists. */
#define KEYED_DRAWS 3

/** One known answer of a keyed generator. */
typedef struct KeyedVector {
    uint64_t step;
    uint32_t entity;
    uint32_t tag;
    uint64_t state;
    uint32_t draws[KEYED_DRAWS];
} KeyedVector;

static const KeyedVector KEYED[] = {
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
constexpr size_t KEYED_COUNT = sizeof(KEYED) / sizeof(KEYED[0]);

/* The byte form right after start, then after 3 advances and 2 authority draws. */
static const uint8_t STARTED_BYTES[MOTECH_SHARED_RANDOM_BYTES] = {
    0xEF, 0xCD, 0xAB, 0x90, 0x78, 0x56, 0x34, 0x12, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x5F, 0x65, 0xA9, 0xB5, 0x17, 0xC5, 0xD9, 0x32};
static const uint8_t PLAYED_BYTES[MOTECH_SHARED_RANDOM_BYTES] = {
    0xEF, 0xCD, 0xAB, 0x90, 0x78, 0x56, 0x34, 0x12, 0x03, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x89, 0x5D, 0x3E, 0xB4, 0x8A, 0xB8, 0x48, 0x6F};

/** Draws from a keyed generator and compares every number with its vector. */
static void check_keyed(const MoTechSharedRandom *shared, const KeyedVector *vector) {
    MoTechRng rng = motech_shared_random_keyed(shared, vector->step, vector->entity, vector->tag);
    CHECK_EQ(rng.state, vector->state);
    for (size_t i = 0; i < KEYED_DRAWS; i++) {
        CHECK_EQ(motech_rng_next_u32(&rng), vector->draws[i]);
    }
}

/** Start stores the seed, clears the step and seeds the authority from its label. */
static void test_start(void) {
    CHECK_EQ(motech_rng_key(MOTECH_SHARED_RANDOM_AUTHORITY_LABEL), 0xE21C0B512D5026E7u);

    MoTechSharedRandom shared;
    memset(&shared, 0xFF, sizeof(shared));
    motech_shared_random_start(&shared, SEED);
    CHECK_EQ(shared.seed, SEED);
    CHECK_EQ(shared.step, 0u);
    CHECK_EQ(shared.authority.state, 0x32D9C517B5A9655Fu);

    MoTechSharedRandom again;
    motech_shared_random_start(&again, SEED);
    CHECK_EQ(memcmp(&shared, &again, sizeof(shared)), 0);

    motech_shared_random_start(&shared, 0);
    CHECK_EQ(shared.authority.state, 0x96F03E7870018728u);
    CHECK_EQ(motech_rng_next_u32(motech_shared_random_authority(&shared)), 0x1F7C9AC0u);
}

/** Keyed generators match their vectors in any order and leave the record alone. */
static void test_keyed_order(void) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, SEED);
    const MoTechSharedRandom before = shared;
    for (size_t i = 0; i < KEYED_COUNT; i++) {
        check_keyed(&shared, &KEYED[i]);
    }
    for (size_t i = KEYED_COUNT; i > 0; i--) {
        check_keyed(&shared, &KEYED[i - 1]);
    }
    CHECK_EQ(memcmp(&shared, &before, sizeof(shared)), 0);
}

/** Authority draws and steps never change what a key gives, and keys never move the authority. */
static void test_authority(void) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, SEED);
    MoTechRng *authority = motech_shared_random_authority(&shared);
    CHECK(authority == &shared.authority);
    CHECK_EQ(motech_rng_next_u32(authority), 0x55586913u);
    check_keyed(&shared, &KEYED[0]);
    motech_shared_random_advance(&shared);
    CHECK_EQ(shared.step, 1u);
    CHECK_EQ(shared.seed, SEED);
    CHECK_EQ(motech_rng_next_u32(authority), 0x6589C036u);
    CHECK_EQ(shared.authority.state, 0x6F48B88AB43E5D89u);
    check_keyed(&shared, &KEYED[1]);
    CHECK_EQ(motech_rng_next_u32(authority), 0xE6FDACF5u);
}

/** The byte form matches its vectors, and reading it back repeats every later draw. */
static void test_round_trip(void) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, SEED);
    uint8_t bytes[MOTECH_SHARED_RANDOM_BYTES] = {0};
    CHECK_EQ(motech_shared_random_write(&shared, bytes), MOTECH_OK);
    CHECK_EQ(memcmp(bytes, STARTED_BYTES, sizeof(bytes)), 0);

    for (int i = 0; i < 3; i++) {
        motech_shared_random_advance(&shared);
    }
    (void)motech_rng_next_u32(motech_shared_random_authority(&shared));
    (void)motech_rng_next_u32(motech_shared_random_authority(&shared));
    CHECK_EQ(motech_shared_random_write(&shared, bytes), MOTECH_OK);
    CHECK_EQ(memcmp(bytes, PLAYED_BYTES, sizeof(bytes)), 0);

    MoTechSharedRandom restored;
    motech_shared_random_start(&restored, 0);
    CHECK_EQ(motech_shared_random_read(&restored, bytes, sizeof(bytes)), MOTECH_OK);
    CHECK_EQ(memcmp(&restored, &shared, sizeof(shared)), 0);
    CHECK_EQ(motech_rng_next_u32(motech_shared_random_authority(&restored)), 0xE6FDACF5u);
}

/** A refused write or read reports its cause and changes neither bytes nor record. */
static void test_refusals(void) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, SEED);
    const MoTechSharedRandom before = shared;

    uint8_t bytes[MOTECH_SHARED_RANDOM_BYTES + 1];
    uint8_t untouched[sizeof(bytes)];
    memset(bytes, 0xA5, sizeof(bytes));
    memset(untouched, 0xA5, sizeof(untouched));
    CHECK_EQ(motech_shared_random_write(nullptr, bytes), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_shared_random_write(&shared, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(memcmp(bytes, untouched, sizeof(bytes)), 0);

    CHECK_EQ(motech_shared_random_read(nullptr, bytes, MOTECH_SHARED_RANDOM_BYTES),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_shared_random_read(&shared, nullptr, MOTECH_SHARED_RANDOM_BYTES),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_shared_random_read(&shared, nullptr, 0), MOTECH_ERR_INVALID);

    static const size_t sizes[] = {0, MOTECH_SHARED_RANDOM_BYTES - 1,
                                   MOTECH_SHARED_RANDOM_BYTES + 1};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CHECK_EQ(motech_shared_random_read(&shared, bytes, sizes[i]), MOTECH_ERR_FORMAT);
    }
    CHECK_EQ(memcmp(&shared, &before, sizeof(shared)), 0);
}

/** The step wraps at its limit, and 37 or 984 advances give the keys of that step number. */
static void test_step_limits(void) {
    static const uint64_t rates[] = {37, 984};
    for (size_t i = 0; i < 2; i++) {
        MoTechSharedRandom stepped;
        motech_shared_random_start(&stepped, SEED);
        for (uint64_t step = 0; step < rates[i]; step++) {
            motech_shared_random_advance(&stepped);
        }
        CHECK_EQ(stepped.step, rates[i]);
        MoTechRng one = motech_shared_random_keyed(&stepped, stepped.step, 3, 7);
        MoTechRng two = motech_shared_random_keyed(&stepped, rates[i], 3, 7);
        CHECK_EQ(one.state, two.state);
        stepped.step = UINT64_MAX;
        motech_shared_random_advance(&stepped);
        CHECK_EQ(stepped.step, 0u);
    }

    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, UINT64_MAX);
    MoTechStatePart part;
    CHECK_EQ(motech_shared_random_state_part(nullptr, &part), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_shared_random_state_part(&shared, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_shared_random_state_part(&shared, &part), MOTECH_OK);
    uint8_t bytes[MOTECH_SHARED_RANDOM_BYTES];
    size_t size = 0;
    CHECK_EQ(part.save(part.self, bytes, sizeof(bytes) - 1, &size), MOTECH_ERR_FULL);
    CHECK_EQ(size, 0u);
    CHECK_EQ(part.save(part.self, bytes, sizeof(bytes), &size), MOTECH_OK);
    CHECK_EQ(size, sizeof(bytes));
}

/** The tick state part saves, restores and digests the same canonical bytes. */
static void test_state_part(void) {
    MoTechSharedRandom shared;
    motech_shared_random_start(&shared, SEED);
    MoTechStatePart part;
    CHECK_EQ(motech_shared_random_state_part(&shared, &part), MOTECH_OK);
    CHECK_STR(part.name, "random");
    CHECK_EQ(part.max_bytes, (size_t)MOTECH_SHARED_RANDOM_BYTES);
    const MoTechStateSet set = {.parts = &part, .count = 1};
    CHECK_EQ(motech_state_check(&set), MOTECH_OK);

    uint64_t digest = 0;
    CHECK_EQ(part.hash(part.self, &digest), MOTECH_OK);
    CHECK_EQ(digest,
             motech_state_mix(MOTECH_STATE_HASH_START, STARTED_BYTES, sizeof(STARTED_BYTES)));

    uint8_t block[128];
    size_t size = 0;
    CHECK_EQ(motech_state_save(&set, block, sizeof(block), &size), MOTECH_OK);
    const uint32_t first = motech_rng_next_u32(motech_shared_random_authority(&shared));
    motech_shared_random_advance(&shared);
    uint64_t moved = 0;
    CHECK_EQ(part.hash(part.self, &moved), MOTECH_OK);
    CHECK(moved != digest);
    CHECK_EQ(motech_state_restore(&set, block, size), MOTECH_OK);
    CHECK_EQ(shared.step, 0u);
    CHECK_EQ(motech_rng_next_u32(motech_shared_random_authority(&shared)), first);

    const MoTechSharedRandom before = shared;
    CHECK_EQ(part.restore(part.self, STARTED_BYTES, sizeof(STARTED_BYTES) - 1), MOTECH_ERR_FORMAT);
    CHECK_EQ(part.restore(part.self, STARTED_BYTES, 0), MOTECH_ERR_FORMAT);
    CHECK_EQ(memcmp(&shared, &before, sizeof(shared)), 0);
}

/** Runs every check of the Shared layer. */
int main(void) {
    test_begin();
    test_start();
    test_keyed_order();
    test_authority();
    test_round_trip();
    test_refusals();
    test_step_limits();
    test_state_part();
    return test_finish();
}
