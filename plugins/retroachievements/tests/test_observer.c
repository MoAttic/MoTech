/* The whole plugin with its real worker thread and the real rcheevos, against a service, a disk and
 * a game memory of fake.h. */
#include <stdlib.h>
#include <string.h>

#include "fake.h"
#include "motech/achievement.h"

static const char *const ACCOUNT = "user/retroachievements.json";
static const char *const UNLOCKS = "user/retroachievements-unlocks.json";
static const char *const SET = "user/retroachievements-set-0123456789abcdef0123456789abcdef.json";

/* One player at one machine. The disk outlives each start of the game. */
typedef struct Bench {
    FakeDisk disk;
    FakeSite site;
    FakeMemory memory;
    MoTechMemoryPeek peek;
    MoTechObserverSetup setup;
    MoTechRetroAchievementsHttp http;
    MoTechAchievementObserver observer;
    MoTechRaMonitor *nap;
} Bench;

static void bench_init(Bench *bench) {
    *bench = (Bench){.memory = {.hole = UINT32_MAX}, .nap = motech_ra_monitor_create()};
    fake_disk_init(&bench->disk);
    fake_site_init(&bench->site);
    bench->peek =
        (MoTechMemoryPeek){MOTECH_TABLE_HEADER(MoTechMemoryPeek), &bench->memory, fake_peek};
    bench->setup = (MoTechObserverSetup){.table = MOTECH_TABLE_HEADER(MoTechObserverSetup),
                                         .client = "SampleGame",
                                         .version = "1.1.0",
                                         .content_hash = "0123456789ABCDEF0123456789abcdef",
                                         .folder = "user",
                                         .fs = &bench->disk.fs,
                                         .memory = &bench->peek};
    bench->http = (MoTechRetroAchievementsHttp){MOTECH_TABLE_HEADER(MoTechRetroAchievementsHttp),
                                                &bench->site, fake_send, fake_cancel};
}

static void bench_free(Bench *bench) {
    CHECK(bench->site.hardcore == 0); /* every request of every test is in Casual Mode */
    CHECK(bench->site.malformed == 0);
    CHECK(bench->site.inside == 0); /* no thread is left in a request */
    CHECK(bench->disk.open_writes == 0);
    fake_disk_free(&bench->disk);
    motech_ra_monitor_destroy(bench->site.monitor);
    motech_ra_monitor_destroy(bench->nap);
}

static void start(Bench *bench) {
    bench->site.cancelled = false;
    CHECK(motech_retroachievements_open_with(&bench->setup, &bench->http, &bench->observer) ==
          MOTECH_OK);
}

static void stop(const Bench *bench) {
    bench->observer.close(bench->observer.self);
}

static MoTechObserverStatus status_of(const Bench *bench) {
    MoTechObserverStatus status;
    bench->observer.status(bench->observer.self, &status);
    return status;
}

/* Runs ticks until a test holds, for ten seconds at most. A test that held is not asked again,
 * since it may take a notice. */
#define RUN_UNTIL(bench, cond)                                                                     \
    do {                                                                                           \
        bool held = false;                                                                         \
        for (int tick = 0; tick < 10000 && !held; tick++) {                                        \
            (bench)->observer.frame((bench)->observer.self);                                       \
            motech_ra_enter((bench)->nap);                                                         \
            motech_ra_wait((bench)->nap, 1);                                                       \
            motech_ra_leave((bench)->nap);                                                         \
            held = (cond);                                                                         \
        }                                                                                          \
        CHECK(held);                                                                               \
    } while (0)

static void frames(const Bench *bench, int count) {
    for (int i = 0; i < count; i++) {
        bench->observer.frame(bench->observer.self);
    }
}

static bool in_state(const Bench *bench, MoTechObserverState state) {
    return status_of(bench).state == state;
}

/* Takes the next notice of a kind and drops those before it. */
static bool notice_of(const Bench *bench, MoTechObserverNoticeKind kind,
                      MoTechObserverNotice *out) {
    while (bench->observer.take_notice(bench->observer.self, out)) {
        if (out->kind == kind) {
            return true;
        }
    }
    return false;
}

static void sign_in(Bench *bench) {
    CHECK(bench->observer.sign_in(bench->observer.self, "Ann", "secret") == MOTECH_OK);
    RUN_UNTIL(bench, in_state(bench, MOTECH_OBSERVER_WATCHING));
    frames(bench, 2); /* a condition has to be false once before it can come true */
}

static void earn(Bench *bench, uint32_t which) {
    bench->memory.bytes[which] = 1;
    frames(bench, 1);
}

