/* The ledger alone: its waits, its file and its lists. No thread, no disk and no clock. */
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "ledger.h"

static const char *const HASH = "0123456789abcdef0123456789abcdef";

static MoTechRaUnlock unlock_of(const char *player, uint32_t id, bool sent) {
    MoTechRaUnlock unlock = {.id = id, .when = 1700000000 + (int64_t)id, .sent = sent};
    CHECK(motech_ra_copy(unlock.player, sizeof unlock.player, player));
    CHECK(motech_ra_copy(unlock.content, sizeof unlock.content, HASH));
    return unlock;
}

static void add(MoTechRaLedger *ledger, const char *player, uint32_t id, bool sent) {
    const MoTechRaUnlock unlock = unlock_of(player, id, sent);
    CHECK(motech_ra_ledger_add(ledger, &unlock) == MOTECH_OK);
}

/* The wait starts at a second, doubles and stops at two minutes. */
static void test_backoff(void) {
    static const uint64_t waits[] = {1000, 2000, 4000, 8000, 16000, 32000, 64000, 120000, 120000};
    MoTechRaLedger ledger = {0};
    add(&ledger, "Ann", 1, false);
    CHECK(motech_ra_ledger_wait_ms(&ledger, "Ann", 5) == 0);
    uint64_t now = 5;
    for (size_t i = 0; i < sizeof waits / sizeof waits[0]; i++) {
        motech_ra_ledger_failed(&ledger, now);
        CHECK(motech_ra_ledger_wait_ms(&ledger, "Ann", now) == (int64_t)waits[i]);
        CHECK(motech_ra_ledger_wait_ms(&ledger, "Ann", now + waits[i] - 1) == 1);
        now += waits[i];
        CHECK(motech_ra_ledger_wait_ms(&ledger, "Ann", now) == 0);
    }
    CHECK(motech_ra_backoff_ms(UINT32_MAX) == 120000);
    motech_ra_ledger_reached(&ledger);
    motech_ra_ledger_failed(&ledger, now);
    CHECK(motech_ra_ledger_wait_ms(&ledger, "Ann", now) == 1000);
    CHECK(motech_ra_ledger_wait_ms(&ledger, "Bob", now) == -1);
    motech_ra_ledger_free(&ledger);
}

/* Each unlock waits for its own player, the oldest goes first and none stands twice. */
static void test_players(void) {
    MoTechRaLedger ledger = {0};
    add(&ledger, "Ann", 1, true);
    add(&ledger, "Bob", 1, false);
    add(&ledger, "Ann", 2, false);
    add(&ledger, "Ann", 3, false);
    const MoTechRaUnlock again = unlock_of("Ann", 1, false);
    CHECK(motech_ra_ledger_add(&ledger, &again) == MOTECH_ERR_EXISTS);
    CHECK(motech_ra_ledger_unsent(&ledger, "Ann") == 2);
    CHECK(motech_ra_ledger_unsent(&ledger, "") == 0);
    MoTechRaUnlock *next = motech_ra_ledger_next(&ledger, "Ann");
    CHECK(next != nullptr && next->id == 2);
    motech_ra_ledger_drop(&ledger, next);
    next = motech_ra_ledger_next(&ledger, "Ann");
    CHECK(next != nullptr && next->id == 3);
    motech_ra_ledger_forget_sent(&ledger, "Ann", HASH);
    CHECK(ledger.count == 2);
    CHECK(motech_ra_ledger_next(&ledger, "Bob") != nullptr);
    motech_ra_ledger_free(&ledger);
}

