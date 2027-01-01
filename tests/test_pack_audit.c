#include "memfs.h"
#include "motech/extract_packs.h"
#include "motech/extract_screen.h"
#include "motech/pack.h"
#include "motech/pack_audit.h"

/*
 * A host with an essential pack and two optional ones on an in memory disk. Its packs are loose
 * folders, its ROMs lie in user/roms, and an enabled mod lies in user/mods/hd.
 */
static const char kTable[] = "data/table.json";
static const char kWall[] = "textures/wall.png";
static const char kClick[] = "audio/click.wav";
static const char *const kFiles[] = {kTable, kWall, kClick};
constexpr size_t FILES = sizeof kFiles / sizeof kFiles[0];
static const char kSecond[] = "data/second.json"; /* of another edition */

static const MoTechPackEntry kPacks[] = {
    {"main", "Main Game", MOTECH_PACK_ESSENTIAL},
    {"extra", "Extra Fighters", MOTECH_PACK_OPTIONAL},
    {"third", "Third Party", MOTECH_PACK_OPTIONAL},
};
enum { MAIN, EXTRA, THIRD, PACKS };

static const char kRom[] = "the bytes of a player";

typedef struct Host {
    MemFs fs;
    MoTechVfs *pack; /* the files of the open pack alone */
    MoTechVfs *mods; /* the enabled mod, null for none */
    int opened, closed;
    int asked; /* for a ROM */
    int made;
    int make_status;
    bool makes_nothing;
    bool had_it;         /* the player had every pack before */
    bool expects_second; /* the pack holds another edition too */
    int check_status;    /* what every check answers, MOTECH_OK to look at the disk */
} Host;

static int g_removed;

static int count_removal(void *self, const char *path) {
    (void)self;
    (void)path;
    g_removed++;
    return MOTECH_ERR_IO;
}

static void host_init(Host *host) {
    *host = (Host){0};
    g_removed = 0;
    memfs_init(&host->fs);
    host->fs.api.remove_all = count_removal;
}

static void put_wall(MemFs *fs, const char *root, unsigned char width) {
    unsigned char png[33] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0,
                             13,   'I', 'H', 'D', 'R',  0,    0,    0,    2, 0, 0,
                             0,    2,   8,   6,   0,    0,    0,    0,    0, 0, 0};
    png[19] = width;
    memfs_bytes(fs, root, kWall, png, sizeof png);
}

static const char *root_of(const char *id, char out[MEMFS_PATH]) {
    test_format(out, MEMFS_PATH, "user/packs/%s", id);
    return out;
}

static void install(Host *host, const char *id) {
    char root[MEMFS_PATH];
    root_of(id, root);
    memfs_text(&host->fs, root, kTable, "{}");
    put_wall(&host->fs, root, 2);
    memfs_wav(&host->fs, root, kClick);
}

static void put_rom(Host *host, const char *id) {
    char name[MEMFS_PATH];
    test_format(name, sizeof name, "%s.rom", id);
    memfs_text(&host->fs, "user/roms", name, kRom);
}

/* Takes a file of a pack away, as a player or a broken disk does. */
static void lose(Host *host, const char *id, const char *path) {
    char root[MEMFS_PATH];
    char full[MEMFS_PATH];
    test_format(full, sizeof full, "%s/%s", root_of(id, root), path);
    CHECK(memfs_find(&host->fs, full) != nullptr);
    CHECK_EQ(memfs_remove_all(&host->fs, full), MOTECH_OK);
}

/* The ROM is there, byte for byte, and nothing asked the disk to remove anything. */
static void check_rom_kept(Host *host, const char *id) {
    char path[MEMFS_PATH];
    test_format(path, sizeof path, "user/roms/%s.rom", id);
    const MemEntry *rom = memfs_find(&host->fs, path);
    CHECK(rom != nullptr);
    CHECK_STR(rom == nullptr ? nullptr : (const char *)rom->data, kRom);
    CHECK_EQ(g_removed, 0);
}

