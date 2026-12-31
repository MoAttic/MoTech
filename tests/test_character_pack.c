#include "motech/character_pack.h"

#include "check.h"

/* A made up pack. ENTRY has what every character needs, and MORE adds the rest of its members. */
#define ENTRY(id, order, more)                                                                     \
    "{\"id\":\"" id "\",\"title\":\"A Scout\",\"order\":" order                                    \
    ",\"model\":\"models/fixture/a.glb\",\"moves\":[\"run\",\"move-0012\"]" more "}"
#define HEAD(kind)                                                                                 \
    "{\"schema\":\"motech.pack/1\",\"id\":\"fixture\",\"kind\":\"" kind "\",\"title\":\"A Pack\""
#define ENVELOPE(content) HEAD("modpak") ",\"content\":" content "}"
/* MORE adds the lists of a game after the characters. */
#define PACK(kind, characters, more)                                                               \
    HEAD(kind) ",\"content\":{\"characters\":[" characters "]" more "}}"

/* What the last read said of the envelope, emptied before each one. */
static MoTechPackFault told;

/* The lists of a game without people who fight. */
static const char *const OWN[] = {"vehicles", "tracks"};
static const MoTechPackLists NONE = {nullptr, 0};
static const MoTechPackLists NAMED = {OWN, 2};

static int read_lists(const char *text, const MoTechPackLists *lists, MoTechCharacterPack *out) {
    told = (MoTechPackFault){0};
    return motech_character_pack_read(text, strlen(text), lists, out, &told);
}

static int read_text(const char *text, MoTechCharacterPack *out) {
    return read_lists(text, &NONE, out);
}

static void test_reads_pack(void) {
    static const char text[] = PACK(
        "rompack",
        ENTRY("scout", "2", "") "," ENTRY("medic", "1",
                                          ",\"boss\":true,\"portrait\":\"images/fixture/m.png\","
                                          "\"preview\":{\"yaw\":-10,\"zoom\":1.5},"
                                          "\"preview_model\":\"models/fixture/m_high.glb\","
                                          "\"preview_clips\":\"data/fixture/medic/show.json\""),
        "");
    MoTechCharacterPack pack = {0};
    CHECK_EQ(read_text(text, &pack), MOTECH_OK);
    CHECK_STR(pack.id, "fixture");
    CHECK_STR(pack.title, "A Pack");
    CHECK(pack.rompack);
    CHECK_EQ(pack.character_count, 2u);
    if (pack.character_count == 2) {
        const MoTechPackCharacter *scout = &pack.characters[0];
        const MoTechPackCharacter *medic = &pack.characters[1];
        CHECK(!scout->hidden && !scout->boss);
        CHECK_STR(scout->title, "A Scout");
        CHECK_STR(scout->model, "models/fixture/a.glb");
        CHECK_STR(scout->portrait, "");
        CHECK_STR(scout->preview_model, "");
        CHECK_STR(scout->preview_clips, "");
        CHECK(scout->preview.zoom == 1.0f);
        CHECK(!medic->hidden && medic->boss);
        CHECK_STR(medic->portrait, "images/fixture/m.png");
        CHECK(medic->preview.yaw == -10.0f && medic->preview.zoom == 1.5f);
        CHECK_EQ(medic->order, 1u);
        CHECK_STR(medic->model, "models/fixture/a.glb");
        CHECK_STR(medic->preview_model, "models/fixture/m_high.glb");
        CHECK_STR(medic->preview_clips, "data/fixture/medic/show.json");
    }
    char path[64];
    CHECK_EQ(motech_character_pack_file(&pack, 1, "rig.json", path, sizeof path), MOTECH_OK);
    CHECK_STR(path, "data/fixture/medic/rig.json");
    CHECK_EQ(motech_character_pack_file(&pack, 1, "rig.json", path, 27), MOTECH_ERR_FULL);
    CHECK_STR(path, "");
    CHECK_EQ(motech_character_pack_file(&pack, 1, "rig.json", path, 28), MOTECH_OK);
    CHECK_EQ(motech_character_pack_file(&pack, 2, "rig.json", path, sizeof path),
             MOTECH_ERR_INVALID);
    motech_character_pack_free(&pack);
    motech_character_pack_free(&pack);
}

