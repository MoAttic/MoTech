#include "motech/json.h"

#include "check.h"

enum { ROOM = 64 };

static MoTechJsonNode g_nodes[ROOM];

/* Reads a text into the shared nodes. */
static int read_text(const char *text, MoTechJson *out) {
    return motech_json_read(text, strlen(text), (MoTechJsonRoom){g_nodes, ROOM}, out);
}

static void test_values(void) {
    MoTechJson json;
    CHECK_EQ(
        read_text(" {\"a\": [1, -2.5e1, true], \"b\": {\"c\": \"text\"}, \"d\": null} ", &json),
        MOTECH_OK);
    CHECK(motech_json_is(&json, 0, MOTECH_JSON_OBJECT));
    CHECK_EQ(motech_json_count(&json, 0), 3u);
    const uint32_t list = motech_json_member(&json, 0, "a");
    CHECK_EQ(motech_json_count(&json, list), 3u);
    double number = 0.0;
    CHECK(motech_json_number(&json, motech_json_item(&json, list, 1), &number));
    CHECK(number == -25.0);
    bool truth = false;
    CHECK(motech_json_bool(&json, motech_json_item(&json, list, 2), &truth));
    CHECK(truth);
    char text[8];
    const uint32_t inner = motech_json_member(&json, 0, "b");
    CHECK(motech_json_text(&json, motech_json_member(&json, inner, "c"), text, sizeof text));
    CHECK_STR(text, "text");
    CHECK(motech_json_is(&json, motech_json_member(&json, 0, "d"), MOTECH_JSON_NULL));
}

static void test_missing(void) {
    MoTechJson json;
    CHECK_EQ(read_text("{\"a\": [1]}", &json), MOTECH_OK);
    const uint32_t list = motech_json_member(&json, 0, "a");
    CHECK_EQ(motech_json_member(&json, 0, "b"), MOTECH_JSON_NONE);
    CHECK_EQ(motech_json_member(&json, list, "a"), MOTECH_JSON_NONE);
    CHECK_EQ(motech_json_item(&json, list, 1), MOTECH_JSON_NONE);
    CHECK_EQ(motech_json_item(&json, 0, 0), MOTECH_JSON_NONE);
    CHECK_EQ(motech_json_count(&json, MOTECH_JSON_NONE), 0u);
    CHECK(!motech_json_is(&json, MOTECH_JSON_NONE, MOTECH_JSON_OBJECT));
    CHECK_EQ(motech_json_member(&json, MOTECH_JSON_NONE, "a"), MOTECH_JSON_NONE);
    double number = 7.0;
    bool truth = true;
    char text[4] = "abc";
    CHECK(!motech_json_number(&json, list, &number));
    CHECK(!motech_json_bool(&json, list, &truth));
    CHECK(!motech_json_text(&json, list, text, sizeof text));
    CHECK(number == 7.0);
    CHECK(truth);
    CHECK_STR(text, "");
}

static void test_refused_texts(void) {
    static const char *const bad[] = {
        "",
        "{",
        "[1,]",
        "{\"a\":1,}",
        "{\"a\" 1}",
        "[1 2]",
        "01",
        "1.",
        ".5",
        "+1",
        "1e",
        "1e999",
        "tru",
        "nul",
        "\"open",
        "\"\\x\"",
        "\"\\u12g4\"",
        "\"a\nb\"",
        "{} {}",
        "[1]x",
        "{a: 1}",
        "{\"a\":1,\"a\":2}",
        "{\"\\u0061\":1}",
        "NaN",
        "Infinity",
        "[",
        "\"\\",
        "-",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        MoTechJson json = {.count = 99};
        CHECK_EQ(read_text(bad[i], &json), MOTECH_ERR_FORMAT);
        CHECK_EQ(json.count, 99u);
    }
}