/* A file gives back what was written, past the first room of the list. */
static void test_file(void) {
    MoTechRaLedger ledger = {0};
    MoTechRaLedger copy = {0};
    char *text = motech_ra_ledger_text(&ledger);
    CHECK(text != nullptr && motech_ra_ledger_read(&copy, text, strlen(text)) == MOTECH_OK);
    CHECK(copy.count == 0);
    free(text);
    for (uint32_t i = 1; i <= 40; i++) {
        add(&ledger, "Ann", UINT32_MAX - i, i % 2 == 0);
    }
    text = motech_ra_ledger_text(&ledger);
    CHECK(text != nullptr && motech_ra_ledger_read(&copy, text, strlen(text)) == MOTECH_OK);
    CHECK(copy.count == ledger.count);
    for (size_t i = 0; i < copy.count && i < ledger.count; i++) {
        CHECK(copy.items[i].id == ledger.items[i].id);
        CHECK(copy.items[i].when == ledger.items[i].when);
        CHECK(copy.items[i].sent == ledger.items[i].sent);
        CHECK(strcmp(copy.items[i].player, "Ann") == 0);
        CHECK(strcmp(copy.items[i].content, HASH) == 0);
    }
    free(text);
    motech_ra_ledger_free(&copy);
    motech_ra_ledger_free(&ledger);
}

/* A damaged file is refused as a whole. */
static void test_bad_files(void) {
#define HEAD "{\"schema\":\"motech.retroachievements.unlocks/1\",\"unlocks\":["
#define GOOD                                                                                       \
    "{\"player\":\"Ann\",\"content\":\"0\",\"achievement\":1,\"earned_at\":2,\"sent\":false}"
    static const char *const bad[] = {
        "",
        "{}",
        "[]",
        "{\"schema\":\"motech.retroachievements.unlocks/2\",\"unlocks\":[]}",
        "{\"schema\":\"motech.retroachievements.unlocks/1\"}",
        HEAD GOOD,
        HEAD GOOD "," GOOD "]}",
        HEAD "{\"player\":\"Ann\"}]}",
        HEAD "{\"player\":\"Ann\",\"content\":\"0\",\"achievement\":-1,\"earned_at\":2,\"sent\":"
             "false}]}",
        HEAD "{\"player\":\"Ann\",\"content\":\"0\",\"achievement\":1.5,\"earned_at\":2,\"sent\":"
             "false}]}",
        HEAD "{\"player\":\"Ann\",\"content\":\"0\",\"achievement\":4294967296,\"earned_at\":2,"
             "\"sent\":false}]}",
        HEAD "{\"player\":\"Ann\",\"content\":\"0\",\"achievement\":1,\"earned_at\":2,\"sent\":0}"
             "]}"};
    MoTechRaLedger ledger = {0};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(motech_ra_ledger_read(&ledger, bad[i], strlen(bad[i])) == MOTECH_ERR_FORMAT);
        CHECK(ledger.count == 0 && ledger.items == nullptr);
    }
    static const char *const good = HEAD GOOD "]}";
    CHECK(motech_ra_ledger_read(&ledger, good, strlen(good)) == MOTECH_OK);
    CHECK(ledger.count == 1);
    motech_ra_ledger_free(&ledger);
#undef GOOD
#undef HEAD
}

/* The answer for a start without a network names the unlocks of one player, sent or not. */
static void test_session(void) {
    MoTechRaLedger ledger = {0};
    add(&ledger, "Ann", 1, true);
    add(&ledger, "Bob", 2, true);
    add(&ledger, "Ann", 3, false);
    char *text = motech_ra_ledger_session(&ledger, "Ann", HASH, 7);
    CHECK(text != nullptr);
    CHECK(text != nullptr &&
          strcmp(text, "{\"Success\":true,\"HardcoreUnlocks\":[],\"ServerNow\":7,\"Unlocks\":["
                       "{\"ID\":1,\"When\":1700000001},{\"ID\":3,\"When\":1700000003}]}") == 0);
    free(text);
    motech_ra_ledger_free(&ledger);
}

static void test_plain(void) {
    CHECK(motech_ra_plain("Ann_1", 64));
    static const char *const bad[] = {"", "a b", "a\"b", "a\\b", "a\nb", "\xc3\xa9"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(!motech_ra_plain(bad[i], 64));
    }
    CHECK(!motech_ra_plain(nullptr, 64));
    CHECK(!motech_ra_plain("abcd", 4));
    CHECK(motech_ra_plain("abc", 4));
}

int main(void) {
    test_backoff();
    test_players();
    test_file();
    test_bad_files();
    test_session();
    test_plain();
    return finish("test_ledger");
}
