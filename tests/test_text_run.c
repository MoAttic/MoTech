#include <stdint.h>
#include <string.h>

#include "check.h"
#include "motech/status.h"
#include "motech/text_run.h"

static MoTechTextCache cache;

/* What a make did. It stops at the letter stop_at, SIZE_MAX for none. */
typedef struct Maker {
    int calls;
    size_t stop_at;
} Maker;

/* An item of the test: a letter and its place. */
typedef struct Item {
    uint32_t place;
    char letter;
} Item;

static int make(void *context, MoTechTextRun *run, const MoTechTextKey *key) {
    Maker *maker = context;
    maker->calls++;
    for (size_t i = 0; i < key->size; i++) {
        if (i == maker->stop_at) {
            return MOTECH_ERR_NOT_FOUND;
        }
        const Item item = {(uint32_t)i, key->text[i]};
        if (motech_text_run_push(run, &item, sizeof item) != MOTECH_OK) {
            return MOTECH_ERR_NOMEM;
        }
    }
    return MOTECH_OK;
}

static const MoTechTextRun *read_bytes(uint64_t tag, const char *text, size_t size, Maker *maker) {
    return motech_text_cache_read(&cache, &(MoTechTextKey){.tag = tag, .text = text, .size = size},
                                  make, maker);
}

/* Reads a whole text and checks each of its items. */
static void check_read(uint64_t tag, const char *text, Maker *maker) {
    const MoTechTextRun *run = read_bytes(tag, text, strlen(text), maker);
    const Item *items = run->items;
    CHECK_EQ(run->status, MOTECH_OK);
    CHECK_EQ(run->count, strlen(text));
    bool same = true;
    for (size_t i = 0; i < run->count; i++) {
        same = same && items[i].place == i && items[i].letter == text[i];
    }
    CHECK(same);
}

/* Writes a text that ends in a number of six digits. */
static void number_text(char text[9], uint32_t number) {
    memcpy(text, "N       ", 9);
    for (size_t i = 7; i > 1; i--) {
        text[i] = (char)('0' + number % 10);
        number /= 10;
    }
}

static void test_a_text_is_made_once(void) {
    Maker maker = {.stop_at = SIZE_MAX};
    char text[] = "ROUND 1 OF 3";
    for (int i = 0; i < 100; i++) {
        check_read(7, text, &maker);
    }
    CHECK_EQ(maker.calls, 1);
    CHECK_EQ(cache.made, 1);
    CHECK_EQ(cache.reads, 100);
    /* The same buffer with another text, and back. */
    text[6] = '2';
    check_read(7, text, &maker);
    CHECK_EQ(maker.calls, 2);
    text[6] = '1';
    check_read(7, text, &maker);
    CHECK_EQ(maker.calls, 2);
}

static void test_a_tag_counts_with_all_its_bits(void) {
    Maker maker = {.stop_at = SIZE_MAX};
    check_read(1, "SCORE", &maker);
    check_read(2, "SCORE", &maker);
    check_read(UINT64_C(1) << 32 | 1, "SCORE", &maker);
    CHECK_EQ(maker.calls, 3);
}

static void test_lengths_are_told_apart(void) {
    Maker maker = {.stop_at = SIZE_MAX};
    static const char letters[] = "xxxxxxxxxxxxxxxxxxxx";
    for (int round = 0; round < 2; round++) {
        CHECK_EQ(read_bytes(3, nullptr, 0, &maker)->count, 0);
        for (size_t size = 1; size < sizeof letters; size++) {
            CHECK_EQ(read_bytes(3, letters, size, &maker)->count, size);
        }
    }
    CHECK_EQ(maker.calls, (int)sizeof letters);
}

static void test_a_failure_is_made_again(void) {
    Maker maker = {.stop_at = 3};
    for (int i = 1; i <= 3; i++) {
        const MoTechTextRun *run = read_bytes(4, "ABCDEF", 6, &maker);
        CHECK_EQ(run->status, MOTECH_ERR_NOT_FOUND);
        CHECK_EQ(run->count, 3);
        CHECK_EQ(maker.calls, i);
    }
    maker.stop_at = SIZE_MAX;
    check_read(4, "ABCDEF", &maker);
    check_read(4, "ABCDEF", &maker);
    CHECK_EQ(maker.calls, 4);
}

static void test_the_table_grows_with_the_texts(void) {
    constexpr uint32_t TEXTS = 20000;
    Maker maker = {.stop_at = SIZE_MAX};
    motech_text_cache_clear(&cache);
    char text[9];
    for (uint32_t i = 0; i < TEXTS; i++) {
        number_text(text, i);
        check_read(5, text, &maker);
    }
    /* The whole test takes a part of a second, so at most one of them passes and none is unread. */
    CHECK_EQ(cache.held, TEXTS);
    CHECK(cache.bucket_count >= cache.held);
    size_t longest = 0;
    for (size_t i = 0; i < cache.bucket_count; i++) {
        size_t length = 0;
        for (const MoTechTextRun *run = cache.buckets[i]; run; run = run->chained) {
            length++;
        }
        longest = length > longest ? length : longest;
    }
    CHECK(longest < 16);
}

static void test_an_unread_text_is_forgotten(void) {
    Maker maker = {.stop_at = SIZE_MAX};
    Maker kept = {.stop_at = SIZE_MAX};
    motech_text_cache_clear(&cache);
    char text[9];
    for (uint32_t i = 0; i < 1000; i++) {
        /* A second passes before each new text. */
        cache.clock = -1;
        number_text(text, i);
        check_read(6, text, &maker);
        check_read(6, "READ IN EACH FRAME", &kept);
        CHECK(cache.held <= 3);
    }
    CHECK_EQ(maker.calls, 1000);
    CHECK_EQ(kept.calls, 1);
}

static void test_a_cleared_cache_works_on(void) {
    Maker maker = {.stop_at = SIZE_MAX};
    check_read(8, "PAUSED", &maker);
    motech_text_cache_clear(&cache);
    CHECK_EQ(cache.reads, 0);
    CHECK_EQ(cache.held, 0);
    check_read(8, "PAUSED", &maker);
    CHECK_EQ(maker.calls, 2);
    motech_text_cache_clear(&cache);
}

int main(void) {
    test_begin();
    test_a_text_is_made_once();
    test_a_tag_counts_with_all_its_bits();
    test_lengths_are_told_apart();
    test_a_failure_is_made_again();
    test_the_table_grows_with_the_texts();
    test_an_unread_text_is_forgotten();
    test_a_cleared_cache_works_on();
    return test_finish();
}
