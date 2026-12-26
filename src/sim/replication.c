#include <math.h>
#include <string.h>

#include "motech/pack.h"
#include "motech/sim.h"

/**
 * @module The checks of a replication schema and its digest. Equal schemas MUST give equal digests
 * on every platform.
 */

/** Sizes of the canonical schema form and of one field value. */
enum {
    FIELD_VALUE_BYTES = 4,
    FIELD_BITS_MAX = 32,
    DIGEST_BYTES = 32,
    BYTE_BITS = 8,
    FORM_COUNT_BYTES = 4,
    FORM_CLASS_BYTES = 4,
    FORM_FIELD_BYTES = 12,
    FORM_MAX_BYTES = FORM_COUNT_BYTES +
        MOTECH_ENTITY_CLASS_MAX * (FORM_CLASS_BYTES + MOTECH_ENTITY_FIELD_MAX * FORM_FIELD_BYTES)
};

/** Tests the value bounds that belong to the kind of a field. */
static bool field_bounds_valid(const MoTechFieldDef *field) {
    if (field->kind == MOTECH_FIELD_RANGE) {
        return isfinite(field->min) && isfinite(field->max) && field->min < field->max;
    }
    return field->min == 0.0F && field->max == 0.0F;
}

/** Tests one field against the state record that holds it. */
static bool field_valid(const MoTechFieldDef *field, uint32_t state_bytes) {
    if (field->offset % FIELD_VALUE_BYTES != 0 ||
        (uint32_t)field->offset + FIELD_VALUE_BYTES > state_bytes) {
        return false;
    }
    if (field->kind < MOTECH_FIELD_UINT || field->kind > MOTECH_FIELD_TURN) {
        return false;
    }
    if (field->bits < 1 || field->bits > FIELD_BITS_MAX) {
        return false;
    }
    if (field->kind == MOTECH_FIELD_FLOAT && field->bits != FIELD_BITS_MAX) {
        return false;
    }
    return field_bounds_valid(field);
}

/** Tests the layout of one entity class with all its fields. */
static bool class_valid(const MoTechEntityClass *entry) {
    if (entry->fields == nullptr || entry->field_count < 1 ||
        entry->field_count > MOTECH_ENTITY_FIELD_MAX) {
        return false;
    }
    if (entry->state_bytes % FIELD_VALUE_BYTES != 0 ||
        entry->state_bytes > MOTECH_ENTITY_STATE_MAX_BYTES) {
        return false;
    }
    for (uint32_t i = 0; i < entry->field_count; i++) {
        if (!field_valid(&entry->fields[i], entry->state_bytes)) {
            return false;
        }
    }
    return true;
}

/** Tests that every replication callback is set. */
static bool callbacks_set(const MoTechReplicationOps *ops) {
    bool reading = ops->gather != nullptr && ops->read != nullptr && ops->priority != nullptr;
    bool logging =
        ops->log_apply != nullptr && ops->baseline_save != nullptr && ops->baseline_load != nullptr;
    return reading && logging;
}

int motech_replication_ops_check(const MoTechReplicationOps *ops) {
    if (ops == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int status = motech_table_check(
        &ops->table, MOTECH_TABLE_BYTES_THROUGH(MoTechReplicationOps, baseline_load));
    if (status != MOTECH_OK) {
        return status;
    }
    bool miscounted = ops->class_count < 1 || ops->class_count > MOTECH_ENTITY_CLASS_MAX;
    if (!callbacks_set(ops) || ops->classes == nullptr || miscounted) {
        return MOTECH_ERR_CONTRACT;
    }
    for (uint32_t i = 0; i < ops->class_count; i++) {
        if (!class_valid(&ops->classes[i])) {
            return MOTECH_ERR_CONTRACT;
        }
    }
    return MOTECH_OK;
}

/** Appends a number in little endian order and returns the new end. */
static size_t form_put(uint8_t *form, size_t at, uint32_t value, size_t bytes) {
    for (size_t i = 0; i < bytes; i++) {
        form[at + i] = (uint8_t)(value >> (i * BYTE_BITS));
    }
    return at + bytes;
}

/** The bits of a bound, with the one zero that both signs of zero stand for. */
static uint32_t bound_bits(float bound) {
    float canonical = bound == 0.0F ? 0.0F : bound;
    uint32_t bits = 0;
    memcpy(&bits, &canonical, sizeof(bits));
    return bits;
}

/** Appends the canonical form of one field and returns the new end. */
static size_t form_field(uint8_t *form, size_t at, const MoTechFieldDef *field) {
    uint32_t low = 0;
    uint32_t high = 0;
    if (field->kind == MOTECH_FIELD_RANGE) {
        low = bound_bits(field->min);
        high = bound_bits(field->max);
    }
    at = form_put(form, at, field->offset, sizeof(field->offset));
    at = form_put(form, at, field->kind, sizeof(field->kind));
    at = form_put(form, at, field->bits, sizeof(field->bits));
    at = form_put(form, at, low, sizeof(low));
    return form_put(form, at, high, sizeof(high));
}

void motech_replication_digest(const MoTechReplicationOps *ops, uint8_t out[DIGEST_BYTES]) {
    uint8_t form[FORM_MAX_BYTES];
    size_t at = form_put(form, 0, ops->class_count, sizeof(ops->class_count));
    for (uint32_t c = 0; c < ops->class_count; c++) {
        const MoTechEntityClass *entry = &ops->classes[c];
        at = form_put(form, at, entry->field_count, sizeof(entry->field_count));
        at = form_put(form, at, entry->state_bytes, sizeof(entry->state_bytes));
        for (uint32_t f = 0; f < entry->field_count; f++) {
            at = form_field(form, at, &entry->fields[f]);
        }
    }
    MoTechDigest digest;
    motech_pack_sha256(form, at, &digest);
    memcpy(out, digest.bytes, sizeof(digest.bytes));
}
