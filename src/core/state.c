#include "motech/state.h"

#include <string.h>

/*
 * A saved block is a header, one table row for each part and the parts themselves. Every number of
 * the header and the table is little endian, so a block reads the same on every machine.
 */

constexpr uint32_t STATE_MAGIC = 0x5354544du; /* "MTTS" */
constexpr uint32_t STATE_FORMAT = 1;
constexpr uint64_t HASH_PRIME = 1099511628211ull;
constexpr size_t STATE_ALIGN = 16;
constexpr unsigned BYTE_BITS = 8;

/** The places of the numbers in the header and in a table row. */
enum {
    AT_MAGIC = 0,
    AT_FORMAT = 4,
    AT_COUNT = 8,
    AT_TOTAL = 16,
    HEADER_BYTES = 32,
    ROW_AT_SIZE = MOTECH_STATE_NAME_BYTES,
    ROW_BYTES = MOTECH_STATE_NAME_BYTES + 8
};

/** Rounds a size up to the alignment of a part. */
static size_t padded(size_t size) {
    return (size + STATE_ALIGN - 1) / STATE_ALIGN * STATE_ALIGN;
}

/** The bytes in front of the first part. */
static size_t table_bytes(uint32_t count) {
    return HEADER_BYTES + (size_t)count * ROW_BYTES;
}

/** True when one part is complete and no earlier part has its name. */
static bool part_ok(const MoTechStateSet *set, uint32_t index) {
    const MoTechStatePart *part = &set->parts[index];
    if (part->name == nullptr || part->name[0] == 0 ||
        strlen(part->name) >= MOTECH_STATE_NAME_BYTES) {
        return false;
    }
    for (uint32_t i = 0; i < index; i++) {
        if (strcmp(set->parts[i].name, part->name) == 0) {
            return false;
        }
    }
    bool callable = part->save && part->restore && part->hash;
    return callable && part->max_bytes >= 1 && part->max_bytes <= MOTECH_STATE_PART_MAX_BYTES;
}