static const char *expected_file(void *self, size_t index) {
    (void)self;
    return index < FILES ? kFiles[index] : kSecond;
}

static int check_file(void *self, const char *path) {
    const Host *host = self;
    return host->check_status == MOTECH_OK ? motech_pack_check_vfs(host->pack, path)
                                           : host->check_status;
}

static bool covered_file(void *self, const char *path) {
    const Host *host = self;
    return host->mods != nullptr && motech_vfs_exists(host->mods, path);
}

static int open_pack(void *self, const char *id, MoTechPackView *out) {
    Host *host = self;
    char root[MEMFS_PATH];
    host->pack = motech_vfs_create();
    motech_vfs_set_fs(host->pack, &host->fs.api);
    int status = motech_vfs_add_layer(host->pack, id, root_of(id, root));
    if (status != MOTECH_OK) {
        motech_vfs_destroy(host->pack);
        host->pack = nullptr;
        return status;
    }
    host->opened++;
    size_t count = FILES + (host->expects_second ? 1 : 0);
    *out = (MoTechPackView){host, count, expected_file, check_file, covered_file};
    return MOTECH_OK;
}

static void close_pack(void *self, MoTechPackView *view) {
    Host *host = self;
    CHECK(view->self == host);
    motech_vfs_destroy(host->pack);
    host->pack = nullptr;
    host->closed++;
}

static bool find_rom(void *self, const char *id) {
    Host *host = self;
    char path[MEMFS_PATH];
    test_format(path, sizeof path, "user/roms/%s.rom", id);
    host->asked++;
    return memfs_kind(&host->fs, path) == MOTECH_FS_FILE;
}

static bool had_pack(void *self, const char *id) {
    const Host *host = self;
    (void)id;
    return host->had_it;
}

static int make_pack(void *self, const char *id, const MoTechPackResult *lost) {
    Host *host = self;
    host->made++;
    CHECK(lost->rom_found && !lost->reextracted);
    CHECK(lost->whole || lost->item_count + lost->covered > 0 || lost->state == MOTECH_PACK_NEW);
    if (host->make_status == MOTECH_OK && !host->makes_nothing) {
        char root[MEMFS_PATH];
        install(host, id);
        if (host->expects_second) {
            memfs_text(&host->fs, root_of(id, root), kSecond, "{}");
        }
    }
    return host->make_status;
}

static MoTechPackSet set_of(Host *host) {
    return (MoTechPackSet){
        kPacks, PACKS, {host, open_pack, close_pack, had_pack, find_rom, make_pack}};
}

static MoTechPackVerdict audited(Host *host, MoTechPackResult results[PACKS]) {
    const MoTechPackSet set = set_of(host);
    CHECK_EQ(motech_pack_audit(&set, results), MOTECH_OK);
    CHECK_EQ(host->opened, host->closed);
    return motech_pack_verdict(&set, results);
}

/* ---- what the player sees ---- */

static void count_sound(void *user) {
    int *sounds = user;
    (*sounds)++;
}

static bool shows(const MoTechExtractFrame *frame, const char *text) {
    for (size_t i = 0; i < frame->line_count; i++) {
        if (test_same_text(frame->lines[i].text, text)) {
            return true;
        }
    }
    return false;
}

static const char k_release[] = "1.4.2";