static void test_bounds(void) {
    MoTechJson json;
    char deep[2 * MOTECH_JSON_DEPTH_MAX + 3];
    for (uint32_t depth = MOTECH_JSON_DEPTH_MAX; depth <= MOTECH_JSON_DEPTH_MAX + 1; depth++) {
        memset(deep, '[', depth);
        memset(deep + depth, ']', depth);
        deep[2 * depth] = 0;
        const int wanted = depth > MOTECH_JSON_DEPTH_MAX ? MOTECH_ERR_FORMAT : MOTECH_OK;
        CHECK_EQ(read_text(deep, &json), wanted);
    }
    CHECK_EQ(motech_json_read("[1,2]", 5, (MoTechJsonRoom){g_nodes, 2}, &json), MOTECH_ERR_FULL);
    CHECK_EQ(motech_json_read("[1,2]", 5, (MoTechJsonRoom){g_nodes, 3}, &json), MOTECH_OK);
    /* A text that ends too soon is broken, however few nodes there are. */
    CHECK_EQ(motech_json_read("[", 1, (MoTechJsonRoom){g_nodes, 1}, &json), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_json_read("\"", 1, (MoTechJsonRoom){g_nodes, 0}, &json), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_json_read("", 0, (MoTechJsonRoom){g_nodes, 0}, &json), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_json_read(nullptr, 0, (MoTechJsonRoom){g_nodes, 3}, &json), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_json_read("1", 1, (MoTechJsonRoom){nullptr, 0}, &json), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_json_read("1", 1, (MoTechJsonRoom){g_nodes, 3}, nullptr), MOTECH_ERR_INVALID);
}

static void test_text_rules(void) {
    MoTechJson json;
    char text[4];
    CHECK_EQ(read_text("[\"abc\", \"abcd\", \"\", \"a\\nb\"]", &json), MOTECH_OK);
    CHECK(motech_json_text(&json, motech_json_item(&json, 0, 0), text, sizeof text));
    for (uint32_t i = 1; i < motech_json_count(&json, 0); i++) {
        CHECK(!motech_json_text(&json, motech_json_item(&json, 0, i), text, sizeof text));
        CHECK_STR(text, "");
    }
    CHECK(!motech_json_text(&json, motech_json_item(&json, 0, 0), text, 0));
}

/* A pack writes a letter outside of ASCII as an escape. */
static void test_escapes(void) {
    static const struct {
        const char *json, *text;
    } good[] = {
        {"\"Se\\u00f1or\"", "Se\xC3\xB1or"},
        {"\"\\u20AC\"", "\xE2\x82\xAC"},
        {"\"\\ud83d\\ude00!\"", "\xF0\x9F\x98\x80!"},
        {"\"\\\"Mac\\\" \\\\ \\/\"", "\"Mac\" \\ /"},
        {"\"\\u0041\"", "A"},
    };
    static const char *const bad[] = {
        "\"\\u0000\"",       "\"a\\u001f\"",       "\"\\t\"", "\"\\ude00\"", "\"\\ud83d\"",
        "\"\\ud83dabcdef\"", "\"\\ud83d\\u0041\"",
    };
    MoTechJson json;
    char text[16];
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        CHECK_EQ(read_text(good[i].json, &json), MOTECH_OK);
        CHECK(motech_json_text(&json, 0, text, sizeof text));
        CHECK_STR(text, good[i].text);
    }
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(read_text(bad[i], &json), MOTECH_OK);
        CHECK(!motech_json_text(&json, 0, text, sizeof text));
        CHECK_STR(text, "");
    }
    CHECK_EQ(read_text("\"\\u20ac\"", &json), MOTECH_OK);
    CHECK(!motech_json_text(&json, 0, text, 3));
    CHECK(motech_json_text(&json, 0, text, 4));
}

static void test_members(void) {
    static const char *const names[] = {"a", "b", "c"};
    static const MoTechJsonMembers members = {names, 3, 2};
    static const struct {
        const char *text;
        bool fits;
    } cases[] = {
        {"{\"b\":1,\"a\":2}", true},
        {"{\"a\":1,\"b\":2,\"c\":3}", true},
        {"{\"a\":1,\"c\":3}", false},
        {"{\"a\":1,\"b\":2,\"d\":3}", false},
        {"[1,2]", false},
        {"{}", false},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        MoTechJson json;
        CHECK_EQ(read_text(cases[i].text, &json), MOTECH_OK);
        CHECK_EQ(motech_json_has_only(&json, 0, &members), cases[i].fits);
    }
}

int main(void) {
    test_begin();
    test_values();
    test_missing();
    test_refused_texts();
    test_bounds();
    test_text_rules();
    test_escapes();
    test_members();
    return test_finish();
}
