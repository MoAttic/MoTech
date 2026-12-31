/* A title without characters. It links motech_pack alone and reads its lists of vehicles. */
#include "motech/pack_envelope.h"

#include <string.h>

#include "check.h"

#define ENVELOPE(content)                                                                          \
    "{\"schema\":\"motech.pack/1\",\"id\":\"fixture\",\"kind\":\"rompack\",\"title\":\"A Pack\","  \
    "\"content\":" content "}"

/* An id that starts with no letter or digit. */
#define BAD_ID                                                                                     \
    "{\"schema\":\"motech.pack/1\",\"id\":\"_a\",\"kind\":\"modpak\",\"title\":\"A\","             \
    "\"content\":{}}"

static const char *const OWN[] = {"vehicles", "tracks"};
static const MoTechPackLists NAMED = {OWN, 2};

/* What the last read said, emptied before each one. */
static MoTechPackFault told;

static int read_text(const char *text, const MoTechPackLists *lists, MoTechPackEnvelope *out) {
    told = (MoTechPackFault){0};
    return motech_pack_envelope_read(text, strlen(text), lists, out, &told);
}

static void test_reads_vehicle_pack(void) {
    static const char text[] = ENVELOPE("{\"vehicles\":[{\"id\":\"buggy\"}]}");
    MoTechPackEnvelope envelope = {0};
    CHECK_EQ(read_text(text, &NAMED, &envelope), MOTECH_OK);
    CHECK_STR(envelope.id, "fixture");
    CHECK_STR(envelope.title, "A Pack");
    CHECK(envelope.rompack);
    const uint32_t list = motech_json_member(&envelope.json, envelope.content, "vehicles");
    CHECK_EQ(motech_json_count(&envelope.json, list), 1u);
    const uint32_t item = motech_json_item(&envelope.json, list, 0);
    char id[MOTECH_PACK_ID_MAX];
    CHECK(motech_json_text(&envelope.json, motech_json_member(&envelope.json, item, "id"), id,
                           sizeof id));
    CHECK_STR(id, "buggy");
    motech_pack_envelope_close(&envelope);
    motech_pack_envelope_close(&envelope);
}

static void test_refuses_by_name(void) {
    static const char *const bad[] = {
        ENVELOPE("{\"characters\":[]}"), ENVELOPE("{\"tracks\":[],\"boats\":[]}"),
        ENVELOPE("{\"vehicles\":{}}"),   ENVELOPE("[]"),
        ENVELOPE("{},\"extra\":1"),      BAD_ID,
    };
    static const char *const why[] = {
        "characters is a list that the game did not name",
        "boats is a list that the game did not name",
        "vehicles is no list",
        "content is no object",
        "extra is not a member of the envelope",
        "a member of the envelope is missing or wrong",
    };
    static_assert(sizeof why == sizeof bad);
    MoTechPackEnvelope envelope = {0};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(read_text(bad[i], &NAMED, &envelope), MOTECH_ERR_FORMAT);
        CHECK_STR(told.text, why[i]);
        CHECK(envelope.held == nullptr);
    }
    CHECK_EQ(read_text("{\"schema\":\"motech.pack/2\"}", &NAMED, &envelope), MOTECH_ERR_VERSION);
}

static void test_refuses_arguments(void) {
    static const char *const twice[] = {"tracks", "tracks"};
    static const char *const missing[] = {nullptr};
    static const MoTechPackLists bad[] = {
        {twice, 2}, {missing, 1}, {nullptr, 1}, {OWN, MOTECH_PACK_LISTS_MAX + 1}};
    static const char text[] = ENVELOPE("{}");
    MoTechPackEnvelope envelope = {0};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(read_text(text, &bad[i], &envelope), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(read_text(text, nullptr, &envelope), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_envelope_read(nullptr, 0, &NAMED, &envelope, nullptr), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    test_reads_vehicle_pack();
    test_refuses_by_name();
    test_refuses_arguments();
    return test_finish();
}
