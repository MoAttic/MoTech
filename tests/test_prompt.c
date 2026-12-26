#include "motech/prompt.h"

#include <limits.h>
#include <math.h>

#include "motech/seat.h"

#include "check.h"
#include "weird.h"

static MoTechPromptFamily detect(int type, unsigned vendor, unsigned product, bool east_a) {
    MoTechPromptFamily family = MOTECH_PROMPT_FAMILY_COUNT;
    CHECK_EQ(motech_prompt_detect(type, vendor, product, east_a, &family), MOTECH_OK);
    return family;
}

static void test_detect_types(void) {
    CHECK_EQ(detect(MOTECH_PAD_PS3, 0, 0, false), MOTECH_PROMPT_PLAYSTATION);
    CHECK_EQ(detect(MOTECH_PAD_PS4, 0, 0, false), MOTECH_PROMPT_PLAYSTATION);
    CHECK_EQ(detect(MOTECH_PAD_PS5, 0, 0, false), MOTECH_PROMPT_PLAYSTATION);
    CHECK_EQ(detect(MOTECH_PAD_XBOX360, 0, 0, false), MOTECH_PROMPT_XBOX);
    CHECK_EQ(detect(MOTECH_PAD_XBOXONE, 0, 0, false), MOTECH_PROMPT_XBOX);
    CHECK_EQ(detect(MOTECH_PAD_NINTENDO_PRO, 0, 0, false), MOTECH_PROMPT_NINTENDO);
    CHECK_EQ(detect(MOTECH_PAD_JOYCON_LEFT, 0, 0, false), MOTECH_PROMPT_NINTENDO);
    CHECK_EQ(detect(MOTECH_PAD_JOYCON_RIGHT, 0, 0, false), MOTECH_PROMPT_NINTENDO);
    CHECK_EQ(detect(MOTECH_PAD_JOYCON_PAIR, 0, 0, false), MOTECH_PROMPT_NINTENDO);
    /* a typed pad ignores the east label */
    CHECK_EQ(detect(MOTECH_PAD_PS5, 0, 0, true), MOTECH_PROMPT_PLAYSTATION);
    CHECK_EQ(detect(MOTECH_PAD_XBOXONE, 0, 0, true), MOTECH_PROMPT_XBOX);
}

static void test_detect_untyped(void) {
    CHECK_EQ(detect(MOTECH_PAD_STANDARD, 0, 0, false), MOTECH_PROMPT_XBOX);
    CHECK_EQ(detect(MOTECH_PAD_STANDARD, 0, 0, true), MOTECH_PROMPT_NINTENDO);
    CHECK_EQ(detect(MOTECH_PAD_UNKNOWN, 0, 0, true), MOTECH_PROMPT_NINTENDO);
    CHECK_EQ(detect(MOTECH_PAD_UNKNOWN, 0, 0, false), MOTECH_PROMPT_GENERIC);
}

static void test_detect_classic_table(void) {
    /* the classic table wins over the reported type */
    CHECK_EQ(detect(MOTECH_PAD_NINTENDO_PRO, 0x057e, 0x2019, false), MOTECH_PROMPT_CLASSIC);
    CHECK_EQ(detect(MOTECH_PAD_STANDARD, 0x057e, 0x2019, true), MOTECH_PROMPT_CLASSIC);
    /* the same vendor with another product is not on the table */
    CHECK_EQ(detect(MOTECH_PAD_NINTENDO_PRO, 0x057e, 0x2009, false), MOTECH_PROMPT_NINTENDO);
    CHECK_EQ(detect(MOTECH_PAD_STANDARD, 0x057e, 0x0000, false), MOTECH_PROMPT_XBOX);
    /* every product of the adapter vendor is classic */
    CHECK_EQ(detect(MOTECH_PAD_STANDARD, 0x289b, 0x0000, false), MOTECH_PROMPT_CLASSIC);
    CHECK_EQ(detect(MOTECH_PAD_UNKNOWN, 0x289b, 0xffff, false), MOTECH_PROMPT_CLASSIC);
    CHECK_EQ(detect(MOTECH_PAD_PS4, 0x289b, 0x0001, false), MOTECH_PROMPT_CLASSIC);
    /* another vendor with the adapter product is not */
    CHECK_EQ(detect(MOTECH_PAD_STANDARD, 0x1234, 0x2019, false), MOTECH_PROMPT_XBOX);
    /* a listed identity wins over a standard type and over the print of the east button */
    CHECK_EQ(detect(MOTECH_PAD_STANDARD, 0x057e, 0x2009, false), MOTECH_PROMPT_NINTENDO);
    CHECK_EQ(detect(MOTECH_PAD_STANDARD, 0x054c, 0x0ce6, true), MOTECH_PROMPT_PLAYSTATION);
}

