#include "motech/achievement.h"

#include "check.h"
#include "memfs.h"

/* A data file is taken whole or not at all, a counter unlocks what it reaches, the profile is
 * written before any sink hears of it, and what a missing game left in the profile stays. */

#define PROFILE "user/achievements/player.json"
#define LIST(entries) "{\"game\":\"arcade\",\"achievements\":[" entries "]}"
#define ENTRY(id, metal, counter, target)                                                          \
    "{\"id\":\"" id "\",\"name\":\"A\",\"goal\":\"B\",\"metal\":\"" metal                          \
    "\",\"counter\":\"" counter "\",\"target\":" target "}"

static const char kArcade[] =
    LIST("{\"id\":\"arcade.first_win\",\"name\":\"INSERT COIN\",\"goal\":\"WIN A MATCH\","
         "\"badge\":\"badges/first.png\",\"metal\":\"bronze\",\"counter\":\"match.wins\","
         "\"target\":1}," ENTRY("arcade.ten_wins", "gold", "match.wins", "10"));
static const char kTower[] =
    "{\"game\":\"tower\",\"achievements\":[" ENTRY("tower.deep", "steel", "floor", "10") "]}";

static MemFs g_disk;

static MoTechAchievements *open_profile(void) {
    MoTechAchievements *all = nullptr;
    CHECK_EQ(motech_achievements_open(&g_disk.api, PROFILE, &all), MOTECH_OK);
    CHECK(all != nullptr);
    return all;
}

static int load(MoTechAchievements *all, const char *game, const char *text) {
    return motech_achievement_load(all, game, text, strlen(text));
}

static int wins(MoTechAchievements *all, uint32_t value) {
    return motech_achievement_report(all, "arcade", "match.wins", value);
}

static bool unlocked(const MoTechAchievements *all, size_t index) {
    MoTechAchievementState state = {0};
    return motech_achievement_at(all, index, nullptr, &state) && state.unlocked;
}

/* The text of the profile file, empty when there is none. */
static const char *profile_text(void) {
    const MemEntry *entry = memfs_find(&g_disk, PROFILE);
    return entry != nullptr ? (const char *)entry->data : "";
}

static void write_profile(const char *text) {
    memfs_text(&g_disk, "user", "achievements/player.json", text);
}

