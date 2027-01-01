#include "check.h"
#include "memfs.h"
#include "motech/pack_install.h"

/* The pack of a made up title: two editions that share a file and each bring one of their own. */
static const char kPack[] = "user/games/quest";
static const char kRecord[] = "user/installs/quest.us.install";
static const char kStage[] = "user/installs/stage/quest.us";

static MemFs g_fs;

static MoTechInstallStore fresh(void) {
    memfs_free(&g_fs);
    memfs_init(&g_fs);
    CHECK_EQ(memfs_mkdir(&g_fs, "user"), MOTECH_OK);
    return (MoTechInstallStore){.fs = &g_fs.api, .root = "user", .work = "installs"};
}

static MoTechInstallEdition edition(const char *id, uint32_t version) {
    MoTechInstallEdition e = {
        .pack = "quest", .folder = "games/quest", .id = id, .version = version, .part_count = 1};
    motech_pack_sha256(id, strlen(id), &e.parts[0].digest);
    e.parts[0].size = strlen(id);
    return e;
}

static const char *text_at(const char *folder, const char *file) {
    char path[MEMFS_PATH];
    test_format(path, sizeof path, "%s/%s", folder, file);
    const MemEntry *entry = memfs_find(&g_fs, path);
    return entry != nullptr ? (const char *)entry->data : nullptr;
}

static MoTechInstallState state_of(const MoTechInstallStore *store, const MoTechInstallEdition *e) {
    MoTechInstallState state = MOTECH_INSTALL_ABSENT;
    CHECK_EQ(motech_install_state(store, e, &state), MOTECH_OK);
    return state;
}

static MoTechInstall *begun(const MoTechInstallStore *store, const MoTechInstallEdition *e) {
    MoTechInstall *install = nullptr;
    CHECK_EQ(motech_install_begin(store, e, &install), MOTECH_OK);
    return install;
}

static void stage(const MoTechInstall *install, const char *file, const char *text) {
    memfs_text(&g_fs, motech_install_stage(install), file, text);
}

/* Installs an edition that brings the shared file and one named after itself. */
static MoTechInstallOutcome add(const MoTechInstallStore *store, const MoTechInstallEdition *e,
                                const char *shared) {
    char own[MEMFS_PATH];
    test_format(own, sizeof own, "data/%s.json", e->id);
    MoTechInstall *install = begun(store, e);
    stage(install, "data/shared.json", shared);
    stage(install, own, e->id);
    MoTechInstallOutcome out = {0};
    CHECK_EQ(motech_install_commit(install, &out), MOTECH_OK);
    return out;
}

static void installs_a_new_pack(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_ABSENT);
    MoTechInstall *install = begun(&store, &us);
    CHECK_STR(motech_install_stage(install), kStage);
    stage(install, "us.pk3", "archive");
    stage(install, "levels/one/a.bin", "a");
    CHECK_EQ(memfs_kind(&g_fs, kPack), MOTECH_FS_MISSING);
    MoTechInstallOutcome out = {.pending = true};
    CHECK_EQ(motech_install_commit(install, &out), MOTECH_OK);
    CHECK(out.placed == 2 && out.kept == 0 && !out.pending);
    CHECK_STR(text_at(kPack, "us.pk3"), "archive");
    CHECK_STR(text_at(kPack, "levels/one/a.bin"), "a");
    CHECK_EQ(memfs_kind(&g_fs, kStage), MOTECH_FS_MISSING);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
}

static void adds_an_edition_to_the_same_pack(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    const MoTechInstallEdition eu = edition("eu", 1);
    (void)add(&store, &us, "from us");
    CHECK_EQ(state_of(&store, &eu), MOTECH_INSTALL_OTHER);
    MoTechInstallOutcome out = add(&store, &eu, "from eu");
    CHECK(out.placed == 1 && out.kept == 1);
    CHECK_STR(text_at(kPack, "data/shared.json"), "from us");
    CHECK_STR(text_at(kPack, "data/us.json"), "us");
    CHECK_STR(text_at(kPack, "data/eu.json"), "eu");
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
    CHECK_EQ(state_of(&store, &eu), MOTECH_INSTALL_SAME);
}

static void another_pack_is_no_other_edition(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    (void)add(&store, &us, "x");
    MoTechInstallEdition other = edition("eu", 1);
    other.pack = "quest-two";
    other.folder = "games/quest-two";
    CHECK_EQ(state_of(&store, &other), MOTECH_INSTALL_ABSENT);
}

