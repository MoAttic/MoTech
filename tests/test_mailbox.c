#include "check.h"
#include "motech/mailbox.h"

/* The sizes a mailbox takes and refuses. test_look_mailbox shares one between threads. */

typedef struct Value {
    uint64_t a;
    uint64_t b;
} Value;

static void test_whole_values(void) {
    const Value first = {1, 2};
    MoTechMailbox *box = motech_mailbox_create(&first, sizeof first);
    CHECK(box != nullptr);
    Value got = {0};
    CHECK_EQ(motech_mailbox_read(box, &got, sizeof got), MOTECH_OK);
    CHECK(got.a == 1 && got.b == 2);
    for (uint64_t i = 0; i < 10; i++) {
        const Value next = {i, i + 1};
        CHECK_EQ(motech_mailbox_publish(box, &next, sizeof next), MOTECH_OK);
        CHECK_EQ(motech_mailbox_read(box, &got, sizeof got), MOTECH_OK);
        CHECK(got.a == i && got.b == i + 1);
    }
    CHECK_EQ(motech_mailbox_publish(box, &first, sizeof(uint64_t)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_mailbox_publish(box, nullptr, sizeof first), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_mailbox_publish(nullptr, &first, sizeof first), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_mailbox_read(box, &got, sizeof(uint64_t)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_mailbox_read(box, nullptr, sizeof got), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_mailbox_read(nullptr, &got, sizeof got), MOTECH_ERR_INVALID);
    motech_mailbox_destroy(box);
}

static void test_refused_sizes(void) {
    static const uint8_t bytes[MOTECH_MAILBOX_MAX_BYTES + sizeof(uint64_t)];
    CHECK(motech_mailbox_create(nullptr, sizeof(uint64_t)) == nullptr);
    CHECK(motech_mailbox_create(bytes, 0) == nullptr);
    CHECK(motech_mailbox_create(bytes, sizeof(uint32_t)) == nullptr);
    CHECK(motech_mailbox_create(bytes, sizeof bytes) == nullptr);
    MoTechMailbox *largest = motech_mailbox_create(bytes, MOTECH_MAILBOX_MAX_BYTES);
    CHECK(largest != nullptr);
    motech_mailbox_destroy(largest);
    motech_mailbox_destroy(nullptr);
}

int main(void) {
    test_begin();
    test_whole_values();
    test_refused_sizes();
    return test_finish();
}
