#include "motech/pack_cues.h"

#include "check.h"

/* A made up game: a character must answer for two cues and may speak a line. */
static const char *const CHARACTER_CUES[] = {"select", "jump", "line"};
static const char *const LEVEL_CUES[] = {"wind"};
static const MoTechCueKind KINDS[] = {{"character", CHARACTER_CUES, 3, 2},
                                      {"level", LEVEL_CUES, 1, 1}};
enum { CHARACTER, LEVEL };
enum { SELECT, JUMP, LINE };

#define WHO(id) "\"owner\":{\"kind\":\"character\",\"id\":\"" id "\"}"
#define HAS(id, missing, more) "{" WHO(id) ",\"missing\":[" missing "]" more "}"
#define REST                                                                                       \
    ",\"falloff\":1,\"loop\":false,\"loop_start\":0,\"loop_end\":0,\"cents\":-5,"                  \
    "\"swing_base\":0,\"swing_reach\":0"
#define ROW(id, cue, pick, file, more)                                                             \
    "{" WHO(id) ",\"cue\":\"" cue "\",\"pick\":\"" pick "\",\"path\":\"" file                      \
                "\",\"gain\":0.5" REST more "}"
#define TABLE(pack, owners, rows)                                                                  \
    "{\"schema\":\"motech.cues/1\",\"pack\":\"" pack "\",\"owners\":[" owners "],\"cues\":[" rows  \
    "]}"
#define A "audio/fixture/a.wav"
#define B "audio/fixture/b.wav"
#define JUMPLESS "\"jump\""

static int read_text(const char *text, MoTechCueTable *out) {
    const MoTechCueSource source = {text, strlen(text), "fixture", KINDS, 2};
    return motech_pack_cues_read(&source, out);
}

static void test_reads_table(void) {
    static const char text[] =
        TABLE("fixture",
              HAS("scout", JUMPLESS,
                  ",\"quip\":{\"chance\":0.25,\"cooldown\":20}") "," HAS("medic", JUMPLESS, ""),
              ROW("scout", "select", "cycle", A, ",\"tag\":\"tag_head\"") "," ROW(
                  "medic", "select", "random", B, "") "," ROW("scout", "select", "cycle", B,
                                                              "") "," ROW("scout", "line", "random",
                                                                          A, ""));
    MoTechCueTable table = {0};
    CHECK_EQ(read_text(text, &table), MOTECH_OK);
    CHECK_EQ(table.owner_count, 2u);
    CHECK_EQ(table.row_count, 4u);
    const MoTechCueOwner *scout = motech_pack_cues_owner(&table, CHARACTER, "scout");
    CHECK(scout != nullptr);
    CHECK(motech_pack_cues_owner(&table, LEVEL, "scout") == nullptr);
    CHECK(motech_pack_cues_owner(&table, CHARACTER, "pilot") == nullptr);
    if (scout != nullptr) {
        CHECK(scout->chance == 0.25f && scout->cooldown == 20.0f);
        const size_t first = motech_pack_cues_next(&table, scout, SELECT, 0);
        const size_t second = motech_pack_cues_next(&table, scout, SELECT, first + 1);
        CHECK_EQ(first, 0u);
        CHECK_EQ(second, 2u);
        CHECK_EQ(motech_pack_cues_next(&table, scout, SELECT, second + 1), table.row_count);
        CHECK_EQ(motech_pack_cues_next(&table, scout, JUMP, 0), table.row_count);
        CHECK_EQ(motech_pack_cues_next(&table, scout, LINE, 0), 3u);
        CHECK_STR(table.rows[first].path, A);
        CHECK_STR(table.rows[first].tag, "tag_head");
        CHECK(table.rows[first].in_turn && table.rows[first].gain == 0.5f);
        CHECK_EQ(table.rows[first].cents, -5);
    }
    motech_pack_cues_free(&table);
    motech_pack_cues_free(&table);
}