/* Hands the failed packs to a screen that found no font and no ROM, and ends it. */
static MoTechExtractScreen screen_of(const MoTechPackResult results[PACKS], int *sounds) {
    MoTechExtractScreen screen = {0};
    CHECK_EQ(motech_extract_screen_init(&screen, 1, (MoTechExtractSounds){count_sound, sounds},
                                        k_release),
             MOTECH_OK);
    for (size_t i = 0; i < PACKS; i++) {
        const MoTechPackResult *result = &results[i];
        if (result->state != MOTECH_PACK_FAILED) {
            continue;
        }
        const char *items[MOTECH_PACK_ITEMS_MAX];
        for (size_t k = 0; k < result->item_count; k++) {
            items[k] = result->items[k];
        }
        MoTechExtractFailure failure = {
            .essential = kPacks[i].need == MOTECH_PACK_ESSENTIAL,
            .pack = kPacks[i].title,
            .missing = result->missing,
            .corrupt = result->corrupt,
            .items = items,
            .item_count = result->item_count,
            .rom = result->rom_found ? nullptr : kPacks[i].id,
        };
        if (result->whole) {
            failure.fault = result->status == MOTECH_ERR_NOT_FOUND
                                ? MOTECH_EXTRACT_FAULT_PACK_MISSING
                                : MOTECH_EXTRACT_FAULT_PACK_CORRUPT;
        }
        CHECK_EQ(motech_extract_screen_add_failure(&screen, &failure), MOTECH_OK);
    }
    CHECK_EQ(motech_extract_screen_stop(&screen), MOTECH_OK);
    return screen;
}

static MoTechExtractFrame frame_of(const MoTechExtractScreen *screen) {
    MoTechExtractFrame frame = {0};
    CHECK_EQ(motech_extract_screen_frame(screen, 1280.0f, 720.0f, &frame), MOTECH_OK);
    return frame;
}

/* ---- the tests ---- */

static void boots_without_a_rom_when_every_installed_pack_is_whole(void) {
    Host host;
    MoTechPackResult results[PACKS];
    host_init(&host);
    install(&host, "main");
    install(&host, "extra");
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT);
    CHECK_EQ(results[MAIN].state, MOTECH_PACK_READY);
    CHECK_EQ(results[EXTRA].state, MOTECH_PACK_READY);
    CHECK_EQ(results[THIRD].state, MOTECH_PACK_ABSENT); /* not installed, so nothing to miss */
    CHECK_EQ(results[MAIN].item_count, 0u);
    CHECK_EQ(host.asked + host.made, 0);
    memfs_free(&host.fs);
}

static void never_touches_a_rom(void) {
    Host host;
    MoTechPackResult results[PACKS];
    host_init(&host);
    put_rom(&host, "main");
    put_rom(&host, "extra");
    install(&host, "extra");
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT); /* the first start makes the pack */
    CHECK_EQ(host.made, 1);
    check_rom_kept(&host, "main");

    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT); /* the next one finds it whole */
    CHECK_EQ(host.made, 1);

    lose(&host, "extra", kWall); /* an update makes it again from the ROM that stayed */
    lose(&host, "main", kTable);
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT);
    CHECK_EQ(host.made, 3);

    lose(&host, "main", kTable);
    host.make_status = MOTECH_ERR_IO; /* nor does a failed extraction */
    CHECK_EQ(audited(&host, results), MOTECH_PACK_EXIT);
    check_rom_kept(&host, "main");
    check_rom_kept(&host, "extra");
    memfs_free(&host.fs);
}

static void extracts_again_only_what_lost_a_file(void) {
    Host host;
    MoTechPackResult results[PACKS];
    host_init(&host);
    install(&host, "main");
    install(&host, "extra");
    put_rom(&host, "main");
    put_rom(&host, "extra");
    put_rom(&host, "third"); /* an optional pack that is not installed stays so */
    lose(&host, "extra", kClick);
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT);
    CHECK_EQ(host.made, 1);
    CHECK(results[EXTRA].reextracted && !results[MAIN].reextracted);
    CHECK_EQ(results[EXTRA].state, MOTECH_PACK_READY);
    CHECK_EQ(results[EXTRA].item_count, 0u);
    CHECK_EQ(results[THIRD].state, MOTECH_PACK_ABSENT);
    memfs_free(&host.fs);
}

static void extracts_a_broken_file_again(void) {
    Host host;
    MoTechPackResult results[PACKS];
    host_init(&host);
    install(&host, "main");
    memfs_text(&host.fs, "user/packs/main", kWall, "no picture");
    CHECK_EQ(audited(&host, results), MOTECH_PACK_EXIT);
    CHECK_STR(results[MAIN].items[0], kWall);
    CHECK(results[MAIN].status != MOTECH_ERR_NOT_FOUND);
    put_rom(&host, "main");
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT);
    CHECK(results[MAIN].reextracted);
    memfs_free(&host.fs);
}