static void test_data_files(void) {
    static const struct {
        const char *text;
        int status;
    } bad[] = {
        {"{", MOTECH_ERR_FORMAT},
        {"{\"game\":\"arcade\"}", MOTECH_ERR_FORMAT},
        {"{\"game\":\"other\",\"achievements\":[]}", MOTECH_ERR_CONTRACT},
        {LIST(ENTRY("other.win", "gold", "c", "1")), MOTECH_ERR_CONTRACT},
        {LIST(ENTRY("arcade.", "gold", "c", "1")), MOTECH_ERR_CONTRACT},
        {LIST(ENTRY("arcade.a", "tin", "c", "1")), MOTECH_ERR_FORMAT},
        {LIST(ENTRY("arcade.a", "gold", "", "1")), MOTECH_ERR_FORMAT},
        {LIST(ENTRY("arcade.a", "gold", "c", "0")), MOTECH_ERR_FORMAT},
        {LIST(ENTRY("arcade.a", "gold", "c", "1.5")), MOTECH_ERR_FORMAT},
        {LIST(ENTRY("arcade.a", "gold", "c", "4294967296")), MOTECH_ERR_FORMAT},
        {LIST("{\"id\":\"arcade.a\",\"goal\":\"B\",\"metal\":\"gold\",\"counter\":\"c\","
              "\"target\":1}"),
         MOTECH_ERR_FORMAT},
        {LIST("7"), MOTECH_ERR_FORMAT},
        {LIST(ENTRY("arcade.a", "gold", "c", "1") "," ENTRY("arcade.a", "gold", "c", "2")),
         MOTECH_ERR_EXISTS},
    };
    MoTechAchievements *all = open_profile();
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(load(all, "arcade", bad[i].text), bad[i].status);
        CHECK_EQ(motech_achievement_total(all), 0u);
    }
    CHECK_EQ(load(all, "arcade", LIST("")), MOTECH_OK);
    CHECK_EQ(load(all, "arcade", kArcade), MOTECH_OK);
    CHECK_EQ(load(all, "arcade", kArcade), MOTECH_ERR_EXISTS);
    CHECK_EQ(motech_achievement_total(all), 2u);
    MoTechAchievement first = {0};
    MoTechAchievement second = {0};
    CHECK(motech_achievement_at(all, 0, &first, nullptr));
    CHECK(motech_achievement_at(all, 1, &second, nullptr));
    CHECK(!motech_achievement_at(all, 2, &first, nullptr));
    CHECK_STR(first.name, "INSERT COIN");
    CHECK_STR(first.badge, "badges/first.png");
    CHECK(second.badge == nullptr);
    CHECK(second.model == nullptr);
    CHECK_EQ(second.target, 10u);
    CHECK_EQ(motech_achievement_load(nullptr, "arcade", kArcade, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_achievement_load(all, "arcade", nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(load(all, "", kArcade), MOTECH_ERR_INVALID);
    motech_achievements_close(all);
}

static void test_counters(void) {
    MoTechAchievementState state = {0};
    size_t index = 9;
    MoTechAchievements *all = open_profile();
    CHECK_EQ(load(all, "arcade", kArcade), MOTECH_OK);
    CHECK_EQ(g_disk.writes, 0);
    CHECK_EQ(motech_achievement_count(all, "arcade", "match.wins", 1), MOTECH_OK);
    CHECK(unlocked(all, 0));
    CHECK(!unlocked(all, 1));
    CHECK_EQ(g_disk.writes, 1);
    CHECK(motech_achievement_take_notice(all, &index));
    CHECK_EQ(index, 0u);
    CHECK(!motech_achievement_take_notice(all, &index));

    CHECK_EQ(wins(all, 7), MOTECH_OK);
    CHECK_EQ(wins(all, 3), MOTECH_OK);
    CHECK_EQ(motech_achievement_counter(all, "arcade", "match.wins"), 7u);
    CHECK_EQ(g_disk.writes, 2);
    CHECK(motech_achievement_at(all, 1, nullptr, &state));
    CHECK_EQ(state.value, 7u);
    CHECK_EQ(state.when, 0);

    CHECK_EQ(motech_achievement_count(all, "tower", "match.wins", 5), MOTECH_OK);
    CHECK(!unlocked(all, 1));
    CHECK_EQ(motech_achievement_count(all, "arcade", "match.wins", UINT32_MAX), MOTECH_OK);
    CHECK_EQ(motech_achievement_counter(all, "arcade", "match.wins"), UINT32_MAX);
    CHECK(motech_achievement_at(all, 1, nullptr, &state));
    CHECK(state.unlocked);
    CHECK_EQ(state.value, 10u);
    CHECK(state.when > 0);
    motech_achievements_close(all);
}

static void test_names(void) {
    char name[MOTECH_ACHIEVEMENT_ID_BYTES + 1];
    MoTechAchievements *all = open_profile();
    const char *const bad[] = {nullptr, "", "a\"b", "a\\b", "a\nb", name};
    memset(name, 'n', sizeof name - 1);
    name[sizeof name - 1] = 0;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_achievement_report(all, bad[i], "c", 1), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_achievement_report(all, "arcade", bad[i], 1), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_achievement_counter(all, "arcade", bad[i]), 0u);
    }
    name[sizeof name - 2] = 0;
    CHECK_EQ(motech_achievement_report(all, name, name, 1), MOTECH_OK);
    CHECK_EQ(wins(nullptr, 1), MOTECH_ERR_INVALID);
    motech_achievements_close(all);
    all = open_profile();
    CHECK_EQ(motech_achievement_counter(all, name, name), 1u);
    motech_achievements_close(all);
}

static void test_offline_profile(void) {
    size_t index = 0;
    MoTechAchievementState state = {.when = 1};
    MoTechAchievements *all = open_profile();
    CHECK_EQ(motech_achievement_report(all, "tower", "floor", 12), MOTECH_OK);
    motech_achievements_close(all);

    /* A file that comes later finds the counter and tells nobody. */
    all = open_profile();
    CHECK_EQ(load(all, "tower", kTower), MOTECH_OK);
    CHECK(unlocked(all, 0));
    CHECK(!motech_achievement_take_notice(all, &index));
    motech_achievements_close(all);

    /* What a player brings along is taken over in silence and with no time. */
    all = open_profile();
    CHECK_EQ(load(all, "arcade", kArcade), MOTECH_OK);
    CHECK_EQ(motech_achievement_adopt(all, "arcade", "match.wins", 1), MOTECH_OK);
    CHECK(!motech_achievement_take_notice(all, &index));
    CHECK(motech_achievement_at(all, 0, nullptr, &state));
    CHECK(state.unlocked);
    CHECK_EQ(state.when, 0);
    motech_achievements_close(all);
    CHECK(strstr(profile_text(), "\"tower.deep\": ") != nullptr);
    CHECK(strstr(profile_text(), "\"arcade.first_win\": 0") != nullptr);

    /* Every number is there again after a start. */
    all = open_profile();
    CHECK_EQ(motech_achievement_counter(all, "tower", "floor"), 12u);
    CHECK_EQ(motech_achievement_counter(all, "arcade", "match.wins"), 1u);
    motech_achievements_close(all);
}