static void reinstall_refreshes_its_files_and_keeps_those_of_the_player(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    (void)add(&store, &us, "fresh");
    memfs_text(&g_fs, kPack, "data/shared.json", "damaged");
    memfs_text(&g_fs, kPack, "images/mine.png", "painted");
    MoTechInstall *install = begun(&store, &us);
    stage(install, "data/shared.json", "fresh");
    stage(install, "images/mine.png", "extracted");
    MoTechInstallOutcome out = {0};
    CHECK_EQ(motech_install_commit(install, &out), MOTECH_OK);
    CHECK(out.placed == 1 && out.kept == 1);
    CHECK_STR(text_at(kPack, "data/shared.json"), "fresh");
    CHECK_STR(text_at(kPack, "images/mine.png"), "painted");
    CHECK_STR(text_at(kPack, "data/us.json"), "us"); /* an older file is not removed */
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
}

static void tells_a_changed_edition_from_a_broken_one(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    (void)add(&store, &us, "x");
    const MoTechInstallEdition newer = edition("us", 2);
    CHECK_EQ(state_of(&store, &newer), MOTECH_INSTALL_OUTDATED);
    MoTechInstallEdition dump = us;
    motech_pack_sha256("other", 5, &dump.parts[0].digest);
    CHECK_EQ(state_of(&store, &dump), MOTECH_INSTALL_OUTDATED);
    CHECK_EQ(memfs_remove_all(&g_fs, "user/games/quest/data/us.json"), MOTECH_OK);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_BROKEN);
    (void)add(&store, &us, "x");
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
    memfs_text(&g_fs, "user", "installs/quest.us.install", "motech.install.1 installed\nfile a");
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_BROKEN);
    memfs_text(&g_fs, kPack, "data/us.json", "damaged");
    (void)add(&store, &us, "x");
    CHECK_STR(text_at(kPack, "data/us.json"), "us");
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
}

static void refuses_a_record_that_is_not_whole(void) {
    static const char *const bad[] = {
        "",
        "motech.install.2 installed\n",
        "motech.install.1 installed\nversion 1\n",
        "motech.install.1 installed\nfolder games/quest\nversion 0\n",
        "motech.install.1 installed\nfolder games/quest\nversion 99999999999\n",
        "motech.install.1 installed\nfolder games/quest\nversion 1\npart 12\n",
        "motech.install.1 installed\nfolder ../out\nversion 1\n",
        "motech.install.1 installed\nfile ../../secret\n",
        "motech.install.1 installed\nfolder games/quest\nversion 1\n",
        "motech.install.1 installed\nowner me\n",
    };
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memfs_text(&g_fs, "user", "installs/quest.us.install", bad[i]);
        CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_BROKEN);
    }
}

static void a_cancel_leaves_the_pack_as_it_was(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    (void)add(&store, &us, "first");
    MoTechInstall *install = begun(&store, &us);
    stage(install, "data/shared.json", "second");
    motech_install_cancel(install);
    motech_install_cancel(nullptr);
    CHECK_STR(text_at(kPack, "data/shared.json"), "first");
    CHECK_EQ(memfs_kind(&g_fs, kStage), MOTECH_FS_MISSING);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
}

static void a_full_disk_leaves_the_pack_as_it_was(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    (void)add(&store, &us, "first");
    MoTechInstall *install = begun(&store, &us);
    stage(install, "data/shared.json", "second");
    g_fs.full_from = g_fs.writes + 1; /* the record finds no room */
    MoTechInstallOutcome out = {.placed = 7};
    CHECK_EQ(motech_install_commit(install, &out), MOTECH_ERR_FULL);
    CHECK_EQ(out.placed, 7u);
    g_fs.full_from = 0;
    CHECK_STR(text_at(kPack, "data/shared.json"), "first");
    CHECK_EQ(memfs_kind(&g_fs, kStage), MOTECH_FS_MISSING);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
}

