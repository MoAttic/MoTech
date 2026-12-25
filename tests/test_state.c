#include "check.h"
#include "motech/state.h"

/* One part that holds a few bytes. */
typedef struct Box {
    uint8_t bytes[24];
    size_t size;
    int restores;
    int fail;
} Box;

static int box_save(void *self, void *bytes, size_t capacity, size_t *size) {
    const Box *box = self;
    if (box->fail != MOTECH_OK) {
        return box->fail;
    }
    if (capacity < box->size) {
        return MOTECH_ERR_FULL;
    }
    memcpy(bytes, box->bytes, box->size);
    *size = box->size;
    return MOTECH_OK;
}

static int box_restore(void *self, const void *bytes, size_t size) {
    Box *box = self;
    memcpy(box->bytes, bytes, size);
    box->size = size;
    box->restores++;
    return MOTECH_OK;
}

static int box_hash(void *self, uint64_t *out) {
    const Box *box = self;
    *out = motech_state_mix(MOTECH_STATE_HASH_START, box->bytes, box->size);
    return MOTECH_OK;
}

static MoTechStatePart part_of(const char *name, Box *box) {
    return (MoTechStatePart){.name = name,
                             .self = box,
                             .max_bytes = sizeof(box->bytes),
                             .save = box_save,
                             .restore = box_restore,
                             .hash = box_hash};
}

static void test_words(void) {
    uint8_t bytes[8];
    motech_state_put_u32(bytes, 0x01020304u);
    CHECK(bytes[0] == 4 && bytes[3] == 1);
    CHECK_EQ(motech_state_get_u32(bytes), 0x01020304u);
    motech_state_put_u64(bytes, 0x0102030405060708u);
    CHECK(bytes[0] == 8 && bytes[7] == 1);
    CHECK_EQ(motech_state_get_u64(bytes), 0x0102030405060708u);
    CHECK_EQ(motech_state_mix(5, bytes, 0), 5u);
    /* the published FNV-1a value of the letter a */
    CHECK_EQ(motech_state_mix(MOTECH_STATE_HASH_START, "a", 1), 0xaf63dc4c8601ec8cu);
}

static void test_check(void) {
    Box box = {0};
    MoTechStatePart parts[MOTECH_STATE_PARTS_MAX + 1];
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        parts[i] = part_of("same", &box);
    }
    MoTechStateSet set = {.parts = parts, .count = 1};
    CHECK_EQ(motech_state_check(&set), MOTECH_OK);
    CHECK_EQ(motech_state_check(nullptr), MOTECH_ERR_INVALID);
    set.count = 2; /* a name twice */
    CHECK_EQ(motech_state_check(&set), MOTECH_ERR_CONTRACT);
    set.count = MOTECH_STATE_PARTS_MAX + 1;
    CHECK_EQ(motech_state_check(&set), MOTECH_ERR_CONTRACT);
    set.count = 1;
    parts[0].hash = nullptr;
    CHECK_EQ(motech_state_check(&set), MOTECH_ERR_CONTRACT);
    parts[0] = part_of("a name that is far too long", &box);
    CHECK_EQ(motech_state_check(&set), MOTECH_ERR_CONTRACT);
    parts[0] = part_of("", &box);
    CHECK_EQ(motech_state_check(&set), MOTECH_ERR_CONTRACT);
    parts[0] = part_of("big", &box);
    parts[0].max_bytes = (size_t)MOTECH_STATE_PART_MAX_BYTES + 1;
    CHECK_EQ(motech_state_check(&set), MOTECH_ERR_CONTRACT);
    const MoTechStateSet empty = {0};
    CHECK_EQ(motech_state_check(&empty), MOTECH_OK);
}

