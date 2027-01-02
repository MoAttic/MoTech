#include <string.h>

#include "check.h"
#include "motech/status.h"
#include "motech/utf8.h"

/* Judges a literal without its terminator. */
#define VALID(text) motech_utf8_valid(text, sizeof(text) - 1)

static void test_every_length_passes_at_its_ends(void) {
    CHECK(VALID("Name \x01\x7f"));
    CHECK(VALID("\xc2\x80\xdf\xbf"));
    CHECK(VALID("\xe0\xa0\x80\xed\x9f\xbf\xee\x80\x80\xef\xbf\xbf"));
    CHECK(VALID("\xf0\x90\x80\x80\xf4\x8f\xbf\xbf"));
    CHECK(motech_utf8_valid("", 0));
    CHECK(motech_utf8_valid(nullptr, 0));
}

static void test_bad_bytes_are_refused(void) {
    CHECK(!VALID("\x80"));
    CHECK(!VALID("\xc0\x80"));
    CHECK(!VALID("\xc1\xbf"));
    CHECK(!VALID("\xe0\x9f\xbf"));
    CHECK(!VALID("\xed\xa0\x80"));
    CHECK(!VALID("\xf0\x8f\xbf\xbf"));
    CHECK(!VALID("\xf4\x90\x80\x80"));
    CHECK(!VALID("\xf5\x80\x80\x80"));
    CHECK(!VALID("\xff"));
    CHECK(!VALID("a\0b"));
    CHECK(!motech_utf8_valid(nullptr, 1));
}

static void test_a_cut_or_broken_character_is_refused(void) {
    CHECK(!motech_utf8_valid("\xc3\xa9", 1));
    CHECK(!motech_utf8_valid("\xe2\x82\xac", 2));
    CHECK(!motech_utf8_valid("\xf0\x9f\x8e\xae", 3));
    CHECK(!VALID("\xc3 "));
    CHECK(!VALID("\xe2\x82 "));
    CHECK(!VALID("\xf0\x9f\x8e\xc0"));
}

static void test_a_view_passes_the_same_bytes_through(void) {
    static const char name[] = "Jos\xc3\xa9 \xf0\x9f\x8e\xae";
    MoTechUtf8 text = {};
    CHECK_EQ(motech_utf8_view(name, sizeof(name) - 1, &text), MOTECH_OK);
    CHECK(text.utf8_bytes == name);
    CHECK_EQ(text.utf8_size, sizeof(name) - 1);
}

static void test_a_refused_view_stays_as_it_was(void) {
    static const char name[] = "ok";
    MoTechUtf8 text = {};
    CHECK_EQ(motech_utf8_view(name, 2, &text), MOTECH_OK);
    CHECK_EQ(motech_utf8_view("\xc0\x80", 2, &text), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_utf8_view(nullptr, 0, &text), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_utf8_view(name, 2, nullptr), MOTECH_ERR_INVALID);
    CHECK(text.utf8_bytes == name);
    CHECK_EQ(text.utf8_size, 2);
}

static void test_a_copy_is_whole_or_nothing(void) {
    MoTechUtf8 text = {};
    CHECK_EQ(motech_utf8_view("a\xc3\xa9", 3, &text), MOTECH_OK);
    char out[4] = "zzz";
    CHECK_EQ(motech_utf8_copy(text, out, 3), MOTECH_ERR_FULL);
    CHECK_STR(out, "zzz");
    CHECK_EQ(motech_utf8_copy(text, out, sizeof(out)), MOTECH_OK);
    CHECK_STR(out, "a\xc3\xa9");
    CHECK_EQ(motech_utf8_copy(text, nullptr, sizeof(out)), MOTECH_ERR_INVALID);
    const MoTechUtf8 empty = {};
    CHECK_EQ(motech_utf8_copy(empty, out, 1), MOTECH_OK);
    CHECK_STR(out, "");
    CHECK_EQ(motech_utf8_copy(empty, out, 0), MOTECH_ERR_FULL);
}

static void test_code_points_read_in_turn(void) {
    static const char text[] = "a\xc3\xa9\xe4\xb8\xad\xf0\x9f\xa6\x96";
    static const uint32_t want[] = {'a', 0xE9, 0x4E2D, 0x1F996};
    size_t at = 0;
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        CHECK_EQ(motech_utf8_next(text, sizeof text - 1, &at), want[i]);
    }
    CHECK_EQ(at, sizeof text - 1);
}

static void test_a_broken_byte_is_one_step(void) {
    static const char text[] = "\xe2\x82\0A";
    size_t at = 0;
    for (size_t i = 1; i <= 3; i++) {
        CHECK_EQ(motech_utf8_next(text, sizeof text - 1, &at), MOTECH_UTF8_BROKEN);
        CHECK_EQ(at, i);
    }
    CHECK_EQ(motech_utf8_next(text, sizeof text - 1, &at), 'A');
}

int main(void) {
    test_begin();
    test_every_length_passes_at_its_ends();
    test_bad_bytes_are_refused();
    test_a_cut_or_broken_character_is_refused();
    test_a_view_passes_the_same_bytes_through();
    test_a_refused_view_stays_as_it_was();
    test_a_copy_is_whole_or_nothing();
    test_code_points_read_in_turn();
    test_a_broken_byte_is_one_step();
    return test_finish();
}