static void test_detect_invalid(void) {
    MoTechPromptFamily family = MOTECH_PROMPT_CLASSIC;
    CHECK_EQ(motech_prompt_detect(-1, 0, 0, false, &family), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_prompt_detect(MOTECH_PAD_TYPE_COUNT, 0, 0, false, &family), MOTECH_ERR_INVALID);
    CHECK_EQ(family, MOTECH_PROMPT_CLASSIC);
    CHECK_EQ(motech_prompt_detect(MOTECH_PAD_PS4, 0, 0, false, nullptr), MOTECH_ERR_INVALID);
}

static void test_names(void) {
    CHECK_STR(motech_prompt_family_name(MOTECH_PROMPT_KEYBOARD), "keyboard");
    CHECK_STR(motech_prompt_family_name(MOTECH_PROMPT_XBOX), "xbox");
    CHECK_STR(motech_prompt_family_name(MOTECH_PROMPT_PLAYSTATION), "playstation");
    CHECK_STR(motech_prompt_family_name(MOTECH_PROMPT_NINTENDO), "nintendo");
    CHECK_STR(motech_prompt_family_name(MOTECH_PROMPT_CLASSIC), "classic");
    CHECK_STR(motech_prompt_family_name(MOTECH_PROMPT_GENERIC), "generic");
    CHECK(motech_prompt_family_name(MOTECH_PROMPT_FAMILY_COUNT) == nullptr);
}

static void test_labels(void) {
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_KEYBOARD, MOTECH_GLYPH_CONFIRM), "ENTER");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_KEYBOARD, MOTECH_GLYPH_RESPAWN), "SPACE");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_XBOX, MOTECH_GLYPH_OPTION), "Y");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_XBOX, MOTECH_GLYPH_START), "MENU");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_PLAYSTATION, MOTECH_GLYPH_CONFIRM), "CROSS");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_PLAYSTATION, MOTECH_GLYPH_BUMPER_L), "L1");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_NINTENDO, MOTECH_GLYPH_CONFIRM), "A");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_NINTENDO, MOTECH_GLYPH_BACK), "B");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_NINTENDO, MOTECH_GLYPH_START), "+");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_CLASSIC, MOTECH_GLYPH_OPTION), "C-UP");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_CLASSIC, MOTECH_GLYPH_ACTION), "Z");
    CHECK_STR(motech_prompt_label(MOTECH_PROMPT_GENERIC, MOTECH_GLYPH_START), "BTN 8");
    CHECK(motech_prompt_label(MOTECH_PROMPT_FAMILY_COUNT, MOTECH_GLYPH_CONFIRM) == nullptr);
    CHECK(motech_prompt_label(MOTECH_PROMPT_XBOX, MOTECH_GLYPH_COUNT) == nullptr);
    CHECK(motech_prompt_cap(MOTECH_PROMPT_FAMILY_COUNT, MOTECH_GLYPH_CONFIRM) == nullptr);
    CHECK(motech_prompt_cap(MOTECH_PROMPT_XBOX, MOTECH_GLYPH_COUNT) == nullptr);
}

