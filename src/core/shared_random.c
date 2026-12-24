#include "motech/shared_random.h"

/* The canonical byte form holds three words, each with the lowest byte first. */
constexpr size_t WORD_BYTES = sizeof(uint64_t);
constexpr size_t SEED_OFFSET = 0;
constexpr size_t STEP_OFFSET = SEED_OFFSET + WORD_BYTES;
constexpr size_t AUTHORITY_OFFSET = STEP_OFFSET + WORD_BYTES;
constexpr unsigned BYTE_BITS = 8;
constexpr unsigned ENTITY_SHIFT_BITS = 32;

static_assert(AUTHORITY_OFFSET + WORD_BYTES == MOTECH_SHARED_RANDOM_BYTES,
              "three words fill the canonical byte form");

/** Stores one word as bytes, lowest first, on any machine. */
static void put_word(uint8_t *bytes, uint64_t word) {
    for (size_t i = 0; i < WORD_BYTES; i++) {
        bytes[i] = (uint8_t)(word >> (i * BYTE_BITS));
    }
}

/** Loads one word from bytes, lowest first, on any machine. */
static uint64_t get_word(const uint8_t *bytes) {
    uint64_t word = 0;
    for (size_t i = 0; i < WORD_BYTES; i++) {
        word |= (uint64_t)bytes[i] << (i * BYTE_BITS);
    }
    return word;
}

void motech_shared_random_start(MoTechSharedRandom *shared, uint64_t seed) {
    shared->seed = seed;
    shared->step = 0;
    motech_rng_seed(&shared->authority, seed, motech_rng_key(MOTECH_SHARED_RANDOM_AUTHORITY_LABEL));
}

void motech_shared_random_advance(MoTechSharedRandom *shared) {
    shared->step++;
}

MoTechRng motech_shared_random_keyed(const MoTechSharedRandom *shared, uint64_t step,
                                     uint32_t entity, uint32_t tag) {
    MoTechRng rng;
    motech_rng_seed(&rng, shared->seed, step);
    motech_rng_seed(&rng, rng.state, ((uint64_t)entity << ENTITY_SHIFT_BITS) | tag);
    return rng;
}

MoTechRng *motech_shared_random_authority(MoTechSharedRandom *shared) {
    return &shared->authority;
}

int motech_shared_random_write(const MoTechSharedRandom *shared, uint8_t *bytes) {
    if (!shared || !bytes) {
        return MOTECH_ERR_INVALID;
    }
    put_word(bytes + SEED_OFFSET, shared->seed);
    put_word(bytes + STEP_OFFSET, shared->step);
    put_word(bytes + AUTHORITY_OFFSET, shared->authority.state);
    return MOTECH_OK;
}

int motech_shared_random_read(MoTechSharedRandom *shared, const uint8_t *bytes, size_t size) {
    if (!shared || !bytes) {
        return MOTECH_ERR_INVALID;
    }
    if (size != MOTECH_SHARED_RANDOM_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    shared->seed = get_word(bytes + SEED_OFFSET);
    shared->step = get_word(bytes + STEP_OFFSET);
    shared->authority.state = get_word(bytes + AUTHORITY_OFFSET);
    return MOTECH_OK;
}

/* ---- the part of the tick state ---- */

/** Saves the canonical bytes of the record. */
static int save_record(void *self, void *bytes, size_t capacity, size_t *size) {
    if (capacity < MOTECH_SHARED_RANDOM_BYTES) {
        return MOTECH_ERR_FULL;
    }
    *size = MOTECH_SHARED_RANDOM_BYTES;
    return motech_shared_random_write(self, bytes);
}

/** Restores the record from its canonical bytes. */
static int restore_record(void *self, const void *bytes, size_t size) {
    return motech_shared_random_read(self, bytes, size);
}

/** Digests the canonical bytes of the record. */
static int hash_record(void *self, uint64_t *out) {
    uint8_t bytes[MOTECH_SHARED_RANDOM_BYTES];
    int rc = motech_shared_random_write(self, bytes);
    if (rc == MOTECH_OK) {
        *out = motech_state_mix(MOTECH_STATE_HASH_START, bytes, sizeof(bytes));
    }
    return rc;
}

int motech_shared_random_state_part(MoTechSharedRandom *shared, MoTechStatePart *out) {
    if (!shared || !out) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechStatePart){.name = "random",
                             .self = shared,
                             .max_bytes = MOTECH_SHARED_RANDOM_BYTES,
                             .save = save_record,
                             .restore = restore_record,
                             .hash = hash_record};
    return MOTECH_OK;
}