/* The password is used once, the token stays in a private file and signs in the next start. */
static void test_sign_in(void) {
    Bench bench;
    MoTechObserverNotice notice;
    bench_init(&bench);
    start(&bench);
    CHECK(in_state(&bench, MOTECH_OBSERVER_SIGNED_OUT));
    CHECK(bench.observer.sign_in(bench.observer.self, "An n", "secret") == MOTECH_ERR_INVALID);
    CHECK(bench.observer.sign_in(bench.observer.self, "Ann", "") == MOTECH_ERR_INVALID);
    CHECK(bench.observer.sign_in(bench.observer.self, "Ann", "wrong") == MOTECH_OK);
    CHECK(bench.observer.sign_in(bench.observer.self, "Ann", "secret") == MOTECH_ERR_EXISTS);
    RUN_UNTIL(&bench, in_state(&bench, MOTECH_OBSERVER_SIGNED_OUT));
    CHECK(strcmp(status_of(&bench).reason, "Invalid user/password combination") == 0);
    CHECK(notice_of(&bench, MOTECH_OBSERVER_NOTICE_SIGN_IN_FAILED, &notice));
    sign_in(&bench);
    CHECK(notice_of(&bench, MOTECH_OBSERVER_NOTICE_READY, &notice));
    CHECK(strcmp(notice.title, "Ann") == 0);
    CHECK(strcmp(notice.text, "Casual Mode, 0 of 2") == 0);
    CHECK(strncmp(bench.site.agent, "SampleGame/1.1.0 (", 18) == 0);
    CHECK(strstr(bench.site.agent, ") rcheevos/12.5") != nullptr);
    stop(&bench);
    CHECK(fake_holds(&bench.disk, ACCOUNT, "TOKEN1"));
    CHECK(!fake_holds(&bench.disk, ACCOUNT, "secret"));
    start(&bench);
    RUN_UNTIL(&bench, in_state(&bench, MOTECH_OBSERVER_WATCHING));
    CHECK(status_of(&bench).online);
    bench.observer.sign_out(bench.observer.self);
    CHECK(in_state(&bench, MOTECH_OBSERVER_SIGNED_OUT));
    MoTechObserverEntry entry;
    CHECK(!bench.observer.entry_at(bench.observer.self, 0, &entry));
    stop(&bench);
    CHECK(!fake_holds(&bench.disk, ACCOUNT, ""));
    bench_free(&bench);
}

/* rcheevos decides, the service hears of it in Casual Mode, and the own achievements of the game
 * keep their notice. */
static void test_unlock_beside_native(void) {
    static const char native[] =
        "{\"game\":\"own\",\"achievements\":[{\"id\":\"own.first\",\"name\":\"First\",\"goal\":"
        "\"Win\",\"metal\":\"gold\",\"counter\":\"wins\",\"target\":1}]}";
    Bench bench;
    MoTechObserverNotice notice;
    MoTechObserverEntry entry = {0};
    MoTechAchievements *own = nullptr;
    size_t index = 9;
    bench_init(&bench);
    CHECK(motech_achievements_open(&bench.disk.fs, nullptr, &own) == MOTECH_OK);
    CHECK(motech_achievement_load(own, "own", native, sizeof native - 1) == MOTECH_OK);
    start(&bench);
    sign_in(&bench);
    CHECK(!notice_of(&bench, MOTECH_OBSERVER_NOTICE_UNLOCK, &notice));
    earn(&bench, 1);
    CHECK(motech_achievement_report(own, "own", "wins", 1) == MOTECH_OK);
    CHECK(notice_of(&bench, MOTECH_OBSERVER_NOTICE_UNLOCK, &notice)); /* in the same tick */
    CHECK(notice.id == FAKE_FIRST_ID + 1 && notice.points == 5);
    CHECK(strcmp(notice.title, "Feat 1") == 0 && strcmp(notice.text, "Goal 1") == 0);
    CHECK(strstr(notice.picture, "00234") != nullptr);
    CHECK(motech_achievement_take_notice(own, &index) && index == 0);
    CHECK(!motech_achievement_take_notice(own, &index));
    RUN_UNTIL(&bench, fake_count(&bench.site, &bench.site.awards) == 1);
    RUN_UNTIL(&bench, status_of(&bench).unsent == 0);
    CHECK(strstr(bench.site.last_award, "&u=Ann&t=TOKEN1&a=5001&h=0&m=0123456789abcdef") !=
          nullptr);
    CHECK(status_of(&bench).unlocked == 1);
    CHECK(bench.observer.entry_at(bench.observer.self, 1, &entry));
    CHECK(entry.id == FAKE_FIRST_ID + 1 && entry.unlocked && entry.when > 0);
    CHECK(!bench.observer.entry_at(bench.observer.self, 2, &entry));
    frames(&bench, 100);
    stop(&bench);
    CHECK(bench.site.awards == 1);
    CHECK(fake_holds(&bench.disk, UNLOCKS, "\"achievement\":5001,"));
    CHECK(!fake_holds(&bench.disk, UNLOCKS, "\"sent\":false"));
    motech_achievements_close(own);
    bench_free(&bench);
}