/* Two glyphs of a family show the same label exactly when they draw the same cap. */
static void test_label_cap_agree(void) {
    for (int f = 0; f < (int)MOTECH_PROMPT_FAMILY_COUNT; ++f) {
        auto family = (MoTechPromptFamily)f;
        for (int a = 0; a < (int)MOTECH_GLYPH_COUNT; ++a) {
            const char *label_a = motech_prompt_label(family, (MoTechPromptGlyph)a);
            const char *cap_a = motech_prompt_cap(family, (MoTechPromptGlyph)a);
            CHECK(label_a != nullptr && cap_a != nullptr);
            if (!label_a || !cap_a) {
                continue;
            }
            for (int b = 0; b < (int)MOTECH_GLYPH_COUNT; ++b) {
                const char *label_b = motech_prompt_label(family, (MoTechPromptGlyph)b);
                const char *cap_b = motech_prompt_cap(family, (MoTechPromptGlyph)b);
                CHECK_EQ(test_same_text(label_a, label_b), test_same_text(cap_a, cap_b));
            }
        }
    }
}

/* The cap a glyph draws is the cap of a physical button of the same family, with the same label. */
static void test_glyph_matches_physical(void) {
    for (int f = 0; f < (int)MOTECH_PROMPT_FAMILY_COUNT; ++f) {
        auto family = (MoTechPromptFamily)f;
        if (family == MOTECH_PROMPT_KEYBOARD) {
            continue;
        }
        for (int g = 0; g < (int)MOTECH_GLYPH_COUNT; ++g) {
            const char *cap = motech_prompt_cap(family, (MoTechPromptGlyph)g);
            const char *label = motech_prompt_label(family, (MoTechPromptGlyph)g);
            bool found = false;
            for (int b = 0; b < MOTECH_PROMPT_GENERIC_BUTTONS; ++b) {
                const char *phys = motech_prompt_physical(family, b);
                if (test_same_text(phys, cap)) {
                    found = true;
                    CHECK_STR(motech_prompt_physical_label(family, b), label);
                }
            }
            CHECK(found);
        }
    }
}

static void test_physical_pads(void) {
    CHECK_STR(motech_prompt_physical(MOTECH_PROMPT_XBOX, 0), "xbox.a");
    CHECK_STR(motech_prompt_physical(MOTECH_PROMPT_XBOX, 6), "xbox.menu");
    CHECK_STR(motech_prompt_physical(MOTECH_PROMPT_PLAYSTATION, 0), "playstation.cross");
    CHECK_STR(motech_prompt_physical(MOTECH_PROMPT_PLAYSTATION, 3), "playstation.triangle");
    /* the south button of a Nintendo pad is B and its east button is A */
    CHECK_STR(motech_prompt_physical(MOTECH_PROMPT_NINTENDO, 0), "nintendo.b");
    CHECK_STR(motech_prompt_physical(MOTECH_PROMPT_NINTENDO, 1), "nintendo.a");
    CHECK_STR(motech_prompt_physical(MOTECH_PROMPT_NINTENDO, 14), "nintendo.right");
    CHECK_STR(motech_prompt_physical(MOTECH_PROMPT_CLASSIC, 4), "classic.z");
    CHECK_STR(motech_prompt_physical(MOTECH_PROMPT_CLASSIC, 6), "classic.start");
    CHECK_STR(motech_prompt_physical_label(MOTECH_PROMPT_CLASSIC, 3), "C-UP");
    /* the classic pad has no guide or stick buttons */
    CHECK(motech_prompt_physical(MOTECH_PROMPT_CLASSIC, 5) == nullptr);
    CHECK(motech_prompt_physical(MOTECH_PROMPT_CLASSIC, 7) == nullptr);
    CHECK(motech_prompt_physical_label(MOTECH_PROMPT_CLASSIC, 8) == nullptr);
    /* range limits */
    CHECK(motech_prompt_physical(MOTECH_PROMPT_XBOX, -1) == nullptr);
    CHECK(motech_prompt_physical(MOTECH_PROMPT_XBOX, MOTECH_PROMPT_PAD_BUTTONS) == nullptr);
    CHECK(motech_prompt_physical(MOTECH_PROMPT_FAMILY_COUNT, 0) == nullptr);
    /* a keyboard has no physical buttons */
    CHECK(motech_prompt_physical(MOTECH_PROMPT_KEYBOARD, 0) == nullptr);
    CHECK(motech_prompt_physical_label(MOTECH_PROMPT_KEYBOARD, 0) == nullptr);
    /* every console button that exists has a cap and the cap names are all different */
    for (int f = (int)MOTECH_PROMPT_XBOX; f <= (int)MOTECH_PROMPT_NINTENDO; ++f) {
        for (int a = 0; a < MOTECH_PROMPT_PAD_BUTTONS; ++a) {
            CHECK(motech_prompt_physical((MoTechPromptFamily)f, a) != nullptr);
            for (int b = a + 1; b < MOTECH_PROMPT_PAD_BUTTONS; ++b) {
                CHECK(!test_same_text(motech_prompt_physical((MoTechPromptFamily)f, a),
                                      motech_prompt_physical((MoTechPromptFamily)f, b)));
            }
        }
    }
}