static void test_profile_text(void) {
    MoTechAchievements *all = open_profile();
    CHECK_EQ(motech_achievement_report(all, "arcade", "a", 1), MOTECH_OK);
    CHECK_EQ(motech_achievement_report(all, "tower", "b", 2), MOTECH_OK);
    CHECK_EQ(motech_achievement_report(all, "arcade", "c", 3), MOTECH_OK);
    motech_achievements_close(all);
    CHECK_STR(profile_text(), "{\n  \"schema\": \"motech.achievements/1\",\n"
                              "  \"counters\": {\n"
                              "    \"arcade\": {\n      \"a\": 1,\n      \"c\": 3\n    },\n"
                              "    \"tower\": {\n      \"b\": 2\n    }\n  },\n"
                              "  \"unlocked\": {\n  }\n}\n");
}

static void test_refused_profiles(void) {
#define HEAD "{\"schema\":\"motech.achievements/1\""
    static const struct {
        const char *text;
        int status;
    } cases[] = {
        {HEAD "}", MOTECH_OK},
        {"{\"schema\":1}", MOTECH_ERR_FORMAT},
        {"{\"schema\":\"motech.achievements/2\"}", MOTECH_ERR_VERSION},
        {"not json", MOTECH_ERR_FORMAT},
        {HEAD ",\"counters\":3}", MOTECH_ERR_FORMAT},
        {HEAD ",\"counters\":{\"arcade\":3}}", MOTECH_ERR_FORMAT},
        {HEAD ",\"counters\":{\"\":{\"a\":1}}}", MOTECH_ERR_FORMAT},
        {HEAD ",\"counters\":{\"arcade\":{\"a\":1,\"b\":-1}}}", MOTECH_ERR_FORMAT},
        {HEAD ",\"counters\":{\"arcade\":{\"a\":4294967296}}}", MOTECH_ERR_FORMAT},
        {HEAD ",\"unlocked\":{\"arcade.a\":\"now\"}}", MOTECH_ERR_FORMAT},
        {HEAD ",\"unlocked\":[]}", MOTECH_ERR_FORMAT},
    };
#undef HEAD
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        MoTechAchievements *all = nullptr;
        write_profile(cases[i].text);
        CHECK_EQ(motech_achievements_open(&g_disk.api, PROFILE, &all), cases[i].status);
        CHECK_EQ(all != nullptr, cases[i].status == MOTECH_OK);
        CHECK_STR(profile_text(), cases[i].text);
        motech_achievements_close(all);
    }
    MoTechAchievements *all = nullptr;
    CHECK_EQ(motech_achievements_open(nullptr, PROFILE, &all), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_achievements_open(&g_disk.api, PROFILE, nullptr), MOTECH_ERR_INVALID);
}