/* A set of 26 is covered as a whole, and one missing address is named and turns off one alone. */
static void test_whole_set(void) {
    static constexpr uint32_t SIZE = 26;
    for (int with_hole = 0; with_hole < 2; with_hole++) {
        Bench bench;
        MoTechObserverEntry entry;
        uint32_t address = 0;
        uint32_t supported = 0;
        bench_init(&bench);
        bench.site.achievements = SIZE;
        bench.memory.hole = with_hole != 0 ? 7 : UINT32_MAX;
        start(&bench);
        sign_in(&bench);
        const MoTechObserverStatus status = status_of(&bench);
        CHECK(status.total == SIZE && status.unsupported == (uint32_t)with_hole);
        CHECK(bench.observer.missing_at(bench.observer.self, 0, &address) == (with_hole != 0));
        CHECK(address == (with_hole != 0 ? 7u : 0u));
        CHECK(!bench.observer.missing_at(bench.observer.self, 1, &address));
        for (size_t i = 0; bench.observer.entry_at(bench.observer.self, i, &entry); i++) {
            supported += entry.supported ? 1 : 0;
        }
        CHECK(supported == SIZE - (uint32_t)with_hole);
        for (uint32_t i = 0; i < SIZE; i++) {
            earn(&bench, i);
        }
        CHECK(status_of(&bench).unlocked == supported);
        RUN_UNTIL(&bench, fake_count(&bench.site, &bench.site.awards) == (int)supported);
        stop(&bench);
        bench_free(&bench);
    }
}

/* A start without a network judges with the set of the last start. The unlock survives two starts
 * and arrives once. */
static void test_offline_start(FakeMood mood) {
    Bench bench;
    MoTechObserverNotice notice;
    bench_init(&bench);
    start(&bench);
    sign_in(&bench);
    earn(&bench, 0);
    RUN_UNTIL(&bench, fake_count(&bench.site, &bench.site.awards) == 1);
    stop(&bench);
    CHECK(fake_holds(&bench.disk, SET, "Feat 1"));
    memset(bench.memory.bytes, 0, sizeof bench.memory.bytes);
    fake_mood(&bench.site, mood);

    start(&bench);
    RUN_UNTIL(&bench, in_state(&bench, MOTECH_OBSERVER_WATCHING));
    CHECK(!status_of(&bench).online);
    CHECK(status_of(&bench).unlocked == 1); /* the first unlock is known without the service */
    frames(&bench, 2);
    earn(&bench, 0);
    earn(&bench, 1);
    CHECK(notice_of(&bench, MOTECH_OBSERVER_NOTICE_UNLOCK, &notice));
    CHECK(notice.id == FAKE_FIRST_ID + 1);
    RUN_UNTIL(&bench, status_of(&bench).unsent == 1);
    stop(&bench);
    CHECK(fake_holds(&bench.disk, UNLOCKS, "\"sent\":false"));
    memset(bench.memory.bytes, 0, sizeof bench.memory.bytes);

    start(&bench);
    RUN_UNTIL(&bench, in_state(&bench, MOTECH_OBSERVER_WATCHING));
    CHECK(status_of(&bench).unlocked == 2 && status_of(&bench).unsent == 1);
    stop(&bench);

    fake_mood(&bench.site, FAKE_ONLINE);
    bench.site.awards = 0;
    start(&bench);
    RUN_UNTIL(&bench, in_state(&bench, MOTECH_OBSERVER_WATCHING));
    CHECK(status_of(&bench).unsent == 0);
    stop(&bench);
    CHECK(bench.site.awards == 1);
    CHECK(strstr(bench.site.last_award, "&a=5001&h=0&") != nullptr);
    bench_free(&bench);
}