static void test_round_trip(void) {
    Box one = {.bytes = {1, 2, 3}, .size = 3};
    Box two = {.bytes = {9}, .size = 1};
    const MoTechStatePart parts[] = {part_of("one", &one), part_of("two", &two)};
    const MoTechStateSet set = {.parts = parts, .count = 2};
    static uint8_t block[512];
    memset(block, 0xcc, sizeof(block)); /* what the save leaves unset would show */
    const size_t room = motech_state_bytes(&set);
    CHECK(room <= sizeof(block));
    size_t size = 0;
    CHECK_EQ(motech_state_save(&set, block, room, &size), MOTECH_OK);
    CHECK(size > 0 && size <= room);
    for (size_t i = 0; i < size; i++) {
        CHECK(block[i] != 0xcc);
    }
    MoTechStateHash before;
    MoTechStateHash after;
    CHECK_EQ(motech_state_hash(&set, &before), MOTECH_OK);
    CHECK_EQ(before.count, 2u);

    /* a change shows in its own part only, and a restore takes it back */
    two.bytes[0] = 8;
    CHECK_EQ(motech_state_hash(&set, &after), MOTECH_OK);
    CHECK(after.total != before.total);
    CHECK_EQ(motech_state_diverged(&before, &after), 1u);
    CHECK_EQ(motech_state_restore(&set, block, size), MOTECH_OK);
    CHECK_EQ(motech_state_hash(&set, &after), MOTECH_OK);
    CHECK_EQ(after.total, before.total);
    CHECK_EQ(motech_state_diverged(&before, &after), 2u);

    /* a block that does not fit restores no part at all */
    const int restores = one.restores;
    for (size_t cut = 0; cut < size; cut++) {
        CHECK_EQ(motech_state_restore(&set, block, cut), MOTECH_ERR_FORMAT);
    }
    const MoTechStatePart other[] = {part_of("one", &one), part_of("three", &two)};
    const MoTechStateSet renamed = {.parts = other, .count = 2};
    CHECK_EQ(motech_state_restore(&renamed, block, size), MOTECH_ERR_FORMAT);
    const MoTechStateSet fewer = {.parts = parts, .count = 1};
    CHECK_EQ(motech_state_restore(&fewer, block, size), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_state_restore(&set, nullptr, size), MOTECH_ERR_INVALID);
    CHECK_EQ(one.restores, restores);

    /* no room, and a part that refuses */
    for (size_t small = 0; small < size; small++) {
        size_t unused = 0;
        CHECK_EQ(motech_state_save(&set, block, small, &unused), MOTECH_ERR_FULL);
    }
    one.fail = MOTECH_ERR_IO;
    CHECK_EQ(motech_state_save(&set, block, room, &size), MOTECH_ERR_IO);
}

static int liar_save(void *, void *, size_t, size_t *size) {
    *size = 25; /* one more than the part declared */
    return MOTECH_OK;
}

/* A part that lies about its size and a set past the part limit stay in bounds. */
static void test_bounds(void) {
    Box box = {0};
    MoTechStatePart liar = part_of("liar", &box);
    liar.save = liar_save;
    MoTechStateSet set = {.parts = &liar, .count = 1};
    static uint8_t block[256];
    size_t size = 7;
    CHECK_EQ(motech_state_save(&set, block, sizeof(block), &size), MOTECH_ERR_CONTRACT);
    CHECK_EQ(size, 7u);

    MoTechStateHash hash = {.total = 5};
    static const uint32_t counts[] = {MOTECH_STATE_PARTS_MAX + 1, UINT32_MAX};
    for (size_t i = 0; i < 2; i++) {
        set.count = counts[i];
        CHECK_EQ(motech_state_hash(&set, &hash), MOTECH_ERR_CONTRACT);
        CHECK_EQ(motech_state_save(&set, block, sizeof(block), &size), MOTECH_ERR_CONTRACT);
        CHECK_EQ(motech_state_restore(&set, block, sizeof(block)), MOTECH_ERR_CONTRACT);
    }
    const MoTechStateSet none = {.count = 1};
    CHECK_EQ(motech_state_hash(&none, &hash), MOTECH_ERR_CONTRACT);
    CHECK_EQ(hash.total, 5u);

    const MoTechStateHash wild = {.count = UINT32_MAX};
    CHECK_EQ(motech_state_diverged(&wild, &wild), MOTECH_STATE_PARTS_MAX);
}

