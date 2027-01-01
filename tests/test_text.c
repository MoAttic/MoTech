#include "check.h"
#include "motech/status.h"
#include "motech/text.h"

static void test_format_keeps_whole_values_only(void) {
    char text[8];
    CHECK_EQ(motech_text_format(text, sizeof(text), "%s", "1234567"), MOTECH_OK);
    CHECK_STR(text, "1234567");
    CHECK_EQ(motech_text_format(text, sizeof(text), "%s", "12345678"), MOTECH_ERR_FULL);
    CHECK_STR(text, "1234567");
    CHECK_EQ(motech_text_format(nullptr, sizeof(text), "x"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_text_format(text, 0, "x"), MOTECH_ERR_INVALID);
}

static void test_message_marks_its_cut(void) {
    char text[8];
    motech_text_message(text, sizeof(text), "%d", 1234567);
    CHECK_STR(text, "1234567");
    motech_text_message(text, sizeof(text), "%d", 12345678);
    CHECK_STR(text, "1234...");
    char tiny[3];
    motech_text_message(tiny, sizeof(tiny), "%s", "long");
    CHECK_STR(tiny, "lo");
    motech_text_message(text, 0, "x");
    CHECK_STR(text, "1234...");
}

static void a_string_ends_within_its_cap(void) {
    const char exact[6] = "1.1.0";
    CHECK(motech_text_ends(exact, 32));
    CHECK(motech_text_ends(exact, sizeof exact));
    CHECK(!motech_text_ends(exact, sizeof exact - 1));
    CHECK(!motech_text_ends(exact, 0));
    CHECK(!motech_text_ends(nullptr, 32));
}

int main(void) {
    test_begin();
    a_string_ends_within_its_cap();
    test_format_keeps_whole_values_only();
    test_message_marks_its_cut();
    return test_finish();
}