/* A machine with a sign in and no stored set waits, and starts once the service is back. */
static void test_nothing_stored(void) {
    Bench bench;
    bench_init(&bench);
    start(&bench);
    sign_in(&bench);
    stop(&bench);
    CHECK(fake_remove(&bench.disk, SET) == MOTECH_OK);
    fake_mood(&bench.site, FAKE_OFFLINE);
    start(&bench);
    RUN_UNTIL(&bench, in_state(&bench, MOTECH_OBSERVER_WAITING));
    CHECK(status_of(&bench).reason[0] != 0);
    fake_mood(&bench.site, FAKE_ONLINE);
    RUN_UNTIL(&bench, in_state(&bench, MOTECH_OBSERVER_WATCHING));
    stop(&bench);
    bench_free(&bench);
}

/* A server fault is tried again after the wait, in the same start. */
static void test_retry(void) {
    Bench bench;
    bench_init(&bench);
    bench.site.fail_awards = 1;
    start(&bench);
    sign_in(&bench);
    const uint64_t before = motech_ra_clock_ms();
    earn(&bench, 0);
    RUN_UNTIL(&bench, fake_count(&bench.site, &bench.site.awards) == 2);
    CHECK(motech_ra_clock_ms() - before >= 900);
    RUN_UNTIL(&bench, status_of(&bench).unsent == 0);
    stop(&bench);
    bench_free(&bench);
}

/* A service that never answers holds back no tick, and the close ends its request and its thread.
 */
static void test_silence(void) {
    Bench bench;
    MoTechObserverNotice notice;
    bench_init(&bench);
    start(&bench);
    sign_in(&bench);
    fake_mood(&bench.site, FAKE_SILENT);
    earn(&bench, 0);
    RUN_UNTIL(&bench, fake_count(&bench.site, &bench.site.inside) == 1);
    const uint64_t before = motech_ra_clock_ms();
    frames(&bench, 3600);
    earn(&bench, 1);
    const uint64_t spent = motech_ra_clock_ms() - before;
    (void)printf("3601 ticks during a silent request: %llu ms\n", (unsigned long long)spent);
    CHECK(fake_count(&bench.site, &bench.site.inside) == 1); /* one request the whole time */
    CHECK(notice_of(&bench, MOTECH_OBSERVER_NOTICE_UNLOCK, &notice) && notice.id == FAKE_FIRST_ID);
    CHECK(notice_of(&bench, MOTECH_OBSERVER_NOTICE_UNLOCK, &notice));
    stop(&bench);
    CHECK(bench.site.inside == 0);
    CHECK(fake_holds(&bench.disk, UNLOCKS, "\"achievement\":5000,"));
    CHECK(fake_holds(&bench.disk, UNLOCKS, "\"achievement\":5001,"));
    CHECK(!fake_holds(&bench.disk, UNLOCKS, "\"sent\":true"));
    /* a close in the middle of a sign in leaves nothing behind either */
    start(&bench);
    RUN_UNTIL(&bench, fake_count(&bench.site, &bench.site.inside) == 1);
    stop(&bench);
    bench_free(&bench);
}

/* A cheat pauses everything. What it left in memory unlocks nothing after it. */
static void test_cheats(void) {
    Bench bench;
    MoTechObserverNotice notice;
    bench_init(&bench);
    start(&bench);
    sign_in(&bench);
    bench.observer.cheats(bench.observer.self, true);
    CHECK(status_of(&bench).cheats);
    earn(&bench, 0);
    frames(&bench, 10);
    bench.observer.cheats(bench.observer.self, false);
    CHECK(!status_of(&bench).cheats);
    frames(&bench, 10);
    CHECK(!notice_of(&bench, MOTECH_OBSERVER_NOTICE_UNLOCK, &notice));
    bench.memory.bytes[0] = 0;
    frames(&bench, 2);
    earn(&bench, 0);
    CHECK(notice_of(&bench, MOTECH_OBSERVER_NOTICE_UNLOCK, &notice));
    stop(&bench);
    bench_free(&bench);
}

/* A refused unlock leaves the queue with its reason. A refused token keeps it for the next sign
 * in. */