static void refuses_a_stage_that_is_no_pack(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    MoTechInstallOutcome out = {0};
    CHECK_EQ(motech_install_commit(begun(&store, &us), &out), MOTECH_ERR_FORMAT);
    MoTechInstall *install = begun(&store, &us);
    stage(install, "Loud Name.TXT", "x");
    CHECK_EQ(motech_install_commit(install, &out), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_install_commit(begun(&store, &us), nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_install_commit(nullptr, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(memfs_kind(&g_fs, kPack), MOTECH_FS_MISSING);
    CHECK_EQ(memfs_kind(&g_fs, kRecord), MOTECH_FS_MISSING);
}

static void a_file_that_cannot_move_waits_for_the_next_start(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    (void)add(&store, &us, "first");
    g_fs.stuck_from = g_fs.moves + 2; /* one file moves, then the disk holds the other */
    MoTechInstallOutcome out = add(&store, &us, "second");
    CHECK(out.pending);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_BROKEN);
    MoTechInstall *install = nullptr;
    CHECK_EQ(motech_install_begin(&store, &us, &install), MOTECH_ERR_EXISTS);
    CHECK(install == nullptr);
    size_t pending = 0;
    CHECK_EQ(motech_install_recover(&store, &pending), MOTECH_OK);
    CHECK_EQ(pending, 1u);
    CHECK_EQ(memfs_kind(&g_fs, kStage), MOTECH_FS_DIR);
    g_fs.stuck_from = 0;
    CHECK_EQ(motech_install_recover(&store, &pending), MOTECH_OK);
    CHECK_EQ(pending, 0u);
    CHECK_STR(text_at(kPack, "data/shared.json"), "second");
    CHECK_EQ(memfs_kind(&g_fs, kStage), MOTECH_FS_MISSING);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
}

static void a_new_install_finishes_the_one_that_waits(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    g_fs.stuck_from = 1;
    CHECK(add(&store, &us, "first").pending);
    g_fs.stuck_from = 0;
    MoTechInstall *install = begun(&store, &us);
    CHECK_STR(text_at(kPack, "data/shared.json"), "first");
    motech_install_cancel(install);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
}

static void a_start_drops_what_a_crash_left(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    size_t pending = 9;
    CHECK_EQ(motech_install_recover(&store, &pending), MOTECH_OK);
    CHECK_EQ(pending, 0u);
    (void)add(&store, &us, "first");
    memfs_text(&g_fs, kStage, "data/shared.json", "half");
    CHECK_EQ(motech_install_recover(&store, &pending), MOTECH_OK);
    CHECK_EQ(memfs_kind(&g_fs, kStage), MOTECH_FS_MISSING);
    CHECK_STR(text_at(kPack, "data/shared.json"), "first");
}

static void lost_staged_files_ask_for_the_rom_again(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    g_fs.stuck_from = 1;
    CHECK(add(&store, &us, "first").pending);
    g_fs.stuck_from = 0;
    CHECK_EQ(memfs_remove_all(&g_fs, kStage), MOTECH_OK);
    size_t pending = 9;
    CHECK_EQ(motech_install_recover(&store, &pending), MOTECH_OK);
    CHECK_EQ(pending, 0u);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_BROKEN);
    CHECK(!add(&store, &us, "again").pending);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
}

static void adopts_a_pack_from_before_the_records(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    static const char *const files[] = {"us.pk3"};
    static const char *const bad[] = {"../us.pk3"};
    CHECK_EQ(motech_install_adopt(&store, &us, files, 1), MOTECH_ERR_NOT_FOUND);
    memfs_text(&g_fs, kPack, "us.pk3", "old");
    CHECK_EQ(motech_install_adopt(&store, &us, bad, 1), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_install_adopt(&store, &us, files, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_install_adopt(&store, &us, files, 1), MOTECH_OK);
    CHECK_EQ(motech_install_adopt(&store, &us, files, 1), MOTECH_ERR_EXISTS);
    CHECK_EQ(state_of(&store, &us), MOTECH_INSTALL_SAME);
}

static void refuses_a_broken_contract(void) {
    const MoTechInstallStore store = fresh();
    const MoTechInstallEdition us = edition("us", 1);
    MoTechInstallState state = MOTECH_INSTALL_SAME;
    MoTechInstall *install = nullptr;
    MoTechInstallEdition bad[6] = {us, us, us, us, us, us};
    bad[0].pack = "Quest";
    bad[1].folder = "../games";
    bad[2].id = nullptr;
    bad[3].version = 0;
    bad[4].part_count = 0;
    bad[5].part_count = MOTECH_INSTALL_PARTS_MAX + 1;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_install_state(&store, &bad[i], &state), MOTECH_ERR_CONTRACT);
        CHECK_EQ(motech_install_begin(&store, &bad[i], &install), MOTECH_ERR_CONTRACT);
    }
    MoTechInstallStore lost = store;
    lost.work = "../installs";
    size_t pending = 0;
    CHECK_EQ(motech_install_recover(&lost, &pending), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_install_recover(&store, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_install_state(&store, &us, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_install_begin(&store, &us, nullptr), MOTECH_ERR_INVALID);
    lost = store;
    lost.root = "nowhere";
    CHECK_EQ(motech_install_begin(&lost, &us, &install), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(state, MOTECH_INSTALL_SAME);
    CHECK(install == nullptr);
}

int main(void) {
    test_begin();
    memfs_init(&g_fs);
    installs_a_new_pack();
    adds_an_edition_to_the_same_pack();
    another_pack_is_no_other_edition();
    reinstall_refreshes_its_files_and_keeps_those_of_the_player();
    tells_a_changed_edition_from_a_broken_one();
    refuses_a_record_that_is_not_whole();
    a_cancel_leaves_the_pack_as_it_was();
    a_full_disk_leaves_the_pack_as_it_was();
    refuses_a_stage_that_is_no_pack();
    a_file_that_cannot_move_waits_for_the_next_start();
    a_new_install_finishes_the_one_that_waits();
    a_start_drops_what_a_crash_left();
    lost_staged_files_ask_for_the_rom_again();
    adopts_a_pack_from_before_the_records();
    refuses_a_broken_contract();
    memfs_free(&g_fs);
    return test_finish();
}