static void test_writes(void) {
    MoTechAchievements *all = open_profile();
    CHECK_EQ(load(all, "arcade", kArcade), MOTECH_OK);
    motech_achievements_begin(all);
    CHECK_EQ(motech_achievement_count(all, "arcade", "match.wins", 1), MOTECH_OK);
    CHECK_EQ(motech_achievement_count(all, "arcade", "match.kills", 9), MOTECH_OK);
    CHECK_EQ(g_disk.writes, 0);
    CHECK(unlocked(all, 0));
    CHECK_EQ(motech_achievements_commit(all), MOTECH_OK);
    CHECK_EQ(g_disk.writes, 1);

    /* A refused write is answered, the unlock stands and the next report writes it. */
    g_disk.fail_writes = 1;
    CHECK_EQ(wins(all, 10), MOTECH_ERR_IO);
    CHECK(unlocked(all, 1));
    CHECK(strstr(profile_text(), "arcade.ten_wins") == nullptr);
    g_disk.fail_writes = 0;
    CHECK_EQ(wins(all, 10), MOTECH_OK);
    CHECK(strstr(profile_text(), "arcade.ten_wins") != nullptr);
    motech_achievements_close(all);

    const int before = g_disk.writes;
    CHECK_EQ(motech_achievements_open(&g_disk.api, nullptr, &all), MOTECH_OK);
    CHECK_EQ(wins(all, 1), MOTECH_OK);
    CHECK_EQ(g_disk.writes, before);
    motech_achievements_close(all);

    motech_achievements_begin(nullptr);
    motech_achievements_close(nullptr);
    CHECK_EQ(motech_achievements_commit(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_achievement_total(nullptr), 0u);
}

/* A service that keeps what it hears. */
typedef struct Service {
    char heard[256];
    bool offline, banner;
    bool after_write; /* the unlock stood in the file when the service heard of it */
    uint32_t value, target;
} Service;

static int service_unlock(void *self, const char *id) {
    Service *service = self;
    if (service->offline) {
        return MOTECH_ERR_IO;
    }
    service->after_write = strstr(profile_text(), id) != nullptr;
    test_append(service->heard, sizeof service->heard, id);
    test_append(service->heard, sizeof service->heard, " ");
    return MOTECH_OK;
}

static int service_progress(void *self, const char *id, uint32_t value, uint32_t target) {
    Service *service = self;
    CHECK_STR(id, "arcade.ten_wins");
    service->value = value;
    service->target = target;
    return MOTECH_ERR_IO;
}

static bool service_banner(void *self) {
    const Service *service = self;
    return service->banner;
}

static void test_sinks(void) {
    Service online = {.offline = true};
    Service late = {.banner = true};
    size_t index = 0;
    MoTechAchievements *all = open_profile();
    MoTechAchievementSink sink = {MOTECH_TABLE_HEADER(MoTechAchievementSink), &online,
                                  service_unlock, service_progress, nullptr};
    CHECK_EQ(load(all, "arcade", kArcade), MOTECH_OK);
    CHECK_EQ(motech_achievement_add_sink(all, &sink), MOTECH_OK);
    CHECK_EQ(wins(all, 1), MOTECH_OK);
    CHECK_STR(online.heard, "");
    CHECK(unlocked(all, 0));
    CHECK_EQ(online.value, 1u);
    CHECK_EQ(online.target, 10u);
    online.offline = false;
    CHECK_EQ(wins(all, 2), MOTECH_OK);
    CHECK_STR(online.heard, "arcade.first_win ");
    CHECK(online.after_write);
    CHECK_EQ(wins(all, 3), MOTECH_OK);
    CHECK_STR(online.heard, "arcade.first_win ");

    /* A late service hears what was earned before, and its own banner leaves no notice. */
    sink = (MoTechAchievementSink){MOTECH_TABLE_HEADER(MoTechAchievementSink), &late,
                                   service_unlock, nullptr, service_banner};
    CHECK_EQ(motech_achievement_add_sink(all, &sink), MOTECH_OK);
    CHECK_STR(late.heard, "arcade.first_win ");
    CHECK_EQ(wins(all, 10), MOTECH_OK);
    CHECK(!motech_achievement_take_notice(all, &index));

    for (size_t i = 2; i < MOTECH_ACHIEVEMENT_SINKS; i++) {
        CHECK_EQ(motech_achievement_add_sink(all, &sink), MOTECH_OK);
    }
    CHECK_EQ(motech_achievement_add_sink(all, &sink), MOTECH_ERR_FULL);
    sink.unlock = nullptr;
    CHECK_EQ(motech_achievement_add_sink(all, &sink), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_achievement_add_sink(all, nullptr), MOTECH_ERR_INVALID);
    sink.table.struct_size = 4;
    CHECK_EQ(motech_achievement_add_sink(all, &sink), MOTECH_ERR_CONTRACT);
    motech_achievements_close(all);
}

int main(void) {
    static void (*const cases[])(void) = {
        test_data_files,   test_counters,         test_names,  test_offline_profile,
        test_profile_text, test_refused_profiles, test_writes, test_sinks,
    };
    test_begin();
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        memfs_init(&g_disk);
        cases[i]();
        memfs_free(&g_disk);
    }
    return test_finish();
}