static void test_generic_numbering(void) {
    for (int b = 0; b < MOTECH_PROMPT_GENERIC_BUTTONS; ++b) {
        char want_label[16] = "BTN ";
        char want_cap[24] = "generic.";
        char digits[4] = {0};
        int n = b + 1;
        if (n >= 10) {
            digits[0] = (char)('0' + n / 10);
            digits[1] = (char)('0' + n % 10);
        } else {
            digits[0] = (char)('0' + n);
        }
        test_append(want_label, sizeof want_label, digits);
        test_append(want_cap, sizeof want_cap, digits);
        CHECK_STR(motech_prompt_physical_label(MOTECH_PROMPT_GENERIC, b), want_label);
        CHECK_STR(motech_prompt_physical(MOTECH_PROMPT_GENERIC, b), want_cap);
    }
    CHECK_STR(motech_prompt_physical_label(MOTECH_PROMPT_GENERIC, 0), "BTN 1");
    CHECK_STR(motech_prompt_physical_label(MOTECH_PROMPT_GENERIC, 15), "BTN 16");
    CHECK(motech_prompt_physical(MOTECH_PROMPT_GENERIC, -1) == nullptr);
    CHECK(motech_prompt_physical(MOTECH_PROMPT_GENERIC, MOTECH_PROMPT_GENERIC_BUTTONS) == nullptr);
    CHECK(motech_prompt_physical_label(MOTECH_PROMPT_GENERIC, 99) == nullptr);
}