static void reports_an_extraction_that_did_not_help(void) {
    Host host;
    MoTechPackResult results[PACKS];
    host_init(&host);
    install(&host, "main");
    put_rom(&host, "main");
    lose(&host, "main", kWall);
    lose(&host, "main", kClick);
    host.make_status = MOTECH_ERR_FORMAT;
    CHECK_EQ(audited(&host, results), MOTECH_PACK_EXIT);
    CHECK(results[MAIN].reextracted);
    CHECK_EQ(results[MAIN].reextract_status, MOTECH_ERR_FORMAT);
    CHECK_STR(results[MAIN].items[0], kWall);
    CHECK_EQ(results[MAIN].missing, 2u);

    host.make_status = MOTECH_OK; /* one that claims success is not believed either */
    host.makes_nothing = true;
    CHECK_EQ(audited(&host, results), MOTECH_PACK_EXIT);
    CHECK_EQ(results[MAIN].reextract_status, MOTECH_OK);
    CHECK_EQ(results[MAIN].missing, 2u);
    memfs_free(&host.fs);
}

static void tolerates_override_mods(void) {
    Host host;
    MoTechPackResult results[PACKS];
    host_init(&host);
    install(&host, "main");
    put_wall(&host.fs, "user/mods/hd", 64);
    memfs_text(&host.fs, "user/mods/hd", "data/new.json", "{}");
    host.mods = motech_vfs_create();
    motech_vfs_set_fs(host.mods, &host.fs.api);
    CHECK_EQ(motech_vfs_add_layer(host.mods, "hd", "user/mods/hd"), MOTECH_OK);

    /* a mod over a whole pack changes nothing, and neither does a picture changed in place */
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT);
    put_wall(&host.fs, "user/packs/main", 64);
    memfs_text(&host.fs, "user/packs/main", "data/added.json", "{}");
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT);
    CHECK_EQ(results[MAIN].covered + results[MAIN].item_count, 0u);

    /* the mod brings the lost texture, so the game boots with no ROM */
    lose(&host, "main", kWall);
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT);
    CHECK_EQ(results[MAIN].covered, 1u);
    CHECK_EQ(host.made, 0);

    /* it does not hide the hole: with the ROM the pack is made whole */
    put_rom(&host, "main");
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT);
    CHECK_EQ(host.made, 1);
    CHECK_EQ(results[MAIN].covered, 0u);

    /* and it covers nothing it does not bring */
    lose(&host, "main", kTable);
    host.make_status = MOTECH_ERR_IO;
    CHECK_EQ(audited(&host, results), MOTECH_PACK_EXIT);
    CHECK_STR(results[MAIN].items[0], kTable);
    motech_vfs_destroy(host.mods);
    memfs_free(&host.fs);
}

static void exits_when_the_essential_pack_failed(void) {
    Host host;
    MoTechPackResult results[PACKS];
    int sounds = 0;
    host_init(&host);
    install(&host, "main");
    install(&host, "extra");
    lose(&host, "main", kWall);
    lose(&host, "main", kClick);
    lose(&host, "extra", kTable);
    CHECK_EQ(audited(&host, results), MOTECH_PACK_EXIT);
    MoTechExtractScreen screen = screen_of(results, &sounds);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK(shows(&frame, "Failed Main Game: 2 files missing"));
    CHECK(shows(&frame, kWall) && shows(&frame, kClick));
    CHECK(shows(&frame, "Failed Extra Fighters: 1 file missing")); /* every pack was audited */
    CHECK(shows(&frame, "No ROM found: main, extra"));
    CHECK(shows(&frame, "Stopped. Main Game is required to play"));
    CHECK(shows(&frame, "Press any button to exit"));
    CHECK_EQ(motech_extract_screen_press(&screen), MOTECH_EXTRACT_PRESS_EXIT);
    CHECK_EQ(sounds, 0);
    memfs_free(&host.fs);
}