/* A part that a check would refuse never reaches a save, a restore or a hash. */
static void test_bad_parts(void) {
    Box box = {.size = 1};
    MoTechStatePart part = part_of("a name that is far too long for its row", &box);
    const MoTechStateSet set = {.parts = &part, .count = 1};
    static uint8_t block[256];
    MoTechStateHash hash = {.total = 5};
    size_t size = 7;
    CHECK_EQ(motech_state_save(&set, block, sizeof(block), &size), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_state_restore(&set, block, sizeof(block)), MOTECH_ERR_CONTRACT);
    part = part_of("one", &box);
    part.save = nullptr;
    CHECK_EQ(motech_state_save(&set, block, sizeof(block), &size), MOTECH_ERR_CONTRACT);
    part = part_of("one", &box);
    part.hash = nullptr;
    CHECK_EQ(motech_state_hash(&set, &hash), MOTECH_ERR_CONTRACT);
    CHECK_EQ(size, 7u);
    CHECK_EQ(hash.total, 5u);
    CHECK_EQ(box.restores, 0);
}

/* A damaged header or table row restores nothing. */
static void test_corruption(void) {
    Box box = {.bytes = {1, 2}, .size = 2};
    const MoTechStatePart part = part_of("one", &box);
    const MoTechStateSet set = {.parts = &part, .count = 1};
    static uint8_t block[256];
    size_t size = 0;
    CHECK_EQ(motech_state_save(&set, block, sizeof(block), &size), MOTECH_OK);
    /* magic, format, count, total, the name and the high byte of the part size */
    static const size_t places[] = {0, 4, 8, 16, 32, 32 + MOTECH_STATE_NAME_BYTES + 7};
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        block[places[i]] ^= 0xffu;
        CHECK_EQ(motech_state_restore(&set, block, size), MOTECH_ERR_FORMAT);
        block[places[i]] ^= 0xffu;
    }
    CHECK_EQ(box.restores, 0);
    CHECK_EQ(motech_state_restore(&set, block, size), MOTECH_OK);
}

static int refuse_restore(void *, const void *, size_t) {
    return MOTECH_ERR_IO;
}

static int refuse_hash(void *, uint64_t *) {
    return MOTECH_ERR_IO;
}

/* A part that refuses ends the call with its own status, and no later part is restored. */
static void test_refusing_parts(void) {
    Box one = {.bytes = {1}, .size = 1};
    Box two = {.bytes = {2}, .size = 1};
    MoTechStatePart parts[] = {part_of("one", &one), part_of("two", &two)};
    const MoTechStateSet set = {.parts = parts, .count = 2};
    static uint8_t block[256];
    size_t size = 0;
    CHECK_EQ(motech_state_save(&set, block, sizeof(block), &size), MOTECH_OK);
    parts[0].restore = refuse_restore;
    CHECK_EQ(motech_state_restore(&set, block, size), MOTECH_ERR_IO);
    CHECK_EQ(two.restores, 0);
    parts[1].hash = refuse_hash;
    MoTechStateHash hash = {.total = 5};
    CHECK_EQ(motech_state_hash(&set, &hash), MOTECH_ERR_IO);
    CHECK_EQ(hash.total, 5u);
    CHECK_EQ(motech_state_save(nullptr, block, sizeof(block), &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_state_save(&set, nullptr, sizeof(block), &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_state_save(&set, block, sizeof(block), nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_state_hash(&set, nullptr), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    test_refusing_parts();
    test_words();
    test_check();
    test_round_trip();
    test_bounds();
    test_bad_parts();
    test_corruption();
    return test_finish();
}