static void test_refusals(void) {
    Bench bench;
    MoTechObserverNotice notice = {0};
    bench_init(&bench);
    bench.site.award = "{\"Success\":false,\"Error\":\"No such achievement\"}";
    start(&bench);
    sign_in(&bench);
    earn(&bench, 0);
    RUN_UNTIL(&bench, notice_of(&bench, MOTECH_OBSERVER_NOTICE_REFUSED, &notice));
    CHECK(notice.id == FAKE_FIRST_ID && strcmp(notice.text, "No such achievement") == 0);
    RUN_UNTIL(&bench, status_of(&bench).unsent == 0);
    motech_ra_enter(bench.site.monitor);
    bench.site.award = "{\"Success\":false,\"Error\":\"Invalid token\"}";
    bench.site.award_status = 401;
    motech_ra_leave(bench.site.monitor);
    earn(&bench, 1);
    RUN_UNTIL(&bench, in_state(&bench, MOTECH_OBSERVER_SIGNED_OUT));
    CHECK(notice_of(&bench, MOTECH_OBSERVER_NOTICE_SIGN_IN_FAILED, &notice));
    CHECK(!fake_holds(&bench.disk, ACCOUNT, ""));
    CHECK(fake_holds(&bench.disk, UNLOCKS, "\"achievement\":5001,"));
    motech_ra_enter(bench.site.monitor);
    bench.site.award =
        "{\"Success\":false,\"Error\":\"User already has this achievement awarded.\"}";
    bench.site.award_status = 200;
    motech_ra_leave(bench.site.monitor);
    sign_in(&bench);
    RUN_UNTIL(&bench, status_of(&bench).unsent == 0);
    CHECK(!notice_of(&bench, MOTECH_OBSERVER_NOTICE_REFUSED, &notice)); /* had before counts */
    stop(&bench);
    CHECK(!fake_holds(&bench.disk, UNLOCKS, "\"sent\":false"));
    bench_free(&bench);
}

/* A full disk is told once and stops neither the game nor the sending. */
static void test_broken_disk(void) {
    Bench bench;
    MoTechObserverNotice notice;
    bench_init(&bench);
    start(&bench);
    sign_in(&bench);
    motech_ra_enter(bench.disk.monitor);
    bench.disk.broken = true;
    motech_ra_leave(bench.disk.monitor);
    earn(&bench, 0);
    RUN_UNTIL(&bench, notice_of(&bench, MOTECH_OBSERVER_NOTICE_MESSAGE, &notice));
    RUN_UNTIL(&bench, fake_count(&bench.site, &bench.site.awards) == 1);
    stop(&bench);
    bench_free(&bench);
}

/* A bad setup and a damaged file are refused, and the file stays as it is. */
static void test_open_refusals(void) {
    Bench bench;
    bench_init(&bench);
    MoTechAchievementObserver out = {0};
    CHECK(motech_retroachievements_open_with(nullptr, &bench.http, &out) == MOTECH_ERR_INVALID);
    CHECK(motech_retroachievements_open_with(&bench.setup, nullptr, &out) == MOTECH_ERR_INVALID);
    CHECK(motech_retroachievements_open_with(&bench.setup, &bench.http, nullptr) ==
          MOTECH_ERR_INVALID);
    MoTechObserverSetup setup = bench.setup;
    setup.client = "Bad\r\nName";
    CHECK(motech_retroachievements_open_with(&setup, &bench.http, &out) == MOTECH_ERR_INVALID);
    setup = bench.setup;
    setup.content_hash = "123";
    CHECK(motech_retroachievements_open_with(&setup, &bench.http, &out) == MOTECH_ERR_INVALID);
    setup = bench.setup;
    setup.table.struct_size = 8;
    CHECK(motech_retroachievements_open_with(&setup, &bench.http, &out) == MOTECH_ERR_CONTRACT);
    MoTechFs old = bench.disk.fs;
    old.write_private = nullptr;
    setup = bench.setup;
    setup.fs = &old;
    CHECK(motech_retroachievements_open_with(&setup, &bench.http, &out) == MOTECH_ERR_CONTRACT);
    static const char *const files[] = {ACCOUNT, UNLOCKS};
    for (size_t i = 0; i < 2; i++) {
        CHECK(fake_write_private(&bench.disk, files[i], "{broken", 7) == MOTECH_OK);
        CHECK(motech_retroachievements_open_with(&bench.setup, &bench.http, &out) ==
              MOTECH_ERR_FORMAT);
        CHECK(fake_holds(&bench.disk, files[i], "{broken"));
        CHECK(fake_remove(&bench.disk, files[i]) == MOTECH_OK);
    }
    CHECK(out.self == nullptr && bench.site.logins == 0);
    bench_free(&bench);
}

int main(void) {
    test_sign_in();
    test_unlock_beside_native();
    test_whole_set();
    test_offline_start(FAKE_OFFLINE);
    test_offline_start(FAKE_HOTSPOT);
    test_nothing_stored();
    test_retry();
    test_silence();
    test_cheats();
    test_refusals();
    test_broken_disk();
    test_open_refusals();
    return finish("test_observer");
}