static void tells_a_first_start_from_a_lost_pack(void) {
    Host host;
    MoTechPackResult results[PACKS];
    int sounds = 0;
    host_init(&host);
    install(&host, "extra");
    CHECK_EQ(audited(&host, results), MOTECH_PACK_FIRST_START);
    CHECK_EQ(results[MAIN].state, MOTECH_PACK_NEW);
    CHECK_EQ(motech_pack_result_fail(&results[MAIN], kWall, MOTECH_ERR_IO), MOTECH_ERR_INVALID);

    host.had_it = true;
    CHECK_EQ(audited(&host, results), MOTECH_PACK_EXIT);
    CHECK(results[MAIN].whole);
    MoTechExtractScreen screen = screen_of(results, &sounds);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK(shows(&frame, "Failed Main Game: pack missing"));
    CHECK(shows(&frame, "No ROM found: main"));
    CHECK(shows(&frame, "Press any button to exit"));

    /* a first start whose ROM is there and does not extract is a failure, not a missing ROM */
    host.had_it = false;
    put_rom(&host, "main");
    host.make_status = MOTECH_ERR_FORMAT;
    CHECK_EQ(audited(&host, results), MOTECH_PACK_EXIT);
    CHECK_EQ(results[MAIN].reextract_status, MOTECH_ERR_FORMAT);
    memfs_free(&host.fs);
}

/* Another edition adds files to a pack while a match runs. None of them is a fault. */
static void takes_files_that_another_edition_adds(void) {
    Host host;
    MoTechPackResult results[PACKS];
    MoTechPackResult one = {0};
    host_init(&host);
    install(&host, "main");
    install(&host, "extra");
    memfs_text(&host.fs, "user/packs/main", "data/second.json", "{}");
    memfs_wav(&host.fs, "user/packs/main", "audio/second.wav");
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT);

    const MoTechPackSet set = set_of(&host);
    host.opened = 0;
    host.closed = 0;
    host.expects_second = true; /* the pack now expects both editions */
    CHECK_EQ(motech_pack_audit_one(&set, MAIN, &one), MOTECH_OK);
    CHECK_EQ(one.state, MOTECH_PACK_READY);
    CHECK_EQ(host.opened, 1); /* no other pack */
    lose(&host, "main", "data/second.json");
    CHECK_EQ(motech_pack_audit_one(&set, MAIN, &one), MOTECH_OK);
    CHECK_EQ(one.state, MOTECH_PACK_FAILED);
    CHECK_STR(one.items[0], "data/second.json");
    put_rom(&host, "main");
    CHECK_EQ(motech_pack_audit_one(&set, MAIN, &one), MOTECH_OK);
    CHECK_EQ(one.state, MOTECH_PACK_READY);
    CHECK(memfs_find(&host.fs, "user/packs/main/audio/second.wav") != nullptr);
    check_rom_kept(&host, "main");
    CHECK_EQ(motech_pack_audit_one(&set, PACKS, &one), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_audit_one(&set, MAIN, nullptr), MOTECH_ERR_INVALID);
    memfs_free(&host.fs);
}

static void continues_when_an_optional_pack_failed(void) {
    Host host;
    MoTechPackResult results[PACKS];
    int sounds = 0;
    host_init(&host);
    install(&host, "main");
    install(&host, "third");
    memfs_text(&host.fs, "user/packs/third", kClick, "noise");
    CHECK_EQ(audited(&host, results), MOTECH_PACK_CONTINUE);
    MoTechExtractScreen screen = screen_of(results, &sounds);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK(shows(&frame, "Failed Third Party: 1 file corrupt"));
    CHECK(shows(&frame, kClick));
    CHECK(shows(&frame, "Starts without Third Party"));
    CHECK(shows(&frame, "Press any button to continue"));
    CHECK_EQ(motech_extract_screen_press(&screen), MOTECH_EXTRACT_PRESS_CONTINUE);
    CHECK_EQ(sounds, 1);
    memfs_free(&host.fs);
}

