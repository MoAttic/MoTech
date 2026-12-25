#include <float.h>
#include <math.h>

#include "check.h"
#include "motech/pack.h"
#include "motech/sim.h"

/** A schema of one class with a small count and a ranged float. */
static const MoTechFieldDef FIELDS[] = {
    {.offset = 0, .kind = MOTECH_FIELD_UINT, .bits = 7},
    {.offset = 4, .kind = MOTECH_FIELD_RANGE, .bits = 16, .min = -1.0F, .max = 1.0F},
};

/** Stands in for gather, which the check never runs. */
static int fake_gather(void *self, MoTechEntityRef *out, uint32_t capacity) {
    (void)self;
    (void)out;
    (void)capacity;
    return 0;
}

/** Stands in for read, which the check never runs. */
static int fake_read(void *self, const MoTechEntityRef *entity, void *state) {
    (void)self;
    (void)entity;
    (void)state;
    return MOTECH_OK;
}

/** Stands in for priority, which the check never runs. */
static uint8_t fake_priority(void *self, const MoTechEntityRef *entity,
                             MoTechParticipantId viewer) {
    (void)self;
    (void)entity;
    (void)viewer;
    return 0;
}

/** Stands in for log_apply, which the check never runs. */
static int fake_apply(void *self, uint32_t kind, const void *data, size_t size) {
    (void)self;
    (void)kind;
    (void)data;
    (void)size;
    return MOTECH_OK;
}

/** Stands in for baseline_save, which the check never runs. */
static int fake_save(void *self, void *data, size_t capacity, size_t *size) {
    (void)self;
    (void)data;
    (void)capacity;
    *size = 0;
    return MOTECH_OK;
}

/** Stands in for baseline_load, which the check never runs. */
static int fake_load(void *self, const void *data, size_t size) {
    (void)self;
    (void)data;
    (void)size;
    return MOTECH_OK;
}

/** Builds a valid table over the given classes. */
static MoTechReplicationOps make_ops(const MoTechEntityClass *classes) {
    return (MoTechReplicationOps){.table = MOTECH_TABLE_HEADER(MoTechReplicationOps),
                                  .classes = classes,
                                  .class_count = 1,
                                  .gather = fake_gather,
                                  .read = fake_read,
                                  .priority = fake_priority,
                                  .log_apply = fake_apply,
                                  .baseline_save = fake_save,
                                  .baseline_load = fake_load};
}

/** Checks the refusals of the table itself. */
static void test_table(void) {
    MoTechEntityClass entry = {.fields = FIELDS, .field_count = 2, .state_bytes = 8};
    MoTechReplicationOps ops = make_ops(&entry);
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_OK);
    CHECK_EQ(motech_replication_ops_check(nullptr), MOTECH_ERR_INVALID);
    ops.table.abi_version = 0;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_VERSION);
    ops = make_ops(&entry);
    ops.table.struct_size = sizeof(MoTechTableHeader);
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    ops = make_ops(&entry);
    ops.baseline_load = nullptr;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    ops = make_ops(&entry);
    ops.class_count = 0;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    ops.class_count = MOTECH_ENTITY_CLASS_MAX + 1;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    ops = make_ops(nullptr);
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
}

/** Expects a refusal for a class whose second field is replaced. */
static void refuse_field(MoTechFieldDef bad) {
    MoTechFieldDef fields[2] = {FIELDS[0], bad};
    MoTechEntityClass entry = {.fields = fields, .field_count = 2, .state_bytes = 8};
    MoTechReplicationOps ops = make_ops(&entry);
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
}

/** Checks the refusals of the schema. */
static void test_schema(void) {
    refuse_field((MoTechFieldDef){.offset = 2, .kind = MOTECH_FIELD_UINT, .bits = 7});
    refuse_field((MoTechFieldDef){.offset = 8, .kind = MOTECH_FIELD_UINT, .bits = 7});
    refuse_field((MoTechFieldDef){.offset = 4, .kind = 0, .bits = 7});
    refuse_field((MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_UINT, .bits = 0});
    refuse_field((MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_UINT, .bits = 33});
    refuse_field((MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_FLOAT, .bits = 16});
    refuse_field((MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_UINT, .bits = 7, .max = 1});
    refuse_field((MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_RANGE, .bits = 8});
    refuse_field(
        (MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_RANGE, .bits = 8, .max = INFINITY});
    MoTechEntityClass odd = {.fields = FIELDS, .field_count = 2, .state_bytes = 10};
    MoTechReplicationOps ops = make_ops(&odd);
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
}

/** Checks the digest against the canonical bytes written out by hand. */
static void test_digest(void) {
    static const uint8_t form[] = {
        1, 0, 0, 0,                                      /* classes */
        2, 0, 8, 0,                                      /* fields, state bytes */
        0, 0, 1, 7,  0, 0, 0,    0,    0, 0, 0,    0,    /* UINT */
        4, 0, 4, 16, 0, 0, 0x80, 0xbf, 0, 0, 0x80, 0x3f, /* RANGE -1 to 1 */
    };
    MoTechEntityClass entry = {.fields = FIELDS, .field_count = 2, .state_bytes = 8};
    MoTechReplicationOps ops = make_ops(&entry);
    uint8_t digest[32];
    motech_replication_digest(&ops, digest);
    MoTechDigest expected;
    motech_pack_sha256(form, sizeof(form), &expected);
    CHECK(memcmp(digest, expected.bytes, sizeof(digest)) == 0);
    entry.field_count = 1;
    motech_replication_digest(&ops, digest);
    CHECK(memcmp(digest, expected.bytes, sizeof(digest)) != 0);
}

