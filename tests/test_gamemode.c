#include "fake_modes.h"

/* The registry of game modes, the check of a mode table and the question where a mode fits. */

static void test_good_tables(void) {
    MoTechGameModes modes = {0};
    for (uint32_t i = 0; i < FAKE_MODE_COUNT; i++) {
        CHECK_EQ(motech_game_mode_check(FAKE_MODES[i]), MOTECH_OK);
        CHECK_EQ(motech_game_modes_register(&modes, FAKE_MODES[i]), MOTECH_OK);
    }
    CHECK_EQ(modes.count, FAKE_MODE_COUNT);
    for (uint32_t i = 0; i < FAKE_MODE_COUNT; i++) {
        CHECK(modes.defs[i] == FAKE_MODES[i]); /* the order of registration */
        CHECK(motech_game_modes_find(&modes, FAKE_MODES[i]->id) == FAKE_MODES[i]);
    }
    CHECK(motech_game_modes_find(&modes, "hold") == nullptr);
    CHECK(motech_game_modes_find(&modes, "") == nullptr);
    CHECK(motech_game_modes_find(&modes, nullptr) == nullptr);
    CHECK(motech_game_modes_find(nullptr, "last") == nullptr);
}

/* A copy of the mode that uses the most members, to break one member at a time. */
static MoTechGameModeDef copy(void) {
    return HOLD_MODE;
}

static void refuse(MoTechGameModeDef def, int want) {
    MoTechGameModes modes = {0};
    CHECK_EQ(motech_game_mode_check(&def), want);
    CHECK_EQ(motech_game_modes_register(&modes, &def), want);
    CHECK_EQ(modes.count, 0u);
    CHECK(modes.defs[0] == nullptr);
}

static void test_table_prefix(void) {
    CHECK_EQ(motech_game_mode_check(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_modes_register(nullptr, &HOLD_MODE), MOTECH_ERR_INVALID);
    MoTechGameModeDef def = copy();
    def.table = (MoTechTableHeader){0};
    refuse(def, MOTECH_ERR_VERSION);
    def = copy();
    def.table.struct_size--;
    refuse(def, MOTECH_ERR_CONTRACT);
    def = copy();
    def.table.struct_size += 8; /* a later minor version may append members */
    CHECK_EQ(motech_game_mode_check(&def), MOTECH_OK);
}

static void test_ids(void) {
    static const char *const BAD[] = {nullptr, "",    "Hold", "a b",
                                      "a_b",   "a.b", "a/b",  "abcdefghijklmnopqrstuvwxyz012345"};
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        MoTechGameModeDef def = copy();
        def.id = BAD[i];
        refuse(def, MOTECH_ERR_CONTRACT);
    }
    MoTechGameModeDef longest = copy();
    longest.id = "abcdefghijklmnopqrstuvwxyz01234";
    CHECK_EQ(strlen(longest.id), (size_t)MOTECH_GAME_MODE_ID_BYTES - 1);
    CHECK_EQ(motech_game_mode_check(&longest), MOTECH_OK);
}

static void test_members(void) {
    MoTechGameModeDef def = copy();
    def.icon = nullptr;
    CHECK_EQ(motech_game_mode_check(&def), MOTECH_OK);
    def.title = nullptr;
    refuse(def, MOTECH_ERR_CONTRACT);
    def = copy();
    def.summary = "";
    refuse(def, MOTECH_ERR_CONTRACT);
    def = copy();
    def.traits |= 64;
    refuse(def, MOTECH_ERR_CONTRACT);
    def = copy();
    def.markers |= 32;
    refuse(def, MOTECH_ERR_CONTRACT);
    def = copy();
    def.match_start = nullptr;
    refuse(def, MOTECH_ERR_CONTRACT);
    def = copy();
    def.decide = nullptr;
    refuse(def, MOTECH_ERR_CONTRACT);
    /* an object must leave a seat that falls or goes */
    def = copy();
    def.left = nullptr;
    refuse(def, MOTECH_ERR_CONTRACT);
    def = copy();
    def.eliminated = nullptr;
    refuse(def, MOTECH_ERR_CONTRACT);
    def.traits = MOTECH_GAME_TRAIT_TEAMS;
    CHECK_EQ(motech_game_mode_check(&def), MOTECH_OK);
}