static void takes_a_failure_of_the_loader(void) {
    Host host;
    MoTechPackResult results[PACKS];
    host_init(&host);
    install(&host, "main");
    install(&host, "extra");
    CHECK_EQ(audited(&host, results), MOTECH_PACK_BOOT);
    const MoTechPackSet set = set_of(&host);
    CHECK_EQ(motech_pack_result_fail(&results[THIRD], kWall, MOTECH_ERR_IO), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_result_fail(&results[EXTRA], kWall, MOTECH_OK), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_result_fail(&results[EXTRA], nullptr, MOTECH_ERR_IO), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_result_fail(nullptr, kWall, MOTECH_ERR_IO), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_verdict(&set, results), MOTECH_PACK_BOOT);

    CHECK_EQ(motech_pack_result_fail(&results[EXTRA], "a\n\xc3", MOTECH_ERR_FORMAT), MOTECH_OK);
    CHECK_EQ(motech_pack_result_fail(&results[EXTRA], kWall, MOTECH_ERR_IO), MOTECH_OK);
    CHECK_STR(results[EXTRA].items[0], "a??");
    CHECK_EQ(results[EXTRA].status, MOTECH_ERR_FORMAT);
    CHECK_EQ(results[EXTRA].corrupt, 2u);
    CHECK_EQ(motech_pack_verdict(&set, results), MOTECH_PACK_CONTINUE);
    CHECK_EQ(motech_pack_result_fail(&results[MAIN], kTable, MOTECH_ERR_FORMAT), MOTECH_OK);
    CHECK_EQ(motech_pack_verdict(&set, results), MOTECH_PACK_EXIT);
    memfs_free(&host.fs);
}

static void stops_without_memory(void) {
    Host host;
    MoTechPackResult results[PACKS];
    host_init(&host);
    install(&host, "main");
    put_rom(&host, "main");
    host.check_status = MOTECH_ERR_NOMEM;
    const MoTechPackSet set = set_of(&host);
    CHECK_EQ(motech_pack_audit(&set, results), MOTECH_ERR_NOMEM);
    CHECK_EQ(host.opened, host.closed);
    CHECK_EQ(host.made, 0); /* no memory is no broken pack */
    CHECK_EQ(results[MAIN].state, MOTECH_PACK_UNCHECKED);
    CHECK_EQ(motech_pack_verdict(&set, results), MOTECH_PACK_EXIT);
    memfs_free(&host.fs);
}

/* ---- packs that say nothing true about themselves ---- */

typedef struct BadPack {
    const char *path;
} BadPack;

static const char *hostile_file(void *self, size_t index) {
    const BadPack *pack = self;
    CHECK_EQ(index, 0u);
    return pack->path;
}

static int sound_file(void *self, const char *path) {
    (void)self;
    (void)path;
    return MOTECH_OK;
}

static int open_hostile(void *self, const char *id, MoTechPackView *out) {
    (void)id;
    *out = *(const MoTechPackView *)self;
    return MOTECH_OK;
}

static bool no_rom(void *self, const char *id) {
    (void)self;
    (void)id;
    return false;
}

static void refuses_a_pack_that_lists_nothing_or_a_bad_path(void) {
    BadPack bad[] = {{nullptr}, {"../up.json"}, {"DATA/a.json"}, {""}};
    MoTechPackResult result = {0};
    MoTechPackView view = {&bad[0], 1, hostile_file, sound_file, nullptr};
    const MoTechPackSet set = {
        kPacks, 1, {&view, open_hostile, nullptr, no_rom, no_rom, make_pack}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        view.self = &bad[i];
        CHECK_EQ(motech_pack_audit(&set, &result), MOTECH_OK);
        CHECK_EQ(result.state, MOTECH_PACK_FAILED);
        CHECK(result.whole && result.item_count == 0);
        CHECK_EQ(result.status, MOTECH_ERR_FORMAT);
    }
    const MoTechPackView empty[] = {
        {&bad[0], 0, hostile_file, sound_file, nullptr},
        {&bad[0], 1, nullptr, sound_file, nullptr},
        {&bad[0], 1, hostile_file, nullptr, nullptr},
    };
    for (size_t i = 0; i < sizeof empty / sizeof empty[0]; i++) {
        view = empty[i];
        CHECK_EQ(motech_pack_audit(&set, &result), MOTECH_OK);
        CHECK_EQ(result.state, MOTECH_PACK_FAILED);
        CHECK_EQ(result.status, MOTECH_ERR_CONTRACT);
    }
}