static void test_empty_modpak(void) {
    MoTechCharacterPack pack = {0};
    CHECK_EQ(read_text(PACK("modpak", "", ""), &pack), MOTECH_OK);
    CHECK(!pack.rompack);
    CHECK_EQ(pack.character_count, 0u);
    motech_character_pack_free(&pack);
}

/* A pack of a racer has no characters, only the lists that its game names. */
static void test_own_lists(void) {
    static const char full[] = ENVELOPE("{\"vehicles\":[{\"id\":\"buggy\"}],\"tracks\":[]}");
    static const char *const texts[] = {full, ENVELOPE("{\"tracks\":[]}"), ENVELOPE("{}")};
    MoTechCharacterPack pack = {0};
    for (size_t i = 0; i < sizeof texts / sizeof texts[0]; i++) {
        CHECK_EQ(read_lists(texts[i], &NAMED, &pack), MOTECH_OK);
        CHECK_EQ(pack.character_count, 0u);
        motech_character_pack_free(&pack);
    }
    CHECK_EQ(read_lists(full, &NONE, &pack), MOTECH_ERR_FORMAT);
    CHECK_STR(told.text, "vehicles is a list that the game did not name");
    CHECK(pack.characters == nullptr);
}

/* Names that break the rule of the lists are refused before the pack is read. */
static void test_refuses_lists(void) {
    static const char *const twice[] = {"tracks", "tracks"};
    static const char *const engine[] = {"characters"};
    static const char *const missing[] = {nullptr};
    static const MoTechPackLists bad[] = {
        {twice, 2}, {engine, 1}, {missing, 1}, {nullptr, 1}, {OWN, MOTECH_PACK_LISTS_MAX + 1},
    };
    static const char text[] = PACK("modpak", "", "");
    MoTechCharacterPack pack = {0};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(read_lists(text, &bad[i], &pack), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(read_lists(text, nullptr, &pack), MOTECH_ERR_INVALID);
}

/* A character with these moves. */
#define MOVES(moves)                                                                               \
    "{\"id\":\"b\",\"title\":\"B\",\"order\":2,\"model\":\"models/fixture/a.glb\","                \
    "\"moves\":" moves "}"

/* A pack whose second character has these members more. */
#define SECOND(more) PACK("modpak", ENTRY("a", "1", "") "," ENTRY("b", "2", more), "")

/* A model for the menus may stand alone, and its clips may not. */
static void test_preview_model_alone(void) {
    MoTechCharacterPack pack = {0};
    CHECK_EQ(read_text(SECOND(",\"preview_model\":\"models/b.glb\""), &pack), MOTECH_OK);
    CHECK_EQ(pack.character_count, 2u);
    if (pack.character_count == 2) {
        CHECK(!pack.characters[1].hidden);
        CHECK_STR(pack.characters[1].preview_model, "models/b.glb");
        CHECK_STR(pack.characters[1].preview_clips, "");
    }
    motech_character_pack_free(&pack);
}

/* The second entry is wrong in one way each time. The first one stays. */
static void test_hides_one_entry(void) {
    static const char *const texts[] = {
        PACK("modpak", ENTRY("a", "1", "") "," ENTRY("a", "2", ""), ""),
        PACK("modpak", ENTRY("a", "1", "") "," ENTRY("b", "1", ""), ""),
        PACK("modpak", ENTRY("a", "1", "") "," ENTRY("_b", "2", ""), ""),
        PACK("modpak", ENTRY("a", "1", "") "," ENTRY("b", "65536", ""), ""),
        PACK("modpak", ENTRY("a", "1", "") "," ENTRY("b", "2", ",\"speed\":3"), ""),
        PACK("modpak", ENTRY("a", "1", "") "," ENTRY("b", "2", ",\"boss\":1"), ""),
        PACK("modpak", ENTRY("a", "1", "") "," ENTRY("b", "2", ",\"portrait\":\"models/a.glb\""),
             ""),
        PACK("modpak", ENTRY("a", "1", "") "," ENTRY("b", "2", ",\"preview\":{\"zoom\":4}"), ""),
        PACK("modpak", ENTRY("a", "1", "") "," ENTRY("b", "2", ",\"preview\":{\"tilt\":1}"), ""),
        PACK("modpak", ENTRY("a", "1", "") ",7", ""),
        PACK("modpak", ENTRY("a", "1", "") "," MOVES("[\"run\",\"run\"]"), ""),
        PACK("modpak", ENTRY("a", "1", "") "," MOVES("[]"), ""),
        PACK("modpak", ENTRY("a", "1", "") "," MOVES("{\"run\":1}"), ""),
        SECOND(",\"preview_model\":\"images/b.png\""),
        SECOND(",\"preview_model\":\"\""),
        SECOND(",\"preview_model\":\"models/b.glb\",\"preview_clips\":\"models/b.glb\""),
        SECOND(",\"preview_model\":\"models/b.glb\",\"preview_clips\":\"data/b/clips.bin\""),
        SECOND(",\"preview_model\":\"models/b.glb\",\"preview_clips\":\"levels/b/a.json\""),
        SECOND(",\"preview_clips\":\"data/b/show.json\""),
    };
    static const char *const why[] = {
        "an entry before it has the same id",
        "an entry before it has the same order",
        "its id is no mod name",
        "its order is wrong",
        "it lacks a member or has one that is not known",
        "its boss is wrong",
        "its portrait is wrong",
        "its preview is wrong",
        "its preview is wrong",
        "its id is no mod name",
        "its moves is wrong",
        "its moves is wrong",
        "its moves is wrong",
        "its preview_model is wrong",
        "its preview_model is wrong",
        "its preview_clips is wrong",
        "its preview_clips is wrong",
        "its preview_clips is wrong",
        "it has preview_clips and no preview_model",
    };
    static_assert(sizeof why == sizeof texts);
    for (size_t i = 0; i < sizeof texts / sizeof texts[0]; i++) {
        MoTechCharacterPack pack = {0};
        CHECK_EQ(read_text(texts[i], &pack), MOTECH_OK);
        CHECK_EQ(pack.character_count, 2u);
        if (pack.character_count == 2) {
            CHECK(!pack.characters[0].hidden);
            CHECK(pack.characters[1].hidden);
            CHECK_STR(pack.characters[1].fault.text, why[i]);
            CHECK_STR(pack.characters[0].fault.text, "");
        }
        motech_character_pack_free(&pack);
    }
}

/* Each refusal of the envelope says what is wrong. */
static void test_refuses_pack(void) {
    static const char *const bad[] = {
        PACK("cartridge", "", ""),
        PACK("modpak", "", ",\"extra\":[]"),
        HEAD("modpak") ",\"content\":{},\"vehicles\":[]}",
        HEAD("modpak") ",\"characters\":[]}",
        HEAD("modpak") "}",
        ENVELOPE("[]"),
        ENVELOPE("{\"characters\":{}}"),
        ENVELOPE("{\"vehicles\":{}}"),
        "[]",
    };
    static const char *const why[] = {
        "a member of the envelope is missing or wrong",
        "extra is a list that the game did not name",
        "vehicles is not a member of the envelope",
        "characters is not a member of the envelope",
        "a member of the envelope is missing or wrong",
        "content is no object",
        "characters is no list",
        "vehicles is no list",
        "not a motech.pack/1 document with its members and no other",
    };
    static_assert(sizeof why == sizeof bad);
    MoTechCharacterPack pack = {0};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(read_lists(bad[i], &NAMED, &pack), MOTECH_ERR_FORMAT);
        CHECK(pack.characters == nullptr);
        CHECK_STR(told.text, why[i]);
    }
    CHECK_EQ(read_text("{\"schema\":\"motech.pack/2\"}", &pack), MOTECH_ERR_VERSION);
    CHECK_EQ(motech_character_pack_read(nullptr, 0, &NONE, &pack, nullptr), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    test_reads_pack();
    test_empty_modpak();
    test_own_lists();
    test_refuses_lists();
    test_preview_model_alone();
    test_hides_one_entry();
    test_refuses_pack();
    return test_finish();
}