/* The upper 16 bits are free for the title, and every lower bit without a name stays refused. */
static void test_title_bits(void) {
    constexpr uint32_t named_traits = 63;
    constexpr uint32_t named_markers = 31;
    for (uint32_t bit = 0; bit < 32; bit++) {
        uint32_t value = 1u << bit;
        bool title = bit >= 16;
        CHECK_EQ((value & MOTECH_GAME_TITLE_BITS) != 0, title);
        MoTechGameModeDef def = copy();
        def.traits = HOLD_MODE.traits | MOTECH_GAME_TRAIT_TEAMS | value;
        bool taken = title || (value & named_traits) != 0;
        CHECK_EQ(motech_game_mode_check(&def) == MOTECH_OK, taken);
        def = copy();
        def.markers |= value;
        taken = title || (value & named_markers) != 0;
        CHECK_EQ(motech_game_mode_check(&def) == MOTECH_OK, taken);
    }
}

typedef struct Counts {
    uint32_t seats_min;
    uint32_t seats_max;
    uint32_t teams_min;
    uint32_t teams_max;
    uint32_t traits;
    int want;
} Counts;

static void test_counts(void) {
    static const Counts CASES[] = {
        {1, 1, 0, 0, 0, MOTECH_OK},
        {2, MOTECH_GAME_UNCAPPED, 2, MOTECH_GAME_UNCAPPED, MOTECH_GAME_TRAIT_TEAMS, MOTECH_OK},
        {2, 8, 0, 2, 0, MOTECH_OK},
        {0, 8, 0, 0, 0, MOTECH_ERR_CONTRACT},
        {9, 8, 0, 0, 0, MOTECH_ERR_CONTRACT},
        {2, 8, 1, 4, 0, MOTECH_ERR_CONTRACT},
        {2, 8, 0, 1, 0, MOTECH_ERR_CONTRACT},
        {2, 8, 3, 2, 0, MOTECH_ERR_CONTRACT},
        {2, 8, 0, 0, MOTECH_GAME_TRAIT_TEAMS, MOTECH_ERR_CONTRACT},
        {2, 8, 0, 0, MOTECH_GAME_TRAIT_TEAM_CHANGE, MOTECH_ERR_CONTRACT},
    };
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        MoTechGameModeDef def = copy();
        def.participants_min = CASES[i].seats_min;
        def.participants_max = CASES[i].seats_max;
        def.teams_min = CASES[i].teams_min;
        def.teams_max = CASES[i].teams_max;
        def.traits = CASES[i].traits;
        CHECK_EQ(motech_game_mode_check(&def), CASES[i].want);
    }
}

static void refuse_rule(MoTechGameRule rule) {
    MoTechGameModeDef def = copy();
    def.rules = &rule;
    def.rule_count = 1;
    refuse(def, MOTECH_ERR_CONTRACT);
}

static void test_rules(void) {
    const MoTechGameRule good = {.kind = MOTECH_GAME_RULE_SCORE,
                                 .min = 1,
                                 .max = 9,
                                 .initial = 5,
                                 .step = 1,
                                 .label = "rule"};
    MoTechGameModeDef def = copy();
    def.rules = &good;
    def.rule_count = 1;
    CHECK_EQ(motech_game_mode_check(&def), MOTECH_OK);
    MoTechGameRule rule = good;
    rule.kind = 0;
    refuse_rule(rule);
    rule.kind = MOTECH_GAME_RULE_LIVES + 1;
    refuse_rule(rule);
    rule.kind = MOTECH_GAME_RULE_ROUNDS; /* the mode has no rounds */
    refuse_rule(rule);
    rule = good;
    rule.min = -1;
    refuse_rule(rule);
    rule = good;
    rule.initial = 0;
    refuse_rule(rule);
    rule = good;
    rule.initial = 10;
    refuse_rule(rule);
    rule = good;
    rule.step = 0;
    refuse_rule(rule);
    rule = good;
    rule.label = nullptr;
    refuse_rule(rule);

    const MoTechGameRule twice[] = {good, good};
    def.rules = twice;
    def.rule_count = 2;
    refuse(def, MOTECH_ERR_CONTRACT);
    def = copy();
    def.rule_count = 0;
    def.rules = nullptr;
    CHECK_EQ(motech_game_mode_check(&def), MOTECH_OK);
    def.rule_count = 1;
    refuse(def, MOTECH_ERR_CONTRACT);
    def = copy();
    def.rule_count = MOTECH_GAME_RULES_MAX + 1; /* refused before a rule is read */
    refuse(def, MOTECH_ERR_CONTRACT);
}