int motech_state_check(const MoTechStateSet *set) {
    if (set == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    bool parts_missing = set->count > 0 && set->parts == nullptr;
    if (set->count > MOTECH_STATE_PARTS_MAX || parts_missing) {
        return MOTECH_ERR_CONTRACT;
    }
    for (uint32_t i = 0; i < set->count; i++) {
        if (!part_ok(set, i)) {
            return MOTECH_ERR_CONTRACT;
        }
    }
    return MOTECH_OK;
}

size_t motech_state_bytes(const MoTechStateSet *set) {
    size_t total = table_bytes(set->count);
    for (uint32_t i = 0; i < set->count; i++) {
        total += padded(set->parts[i].max_bytes);
    }
    return total;
}

/** Saves one part at `at`, fills its table row and moves `at` past it. */
static int save_part(const MoTechStatePart *part, uint8_t *row, uint8_t *block, size_t capacity,
                     size_t *at) {
    size_t room = capacity - *at;
    size_t size = 0;
    int rc =
        part->save(part->self, block + *at, room < part->max_bytes ? room : part->max_bytes, &size);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (size > part->max_bytes) {
        return MOTECH_ERR_CONTRACT; /* no restore would take such a block */
    }
    if (size > room || padded(size) > room) {
        return MOTECH_ERR_FULL;
    }
    memset(block + *at + size, 0, padded(size) - size);
    memset(row, 0, MOTECH_STATE_NAME_BYTES);
    memcpy(row, part->name, strlen(part->name));
    motech_state_put_u64(row + ROW_AT_SIZE, size);
    *at += padded(size);
    return MOTECH_OK;
}

int motech_state_save(const MoTechStateSet *set, void *bytes, size_t capacity, size_t *size) {
    if (set == nullptr || bytes == nullptr || size == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    /* a bad part would overflow its table row or call through a null pointer */
    int checked = motech_state_check(set);
    if (checked != MOTECH_OK) {
        return checked;
    }
    size_t at = table_bytes(set->count);
    if (capacity < at) {
        return MOTECH_ERR_FULL;
    }
    uint8_t *block = bytes;
    memset(block, 0, HEADER_BYTES);
    for (uint32_t i = 0; i < set->count; i++) {
        uint8_t *row = block + table_bytes(i);
        int rc = save_part(&set->parts[i], row, block, capacity, &at);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    motech_state_put_u32(block + AT_MAGIC, STATE_MAGIC);
    motech_state_put_u32(block + AT_FORMAT, STATE_FORMAT);
    motech_state_put_u32(block + AT_COUNT, set->count);
    motech_state_put_u64(block + AT_TOTAL, at);
    *size = at;
    return MOTECH_OK;
}

/** True when the header and the table of a block fit the set and the size. */
static bool block_ok(const MoTechStateSet *set, const uint8_t *block, size_t size) {
    size_t at = table_bytes(set->count);
    bool foreign = size < at || motech_state_get_u32(block + AT_MAGIC) != STATE_MAGIC ||
                   motech_state_get_u32(block + AT_FORMAT) != STATE_FORMAT;
    foreign = foreign || motech_state_get_u32(block + AT_COUNT) != set->count ||
              motech_state_get_u64(block + AT_TOTAL) != size;
    if (foreign) {
        return false;
    }
    for (uint32_t i = 0; i < set->count; i++) {
        const uint8_t *row = block + table_bytes(i);
        const uint64_t part = motech_state_get_u64(row + ROW_AT_SIZE);
        const char *name = set->parts[i].name;
        if (memcmp(row, name, strlen(name) + 1) != 0 || part > set->parts[i].max_bytes ||
            padded((size_t)part) > size - at) {
            return false;
        }
        at += padded((size_t)part);
    }
    return at == size;
}

int motech_state_restore(const MoTechStateSet *set, const void *bytes, size_t size) {
    if (set == nullptr || bytes == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int checked = motech_state_check(set);
    if (checked != MOTECH_OK) {
        return checked;
    }
    const uint8_t *block = bytes;
    if (!block_ok(set, block, size)) {
        return MOTECH_ERR_FORMAT;
    }
    size_t at = table_bytes(set->count);
    for (uint32_t i = 0; i < set->count; i++) {
        const uint8_t *row = block + table_bytes(i);
        const size_t part = (size_t)motech_state_get_u64(row + ROW_AT_SIZE);
        int rc = set->parts[i].restore(set->parts[i].self, block + at, part);
        if (rc != MOTECH_OK) {
            return rc;
        }
        at += padded(part);
    }
    return MOTECH_OK;
}

int motech_state_hash(const MoTechStateSet *set, MoTechStateHash *out) {
    if (set == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int checked = motech_state_check(set);
    if (checked != MOTECH_OK) {
        return checked;
    }
    MoTechStateHash digest = {.total = MOTECH_STATE_HASH_START, .count = set->count};
    for (uint32_t i = 0; i < set->count; i++) {
        int rc = set->parts[i].hash(set->parts[i].self, &digest.parts[i]);
        if (rc != MOTECH_OK) {
            return rc;
        }
        digest.total = (digest.total ^ digest.parts[i]) * HASH_PRIME;
    }
    *out = digest;
    return MOTECH_OK;
}

uint32_t motech_state_diverged(const MoTechStateHash *a, const MoTechStateHash *b) {
    uint32_t both = a->count < b->count ? a->count : b->count;
    both = both < MOTECH_STATE_PARTS_MAX ? both : MOTECH_STATE_PARTS_MAX;
    uint32_t i = 0;
    while (i < both && a->parts[i] == b->parts[i]) {
        i++;
    }
    return i;
}

uint64_t motech_state_mix(uint64_t hash, const void *bytes, size_t size) {
    const uint8_t *in = bytes;
    for (size_t i = 0; i < size; i++) {
        hash = (hash ^ in[i]) * HASH_PRIME;
    }
    return hash;
}

void motech_state_put_u32(uint8_t *bytes, uint32_t value) {
    for (size_t i = 0; i < sizeof(value); i++) {
        bytes[i] = (uint8_t)(value >> (BYTE_BITS * i));
    }
}

uint32_t motech_state_get_u32(const uint8_t *bytes) {
    uint32_t value = 0;
    for (size_t i = 0; i < sizeof(value); i++) {
        value |= (uint32_t)bytes[i] << (BYTE_BITS * i);
    }
    return value;
}

void motech_state_put_u64(uint8_t *bytes, uint64_t value) {
    for (size_t i = 0; i < sizeof(value); i++) {
        bytes[i] = (uint8_t)(value >> (BYTE_BITS * i));
    }
}

uint64_t motech_state_get_u64(const uint8_t *bytes) {
    uint64_t value = 0;
    for (size_t i = 0; i < sizeof(value); i++) {
        value |= (uint64_t)bytes[i] << (BYTE_BITS * i);
    }
    return value;
}