static void test_extremes(void) {
    MoTechPromptFamily family = MOTECH_PROMPT_CLASSIC;
    CHECK_EQ(motech_prompt_detect(INT_MIN, 0, 0, false, &family), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_prompt_detect(INT_MAX, 0, 0, true, &family), MOTECH_ERR_INVALID);
    CHECK_EQ(family, MOTECH_PROMPT_CLASSIC);
    CHECK_EQ(detect(MOTECH_PAD_UNKNOWN, UINT_MAX, UINT_MAX, false), MOTECH_PROMPT_GENERIC);
    /* an id that only matches the table in its low 16 bits is another pad */
    CHECK_EQ(detect(MOTECH_PAD_STANDARD, 0x1057e, 0x2019, false), MOTECH_PROMPT_XBOX);
    CHECK_EQ(detect(MOTECH_PAD_STANDARD, 0x057e, 0x12019, false), MOTECH_PROMPT_XBOX);

    /* forged enum values below the first enumerator */
    MoTechPromptFamily low_family = MOTECH_PROMPT_KEYBOARD;
    MoTechPromptGlyph low_glyph = MOTECH_GLYPH_CONFIRM;
    int minus_one = -1;
    memcpy(&low_family, &minus_one, sizeof low_family);
    memcpy(&low_glyph, &minus_one, sizeof low_glyph);
    CHECK(motech_prompt_family_name(low_family) == nullptr);
    CHECK(motech_prompt_label(low_family, MOTECH_GLYPH_CONFIRM) == nullptr);
    CHECK(motech_prompt_cap(MOTECH_PROMPT_XBOX, low_glyph) == nullptr);
    CHECK(motech_prompt_physical(low_family, 0) == nullptr);
    for (int f = 0; f < (int)MOTECH_PROMPT_FAMILY_COUNT; ++f) {
        CHECK(motech_prompt_physical((MoTechPromptFamily)f, INT_MIN) == nullptr);
        CHECK(motech_prompt_physical((MoTechPromptFamily)f, INT_MAX) == nullptr);
        CHECK(motech_prompt_physical_label((MoTechPromptFamily)f, INT_MAX) == nullptr);
    }
}

/* Forged values past the last enumerator find no row in any table. */
static void test_forged_high(void) {
    MoTechPromptFamily family = MOTECH_PROMPT_KEYBOARD;
    MoTechPromptGlyph glyph = MOTECH_GLYPH_CONFIRM;
    int high = INT_MAX;
    memcpy(&family, &high, sizeof family);
    memcpy(&glyph, &high, sizeof glyph);
    CHECK(motech_prompt_family_name(family) == nullptr);
    CHECK(motech_prompt_cap(family, MOTECH_GLYPH_CONFIRM) == nullptr);
    CHECK(motech_prompt_physical_label(family, 0) == nullptr);
    for (int f = 0; f < (int)MOTECH_PROMPT_FAMILY_COUNT; ++f) {
        CHECK(motech_prompt_label((MoTechPromptFamily)f, glyph) == nullptr);
        CHECK(motech_prompt_cap((MoTechPromptFamily)f, MOTECH_GLYPH_COUNT) == nullptr);
    }
}

/* Prompts take no size and no rate. Polling for one second at any rate returns the same strings. */
static void test_rates(void) {
    static const int RATES[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH};
    const char *first = motech_prompt_label(MOTECH_PROMPT_PLAYSTATION, MOTECH_GLYPH_CONFIRM);
    for (size_t r = 0; r < sizeof RATES / sizeof RATES[0]; r++) {
        for (int i = 0; i < RATES[r]; i++) {
            CHECK_EQ(detect(MOTECH_PAD_PS5, 0, 0, false), MOTECH_PROMPT_PLAYSTATION);
            CHECK(motech_prompt_label(MOTECH_PROMPT_PLAYSTATION, MOTECH_GLYPH_CONFIRM) == first);
        }
    }
}

/* Covers src/seat/seat.c. A travel exactly one tenth of full travel below the threshold has not
 * fallen below it, so a held trigger stays down there. */
static void test_trigger_release_edge(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    for (int pct = 11; pct <= MOTECH_SEAT_MAX_TRIGGER; pct++) {
        t.trigger_threshold = pct;
        const float edge = (float)(pct - 10) / 100.0f;
        CHECK(motech_seat_trigger_down(&t, edge, true));
        CHECK(!motech_seat_trigger_down(&t, nextafterf(edge, 0.0f), true));
        CHECK(!motech_seat_trigger_down(&t, edge, false));
    }
}

int main(void) {
    test_begin();
    test_extremes();
    test_forged_high();
    test_rates();
    test_detect_types();
    test_detect_untyped();
    test_detect_classic_table();
    test_detect_invalid();
    test_names();
    test_labels();
    test_label_cap_agree();
    test_glyph_matches_physical();
    test_physical_pads();
    test_generic_numbering();
    test_trigger_release_edge();
    return test_finish();
}