static void test_full_registry(void) {
    MoTechGameModes modes = {0};
    MoTechGameModeDef defs[MOTECH_GAME_MODES_MAX + 1];
    char ids[MOTECH_GAME_MODES_MAX + 1][4];
    for (uint32_t i = 0; i <= MOTECH_GAME_MODES_MAX; i++) {
        ids[i][0] = 'm';
        ids[i][1] = (char)('a' + i / 10);
        ids[i][2] = (char)('0' + i % 10);
        ids[i][3] = 0;
        defs[i] = copy();
        defs[i].id = ids[i];
    }
    for (uint32_t i = 0; i < MOTECH_GAME_MODES_MAX; i++) {
        CHECK_EQ(motech_game_modes_register(&modes, &defs[i]), MOTECH_OK);
    }
    CHECK_EQ(motech_game_modes_register(&modes, &defs[MOTECH_GAME_MODES_MAX]), MOTECH_ERR_FULL);
    CHECK_EQ(motech_game_modes_register(&modes, &defs[0]), MOTECH_ERR_EXISTS);
    MoTechGameModeDef twin = copy(); /* another table with a taken id */
    twin.id = "mb3";
    CHECK_EQ(motech_game_modes_register(&modes, &twin), MOTECH_ERR_EXISTS);
    CHECK_EQ(modes.count, MOTECH_GAME_MODES_MAX);
    CHECK(motech_game_modes_find(&modes, "mb3") == &defs[13]);
}

static void test_fits(void) {
    constexpr uint32_t ffa = MOTECH_GAME_MARKER_SPAWN_FFA;
    constexpr uint32_t center = ffa | MOTECH_GAME_MARKER_CENTER;
    CHECK(motech_game_mode_fits(&HOLD_MODE, center, 2, 0));
    CHECK(motech_game_mode_fits(&HOLD_MODE, UINT32_MAX, 1000000, 500000));
    CHECK(!motech_game_mode_fits(&HOLD_MODE, ffa, 2, 0));
    CHECK(!motech_game_mode_fits(&HOLD_MODE, center, 1, 0));
    CHECK(!motech_game_mode_fits(&HOLD_MODE, center, 4, 1));
    CHECK(motech_game_mode_fits(&POINTS_MODE, ffa, 8, 4));
    CHECK(!motech_game_mode_fits(&POINTS_MODE, ffa, 8, 5));
    CHECK(!motech_game_mode_fits(&STEPS_MODE, UINT32_MAX, 9, 0));
    CHECK(!motech_game_mode_fits(&STEPS_MODE, UINT32_MAX, 8, 2)); /* no teams at all */
    MoTechGameModeDef needs = copy();
    needs.teams_min = 2;
    CHECK(!motech_game_mode_fits(&needs, center, 4, 0));
    CHECK(motech_game_mode_fits(&needs, center, 4, 2));
}

/* The modes of a registry that a menu offers on a level with these markers. */
static uint32_t offered(const MoTechGameModes *modes, uint32_t markers) {
    uint32_t total = 0;
    for (uint32_t i = 0; i < modes->count; i++) {
        total += motech_game_mode_fits(modes->defs[i], markers, 2, 0) ? 1 : 0;
    }
    return total;
}

/* A mode that needs a place of its title is offered only on a level that has this place. */
static void test_title_marker(void) {
    constexpr uint32_t ring = 1u << 16;
    constexpr uint32_t gate = 1u << 31;
    constexpr uint32_t named = MOTECH_GAME_MARKER_SPAWN_FFA | MOTECH_GAME_MARKER_CENTER;
    MoTechGameModeDef mode = copy();
    mode.id = "ring";
    mode.markers |= ring;
    MoTechGameModes modes = {0};
    CHECK_EQ(motech_game_modes_register(&modes, &HOLD_MODE), MOTECH_OK);
    CHECK_EQ(motech_game_modes_register(&modes, &mode), MOTECH_OK);
    CHECK_EQ(offered(&modes, named), 1u);
    CHECK_EQ(offered(&modes, named | ring), 2u);
    CHECK_EQ(offered(&modes, named | gate), 1u); /* another place of the title is not enough */
    CHECK(!motech_game_mode_fits(&mode, named | gate, 2, 0));
    CHECK(!motech_game_mode_fits(&mode, ring, 2, 0)); /* the named places still count */
    CHECK(motech_game_mode_fits(&mode, named | ring | gate, 2, 0));
}

int main(void) {
    test_begin();
    test_good_tables();
    test_table_prefix();
    test_ids();
    test_members();
    test_title_bits();
    test_counts();
    test_rules();
    test_full_registry();
    test_fits();
    test_title_marker();
    return test_finish();
}