static void refuses_an_unsound_set(void) {
    Host host;
    MoTechPackResult results[PACKS];
    host_init(&host);
    const MoTechPackSet sound = set_of(&host);
    CHECK_EQ(motech_pack_set_validate(&sound), MOTECH_OK);
    CHECK_EQ(motech_pack_audit(&sound, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_audit(nullptr, results), MOTECH_ERR_CONTRACT);

    const MoTechPackEntry bad[][2] = {
        {{"main", "Main", MOTECH_PACK_OPTIONAL}, {"more", "More", MOTECH_PACK_OPTIONAL}},
        {{"main", "Main", MOTECH_PACK_ESSENTIAL}, {"main", "More", MOTECH_PACK_OPTIONAL}},
        {{"main", "Main", MOTECH_PACK_ESSENTIAL}, {"../up", "More", MOTECH_PACK_OPTIONAL}},
        {{"main", "Main", MOTECH_PACK_ESSENTIAL}, {nullptr, "More", MOTECH_PACK_OPTIONAL}},
        {{"main", "Main", MOTECH_PACK_ESSENTIAL}, {"more", "", MOTECH_PACK_OPTIONAL}},
        {{"main", nullptr, MOTECH_PACK_ESSENTIAL}, {"more", "More", MOTECH_PACK_OPTIONAL}},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        const MoTechPackSet set = {bad[i], 2, sound.store};
        CHECK_EQ(motech_pack_audit(&set, results), MOTECH_ERR_CONTRACT);
    }
    MoTechPackSet lacking[] = {sound, sound, sound, sound, sound, sound};
    lacking[0].store.open = nullptr;
    lacking[1].store.rom_found = nullptr;
    lacking[2].store.reextract = nullptr;
    lacking[3].entries = nullptr;
    lacking[4].count = 0;
    lacking[5].store.was_installed = nullptr;
    for (size_t i = 0; i < sizeof lacking / sizeof lacking[0]; i++) {
        CHECK_EQ(motech_pack_audit(&lacking[i], results), MOTECH_ERR_CONTRACT);
    }
    CHECK_EQ(motech_pack_verdict(nullptr, results), MOTECH_PACK_EXIT);
    CHECK_EQ(motech_pack_verdict(&sound, nullptr), MOTECH_PACK_EXIT);
    const MoTechPackSet needless = {&kPacks[EXTRA], 1, sound.store};
    const MoTechPackResult ready = {.state = MOTECH_PACK_READY};
    CHECK_EQ(motech_pack_verdict(&needless, &ready), MOTECH_PACK_EXIT);
    CHECK_EQ(motech_pack_check_vfs(nullptr, kWall), MOTECH_ERR_INVALID);
    CHECK_EQ(host.opened + host.asked + host.made, 0);
    memfs_free(&host.fs);
}

int main(void) {
    test_begin();
    boots_without_a_rom_when_every_installed_pack_is_whole();
    never_touches_a_rom();
    extracts_again_only_what_lost_a_file();
    extracts_a_broken_file_again();
    reports_an_extraction_that_did_not_help();
    tolerates_override_mods();
    exits_when_the_essential_pack_failed();
    tells_a_first_start_from_a_lost_pack();
    takes_files_that_another_edition_adds();
    continues_when_an_optional_pack_failed();
    takes_a_failure_of_the_loader();
    stops_without_memory();
    refuses_a_pack_that_lists_nothing_or_a_bad_path();
    refuses_an_unsound_set();
    return test_finish();
}