/* The scout is wrong in one way each time. The medic stays. */
static void test_hides_one_owner(void) {
#define MEDIC HAS("medic", JUMPLESS, "")
#define MEDIC_ROW ROW("medic", "select", "random", B, "")
#define CASE(owner, rows) TABLE("fixture", owner "," MEDIC, rows MEDIC_ROW)
#define PICKED ROW("scout", "select", "random", A, "") ","
    static const char *const texts[] = {
        CASE(HAS("scout", "", ""), PICKED),
        CASE(HAS("scout", JUMPLESS, ""), ""),
        CASE(HAS("scout", "\"select\"," JUMPLESS, ""), PICKED),
        CASE(HAS("scout", JUMPLESS "," JUMPLESS, ""), PICKED),
        CASE(HAS("scout", JUMPLESS ",\"line\"", ""), PICKED),
        CASE(HAS("scout", JUMPLESS ",\"fly\"", ""), PICKED),
        CASE(HAS("scout", JUMPLESS, ",\"mood\":1"), PICKED),
        CASE(HAS("scout", JUMPLESS, ",\"quip\":{\"chance\":0,\"cooldown\":1}"), PICKED),
        CASE(HAS("scout", JUMPLESS, ",\"quip\":{\"chance\":1,\"cooldown\":1}"), PICKED),
        CASE(HAS("scout", JUMPLESS, ""), PICKED ROW("scout", "line", "random", A, "") ","),
        CASE(HAS("scout", JUMPLESS, ""), PICKED ROW("scout", "select", "cycle", B, "") ","),
        CASE(HAS("scout", JUMPLESS, ""), PICKED ROW("scout", "fly", "random", A, "") ","),
        CASE(HAS("scout", JUMPLESS, ""), ROW("scout", "select", "first", A, "") ","),
        CASE(HAS("scout", JUMPLESS, ""),
             ROW("scout", "select", "random", "audio/other/a.wav", "") ","),
        CASE(HAS("scout", JUMPLESS, ""),
             ROW("scout", "select", "random", "audio/fixture2/a.wav", "") ","),
        CASE(HAS("scout", JUMPLESS, ""),
             ROW("scout", "select", "random", "images/fixture/a.png", "") ","),
        CASE(HAS("scout", JUMPLESS, ""),
             ROW("scout", "select", "random", A, ",\"tag\":\"head\"") ","),
        CASE(HAS("scout", JUMPLESS, ""), ROW("scout", "select", "random", A, ",\"echo\":1") ","),
    };
    for (size_t i = 0; i < sizeof texts / sizeof texts[0]; i++) {
        MoTechCueTable table = {0};
        CHECK_EQ(read_text(texts[i], &table), MOTECH_OK);
        CHECK(motech_pack_cues_owner(&table, CHARACTER, "scout") == nullptr);
        CHECK(motech_pack_cues_owner(&table, CHARACTER, "medic") != nullptr);
        motech_pack_cues_free(&table);
    }
}

static void test_refuses_table(void) {
    static const char *const bad[] = {
        TABLE("other", "", ""),
        TABLE("fixture", MEDIC "," MEDIC, MEDIC_ROW),
        TABLE("fixture", "{\"owner\":{\"kind\":\"ghost\",\"id\":\"a\"}}", ""),
        TABLE("fixture", "", MEDIC_ROW),
        TABLE("fixture", MEDIC, "7"),
        "{\"schema\":\"motech.cues/1\",\"pack\":\"fixture\",\"owners\":{},\"cues\":[]}",
        "{\"schema\":\"motech.cues/1\"}",
    };
    MoTechCueTable table = {0};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(read_text(bad[i], &table), MOTECH_ERR_FORMAT);
        CHECK(table.owners == nullptr);
    }
    CHECK_EQ(read_text("{\"schema\":\"motech.cues/2\"}", &table), MOTECH_ERR_VERSION);
    CHECK_EQ(motech_pack_cues_read(nullptr, &table), MOTECH_ERR_INVALID);
    static const MoTechCueKind wide = {"character", CHARACTER_CUES, 3, 4};
    const MoTechCueSource source = {"{}", 2, "fixture", &wide, 1};
    CHECK_EQ(motech_pack_cues_read(&source, &table), MOTECH_ERR_INVALID);
}

static void test_empty(void) {
    MoTechCueTable table = {0};
    CHECK_EQ(read_text(TABLE("fixture", "", ""), &table), MOTECH_OK);
    CHECK_EQ(table.owner_count, 0u);
    motech_pack_cues_free(&table);
}

int main(void) {
    test_begin();
    test_reads_table();
    test_hides_one_owner();
    test_refuses_table();
    test_empty();
    return test_finish();
}