/** Checks each size at its limit, with the largest schema digested whole. */
static void test_limits(void) {
    static MoTechFieldDef fields[MOTECH_ENTITY_FIELD_MAX];
    static MoTechEntityClass classes[MOTECH_ENTITY_CLASS_MAX];
    for (uint32_t f = 0; f < MOTECH_ENTITY_FIELD_MAX; f++) {
        fields[f] = (MoTechFieldDef){.offset = MOTECH_ENTITY_STATE_MAX_BYTES - 4,
                                     .kind = MOTECH_FIELD_RANGE,
                                     .bits = 32,
                                     .min = -FLT_MAX,
                                     .max = FLT_MAX};
    }
    for (uint32_t c = 0; c < MOTECH_ENTITY_CLASS_MAX; c++) {
        classes[c] = (MoTechEntityClass){.fields = fields,
                                         .field_count = MOTECH_ENTITY_FIELD_MAX,
                                         .state_bytes = MOTECH_ENTITY_STATE_MAX_BYTES};
    }
    MoTechReplicationOps ops = make_ops(classes);
    ops.class_count = MOTECH_ENTITY_CLASS_MAX;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_OK);
    uint8_t digest[32];
    uint8_t again[32];
    motech_replication_digest(&ops, digest);
    motech_replication_digest(&ops, again);
    CHECK(memcmp(digest, again, sizeof(digest)) == 0);

    MoTechEntityClass *last = &classes[MOTECH_ENTITY_CLASS_MAX - 1];
    last->field_count = MOTECH_ENTITY_FIELD_MAX + 1;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    last->field_count = 0;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    last->field_count = 1;
    last->state_bytes = MOTECH_ENTITY_STATE_MAX_BYTES + 4;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    last->state_bytes = 0;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    last->state_bytes = MOTECH_ENTITY_STATE_MAX_BYTES;
    last->fields = nullptr;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    refuse_field((MoTechFieldDef){.offset = UINT16_MAX - 3, .kind = MOTECH_FIELD_UINT, .bits = 7});
    refuse_field(
        (MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_RANGE, .bits = 8, .min = NAN, .max = 1});
}

/** Zero and negative zero are the same bound, so they give the same digest. */
static void test_digest_signed_zero(void) {
    static const float bounds[][4] = {{0.0F, 1.0F, -0.0F, 1.0F}, {-1.0F, 0.0F, -1.0F, -0.0F}};
    for (size_t i = 0; i < sizeof(bounds) / sizeof(bounds[0]); i++) {
        uint8_t digest[2][32];
        for (size_t side = 0; side < 2; side++) {
            const MoTechFieldDef field = {.offset = 0,
                                          .kind = MOTECH_FIELD_RANGE,
                                          .bits = 8,
                                          .min = bounds[i][2 * side],
                                          .max = bounds[i][2 * side + 1]};
            MoTechEntityClass entry = {.fields = &field, .field_count = 1, .state_bytes = 4};
            MoTechReplicationOps ops = make_ops(&entry);
            CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_OK);
            motech_replication_digest(&ops, digest[side]);
        }
        CHECK(memcmp(digest[0], digest[1], sizeof(digest[0])) == 0);
    }
}

/** Refuses each missing callback, infinite range bounds and counts far past the limits. */
static void test_hostile(void) {
    MoTechEntityClass entry = {.fields = FIELDS, .field_count = 2, .state_bytes = 8};
    for (uint32_t slot = 0; slot < 6; slot++) {
        MoTechReplicationOps ops = make_ops(&entry);
        ops.gather = slot == 0 ? nullptr : ops.gather;
        ops.read = slot == 1 ? nullptr : ops.read;
        ops.priority = slot == 2 ? nullptr : ops.priority;
        ops.log_apply = slot == 3 ? nullptr : ops.log_apply;
        ops.baseline_save = slot == 4 ? nullptr : ops.baseline_save;
        ops.baseline_load = slot == 5 ? nullptr : ops.baseline_load;
        CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    }
    MoTechReplicationOps ops = make_ops(&entry);
    ops.class_count = UINT32_MAX;
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    entry.field_count = UINT16_MAX;
    ops = make_ops(&entry);
    CHECK_EQ(motech_replication_ops_check(&ops), MOTECH_ERR_CONTRACT);
    refuse_field((MoTechFieldDef){
        .offset = 4, .kind = MOTECH_FIELD_RANGE, .bits = 8, .min = -INFINITY, .max = 1});
    refuse_field((MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_RANGE, .bits = 8, .max = NAN});
    refuse_field(
        (MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_RANGE, .bits = 8, .min = 1, .max = 1});
    refuse_field((MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_UINT, .bits = 7, .min = NAN});
    refuse_field((MoTechFieldDef){.offset = 4, .kind = MOTECH_FIELD_TURN + 1, .bits = 7});
}

/** Runs the replication table tests. */
int main(void) {
    test_begin();
    test_table();
    test_schema();
    test_digest();
    test_digest_signed_zero();
    test_limits();
    test_hostile();
    return test_finish();
}
