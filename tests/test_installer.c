#include "check.h"
#include "memfs.h"
#include "motech/installer.h"

/*
 * A made up title with two packs. The first has two editions and the second comes on two ROMs. The
 * host lends ROMs from the disk in memory and extracts two files of each edition, one a step.
 */
enum { US = 0, EU, DUO, EDITIONS };

constexpr size_t BIG_BYTES = (size_t)257 * 1024; /* two pieces of the reader */
static const char kRoms[] = "user/roms";

typedef struct Work {
    const MoTechInstallerJob *job;
    char stage[MEMFS_PATH];
    const char *id;
    int steps;
} Work;

static MemFs g_fs;
static Work g_work;
static int g_lent;    /* ROMs that are open */
static int g_working; /* extractions that run */
static size_t g_rom_count;
static uint64_t g_room;
static int g_step_status;
static char g_big[BIG_BYTES];
static MoTechInstallerEdition g_editions[EDITIONS];

static const MoTechInstallerPlace k_places[] = {{"ROM folder", "user/roms"}, {"Disk", "user"}};
static const char *const k_endings[] = {".rom", ".zip"};

/* Every change of the disk passes here, and none may touch a ROM. */
static void check_no_rom(const char *path) {
    CHECK(strncmp(path, kRoms, sizeof kRoms - 1) != 0);
}

static int guarded_write(void *self, const char *path, const void *data, size_t size) {
    check_no_rom(path);
    return memfs_write(self, path, data, size);
}

static int guarded_remove(void *self, const char *path) {
    check_no_rom(path);
    return memfs_remove_all(self, path);
}

static int guarded_move(void *self, const char *from, const char *to) {
    check_no_rom(from);
    check_no_rom(to);
    return memfs_move(self, from, to);
}

static int rom_read(void *self, uint64_t at, void *out, size_t size) {
    const MemEntry *entry = self;
    if (at + size > entry->size || entry->data[0] == '!') {
        return MOTECH_ERR_IO;
    }
    memcpy(out, entry->data + at, size);
    return MOTECH_OK;
}

static int rom_open(void *self, const char *path, MoTechArchiveSource *out) {
    MemFs *fs = self;
    MemEntry *entry = memfs_find(fs, path);
    if (entry == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    g_lent++;
    *out = (MoTechArchiveSource){entry, entry->size, rom_read};
    return MOTECH_OK;
}

static void rom_close(void *self, MoTechArchiveSource *rom) {
    (void)self;
    CHECK(rom->self != nullptr);
    g_lent--;
}

static MoTechInstallerGuess rom_guess(void *self, const MoTechArchiveSource *rom) {
    (void)self;
    char head[4] = {0};
    bool mine = rom->size >= sizeof head && rom->read(rom->self, 0, head, 4) == MOTECH_OK &&
                memcmp(head, "QST:", 4) == 0;
    return mine ? (MoTechInstallerGuess){true, "cut short"} : (MoTechInstallerGuess){0};
}

static int disk_room(void *self, uint64_t *out) {
    (void)self;
    *out = g_room;
    return MOTECH_OK;
}

static int extract_begin(void *self, const MoTechInstallerJob *job, void **work) {
    (void)self;
    g_working++;
    g_rom_count = job->rom_count;
    g_work = (Work){.id = job->edition->edition.id};
    test_format(g_work.stage, sizeof g_work.stage, "%s", job->stage);
    *work = &g_work;
    return MOTECH_OK;
}

static int extract_step(void *work, MoTechInstallerProgress *out) {
    Work *w = work;
    if (g_step_status != MOTECH_OK) {
        return g_step_status;
    }
    char own[MEMFS_PATH];
    test_format(own, sizeof own, "data/%s.json", w->id);
    const char *file = w->steps == 0 ? "data/shared.json" : own;
    int status = motech_fs_write_file(&g_fs.api, w->stage, file, w->id, strlen(w->id));
    w->steps++;
    *out = (MoTechInstallerProgress){file, (float)w->steps / 2.0f, w->steps == 2};
    return status;
}

static void extract_end(void *work) {
    CHECK(work == &g_work);
    g_working--;
}

static MoTechInstallPart part_of(const void *data, size_t size) {
    MoTechInstallPart part = {.size = size};
    motech_pack_sha256(data, size, &part.digest);
    return part;
}

static void put_rom(const char *name, const char *text) {
    int status = motech_fs_write_file(
        &(MoTechFs){.self = &g_fs, .kind = memfs_kind, .mkdir = memfs_mkdir, .write = memfs_write},
        kRoms, name, text, strlen(text));
    CHECK_EQ(status, MOTECH_OK);
}

static MoTechInstallerConfig fresh(void) {
    memfs_free(&g_fs);
    memfs_init(&g_fs);
    g_fs.api.write = guarded_write;
    g_fs.api.remove_all = guarded_remove;
    g_fs.api.move = guarded_move;
    g_room = UINT64_MAX;
    g_step_status = MOTECH_OK;
    g_editions[US] = (MoTechInstallerEdition){
        {"quest", "games/quest", "us", 1, 1, {part_of("QST:us", 6)}}, "Quest (USA)", "Quest", 10};
    g_editions[EU] = (MoTechInstallerEdition){
        {"quest", "games/quest", "eu", 1, 1, {part_of("QST:eu", 6)}}, "Quest (Europe)", "Quest", 0};
    g_editions[DUO] = (MoTechInstallerEdition){
        {"duo", "games/duo", "us", 1, 2, {part_of("DUO:1", 5), part_of("DUO:2", 5)}},
        "Duo (USA)",
        "Duo",
        0};
    put_rom("b-us.rom", "QST:us");
    put_rom("a-eu.rom", "QST:eu");
    return (MoTechInstallerConfig){
        .store = {.fs = &g_fs.api, .root = "user", .work = "installs"},
        .editions = g_editions,
        .edition_count = EDITIONS,
        .places = k_places,
        .place_count = 1,
        .endings = k_endings,
        .ending_count = 2,
        .host = {&g_fs, rom_open, rom_close, rom_guess, disk_room, extract_begin, extract_step,
                 extract_end},
        .release = "1.4.2",
    };
}

static MoTechInstaller *opened(const MoTechInstallerConfig *config) {
    MoTechInstaller *installer = nullptr;
    CHECK_EQ(motech_installer_create(config, &installer), MOTECH_OK);
    return installer;
}

static void press(MoTechInstaller *installer, MoTechInsetInput input) {
    CHECK_EQ(motech_installer_input(installer, input), MOTECH_OK);
}

static void work(MoTechInstaller *installer) {
    for (int i = 0; i < 1000 && motech_installer_busy(installer); i++) {
        CHECK_EQ(motech_installer_step(installer), MOTECH_OK);
    }
    CHECK(!motech_installer_busy(installer));
}

static void mark(MoTechInstaller *installer, const char *name) {
    char path[MEMFS_PATH];
    test_format(path, sizeof path, "%s/%s", kRoms, name);
    CHECK_EQ(motech_installer_mark(installer, path), MOTECH_OK);
}

static MoTechInsetFrame *frame_of(MoTechInstaller *installer) {
    static MoTechInsetFrame frame;
    CHECK_EQ(motech_installer_frame(installer, 1280.0f, 720.0f, &frame), MOTECH_OK);
    return &frame;
}

static bool shows(MoTechInstaller *installer, const char *text) {
    const MoTechInsetFrame *frame = frame_of(installer);
    for (size_t i = 0; i < frame->line_count; i++) {
        if (test_same_text(frame->lines[i].text, text)) {
            return true;
        }
    }
    return false;
}

/* Tells whether any line of the panel holds a text. */
static bool mentions(MoTechInstaller *installer, const char *part) {
    const MoTechInsetFrame *frame = frame_of(installer);
    for (size_t i = 0; i < frame->line_count; i++) {
        if (strstr(frame->lines[i].text, part) != nullptr) {
            return true;
        }
    }
    return false;
}

/* Presses a button of the panel with the pointer. */
static void click(MoTechInstaller *installer, size_t button) {
    const MoTechInsetFrame *frame = frame_of(installer);
    for (size_t i = 0; i < frame->hit_count; i++) {
        const MoTechInsetHit *hit = &frame->hits[i];
        if (hit->target.part == MOTECH_INSET_BUTTON && hit->target.index == button) {
            CHECK_EQ(motech_installer_pointer(
                         installer, (MoTechInstallerPointer){MOTECH_INSTALLER_PRESS,
                                                             hit->rect.x + 1, hit->rect.y + 1, 0}),
                     MOTECH_OK);
            return;
        }
    }
    CHECK(false);
}

static MoTechInstallerRom rom_of(const MoTechInstaller *installer, size_t index) {
    MoTechInstallerRom rom = {0};
    CHECK_EQ(motech_installer_rom(installer, index, &rom), MOTECH_OK);
    return rom;
}

static void check_marked(MoTechInstaller *installer) {
    click(installer, 0);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_CHECK);
    work(installer);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_REVIEW);
    CHECK_EQ(g_lent, 0);
}

static void run_chosen(MoTechInstaller *installer) {
    click(installer, 0);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_RUN);
    work(installer);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_REPORT);
    CHECK(g_lent == 0 && g_working == 0);
}

static const char *text_at(const char *path) {
    const MemEntry *entry = memfs_find(&g_fs, path);
    return entry != nullptr ? (const char *)entry->data : nullptr;
}

/* Installs the first edition and closes. */
static void have_us(const MoTechInstallerConfig *config) {
    MoTechInstaller *installer = opened(config);
    mark(installer, "b-us.rom");
    check_marked(installer);
    run_chosen(installer);
    CHECK_EQ(motech_installer_totals(installer).added, 1u);
    motech_installer_destroy(installer);
}

static void installs_every_marked_edition_into_one_pack(void) {
    const MoTechInstallerConfig config = fresh();
    MoTechInstaller *installer = opened(&config);
    CHECK(shows(installer, "a-eu.rom") && shows(installer, "b-us.rom"));
    CHECK(shows(installer, "Mark the ROM files to add"));
    press(installer, MOTECH_INSET_DOWN);
    press(installer, MOTECH_INSET_ACCEPT);
    press(installer, MOTECH_INSET_DOWN);
    press(installer, MOTECH_INSET_ACCEPT);
    CHECK(shows(installer, "2 marked"));
    check_marked(installer);
    CHECK_EQ(rom_of(installer, 0).edition, &g_editions[EU]);
    CHECK_EQ(rom_of(installer, 0).state, MOTECH_ROM_NEW);
    CHECK(shows(installer, "Quest (Europe)") && shows(installer, "New. Install"));
    CHECK(shows(installer, "2 chosen") && shows(installer, "1.4.2"));
    CHECK(!mentions(installer, "stay as they are"));
    run_chosen(installer);
    CHECK_EQ(rom_of(installer, 0).state, MOTECH_ROM_ADDED);
    CHECK_EQ(rom_of(installer, 1).state, MOTECH_ROM_ADDED);
    CHECK_EQ(motech_installer_totals(installer).added, 2u);
    /* in the order of the editions, whatever the order of the marks */
    CHECK_STR(text_at("user/games/quest/data/shared.json"), "us");
    CHECK_STR(text_at("user/games/quest/data/eu.json"), "eu");
    CHECK_STR(text_at("user/roms/b-us.rom"), "QST:us");
    CHECK(shows(installer, "1.4.2") && !mentions(installer, "ROM files"));
    click(installer, 1);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_CLOSED);
    CHECK_EQ(motech_installer_input(installer, MOTECH_INSET_UP), MOTECH_ERR_INVALID);
    motech_installer_destroy(installer);
}

static void skips_what_is_installed_until_it_is_chosen(void) {
    const MoTechInstallerConfig config = fresh();
    have_us(&config);
    MoTechInstaller *installer = opened(&config);
    mark(installer, "b-us.rom");
    mark(installer, "a-eu.rom");
    check_marked(installer);
    CHECK_EQ(rom_of(installer, 0).state, MOTECH_ROM_INSTALLED);
    CHECK(!rom_of(installer, 0).chosen);
    CHECK_EQ(rom_of(installer, 1).state, MOTECH_ROM_EDITION);
    CHECK(rom_of(installer, 1).chosen);
    CHECK(shows(installer, "Already installed. Skip") && shows(installer, "Another edition. Add"));
    press(installer, MOTECH_INSET_UP);
    press(installer, MOTECH_INSET_ACCEPT);
    CHECK(!rom_of(installer, 1).chosen);
    press(installer, MOTECH_INSET_UP);
    press(installer, MOTECH_INSET_ACCEPT);
    CHECK(shows(installer, "Already installed. Reinstall") && shows(installer, "Quest: b-us.rom"));
    memfs_bytes(&g_fs, "user/games/quest", "data/us.json", "broken", 6);
    run_chosen(installer);
    CHECK_STR(text_at("user/games/quest/data/us.json"), "us");
    CHECK(text_at("user/games/quest/data/eu.json") == nullptr);
    CHECK(shows(installer, "Skipped"));
    motech_installer_destroy(installer);
}

static void tells_a_revision_and_a_repair(void) {
    MoTechInstallerConfig config = fresh();
    have_us(&config);
    g_editions[US].edition.version = 2;
    MoTechInstaller *installer = opened(&config);
    mark(installer, "b-us.rom");
    check_marked(installer);
    CHECK_EQ(rom_of(installer, 0).state, MOTECH_ROM_REVISION);
    motech_installer_destroy(installer);
    g_editions[US].edition.version = 1;
    CHECK_EQ(memfs_remove_all(&g_fs, "user/games/quest/data/us.json"), MOTECH_OK);
    installer = opened(&config);
    mark(installer, "b-us.rom");
    check_marked(installer);
    CHECK_EQ(rom_of(installer, 0).state, MOTECH_ROM_REPAIR);
    CHECK(rom_of(installer, 0).chosen);
    run_chosen(installer);
    CHECK_STR(text_at("user/games/quest/data/us.json"), "us");
    motech_installer_destroy(installer);
}

static void judges_files_that_cannot_be_installed(void) {
    const MoTechInstallerConfig config = fresh();
    put_rom("copy.rom", "QST:us");
    put_rom("cut.rom", "QST:u");
    put_rom("empty.rom", "");
    put_rom("flipped.rom", "QST:xx");
    put_rom("other.rom", "nothing known");
    put_rom("bad.rom", "!");
    put_rom("packed.zip", "PK\x03\x04 and so on");
    MoTechInstaller *installer = opened(&config);
    static const struct {
        const char *name;
        MoTechRomState state;
        const char *reason;
    } cases[] = {
        {"b-us.rom", MOTECH_ROM_NEW, ""},
        {"copy.rom", MOTECH_ROM_REPEAT, ""},
        {"cut.rom", MOTECH_ROM_DAMAGED, "cut short"},
        {"empty.rom", MOTECH_ROM_DAMAGED, "empty file"},
        {"flipped.rom", MOTECH_ROM_DAMAGED, "cut short"},
        {"other.rom", MOTECH_ROM_UNKNOWN, ""},
        {"bad.rom", MOTECH_ROM_UNREADABLE, ""},
        {"packed.zip", MOTECH_ROM_ARCHIVE, "ZIP"},
        {"gone.rom", MOTECH_ROM_UNREADABLE, ""},
    };
    size_t count = sizeof cases / sizeof cases[0];
    for (size_t i = 0; i < count; i++) {
        mark(installer, cases[i].name);
        mark(installer, cases[i].name);
    }
    CHECK_EQ(motech_installer_rom_count(installer), count);
    check_marked(installer);
    for (size_t i = 0; i < count; i++) {
        CHECK_EQ(rom_of(installer, i).state, cases[i].state);
        CHECK_STR(rom_of(installer, i).reason, cases[i].reason);
        CHECK_EQ(rom_of(installer, i).chosen, i == 0);
    }
    CHECK(shows(installer, "Unpack this archive first: ZIP"));
    run_chosen(installer);
    CHECK_EQ(rom_of(installer, 1).state, MOTECH_ROM_REPEAT);
    CHECK_EQ(motech_installer_totals(installer).added, 1u);
    motech_installer_destroy(installer);
}

static void asks_for_every_rom_of_a_set(void) {
    const MoTechInstallerConfig config = fresh();
    put_rom("one.rom", "DUO:1");
    put_rom("two.rom", "DUO:2");
    MoTechInstaller *installer = opened(&config);
    mark(installer, "one.rom");
    check_marked(installer);
    CHECK_EQ(rom_of(installer, 0).state, MOTECH_ROM_PART);
    CHECK_STR(rom_of(installer, 0).reason, "part 2 of 2");
    click(installer, 0); /* nothing is chosen, so nothing starts */
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_REVIEW);
    press(installer, MOTECH_INSET_BACK);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_BROWSE);
    mark(installer, "two.rom");
    check_marked(installer);
    CHECK(rom_of(installer, 0).chosen && rom_of(installer, 1).chosen);
    press(installer, MOTECH_INSET_UP);
    press(installer, MOTECH_INSET_ACCEPT);
    CHECK(!rom_of(installer, 0).chosen && !rom_of(installer, 1).chosen);
    press(installer, MOTECH_INSET_ACCEPT);
    run_chosen(installer);
    CHECK_EQ(g_rom_count, 2u);
    CHECK_EQ(motech_installer_totals(installer).added, 1u);
    motech_installer_destroy(installer);
}

static void a_cancel_keeps_the_pack_and_stops_the_rest(void) {
    const MoTechInstallerConfig config = fresh();
    have_us(&config);
    MoTechInstaller *installer = opened(&config);
    mark(installer, "a-eu.rom");
    put_rom("one.rom", "DUO:1");
    put_rom("two.rom", "DUO:2");
    mark(installer, "one.rom");
    mark(installer, "two.rom");
    check_marked(installer);
    click(installer, 0);
    CHECK_EQ(motech_installer_step(installer), MOTECH_OK);
    CHECK_EQ(motech_installer_step(installer), MOTECH_OK);
    CHECK(shows(installer, "Writing data/shared.json") && shows(installer, "Installing"));
    press(installer, MOTECH_INSET_BACK);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_REPORT);
    for (size_t i = 0; i < 3; i++) {
        CHECK_EQ(rom_of(installer, i).state, MOTECH_ROM_CANCELLED);
    }
    CHECK(g_lent == 0 && g_working == 0);
    CHECK_STR(text_at("user/games/quest/data/shared.json"), "us");
    CHECK_EQ(memfs_kind(&g_fs, "user/installs/stage/quest.eu"), MOTECH_FS_MISSING);
    CHECK_EQ(memfs_kind(&g_fs, "user/games/duo"), MOTECH_FS_MISSING);
    motech_installer_destroy(installer);
}

static void a_full_disk_keeps_the_pack(void) {
    const MoTechInstallerConfig config = fresh();
    have_us(&config);
    MoTechInstaller *installer = opened(&config);
    mark(installer, "a-eu.rom");
    check_marked(installer);
    g_fs.full_from = g_fs.writes + 2;
    run_chosen(installer);
    g_fs.full_from = 0;
    CHECK_EQ(rom_of(installer, 0).state, MOTECH_ROM_FAILED);
    CHECK(shows(installer, "Failed: the disk is full"));
    CHECK_EQ(motech_installer_totals(installer).failed, 1u);
    CHECK_EQ(memfs_kind(&g_fs, "user/installs/stage/quest.eu"), MOTECH_FS_MISSING);
    CHECK_STR(text_at("user/games/quest/data/shared.json"), "us");
    motech_installer_destroy(installer);
}

static void asks_for_room_before_it_starts(void) {
    const MoTechInstallerConfig config = fresh();
    g_room = 9;
    MoTechInstaller *installer = opened(&config);
    mark(installer, "b-us.rom");
    mark(installer, "a-eu.rom");
    check_marked(installer);
    run_chosen(installer);
    CHECK_EQ(rom_of(installer, 0).state, MOTECH_ROM_FAILED);
    CHECK_STR(rom_of(installer, 0).reason, "needs 1 MB, 0 MB free");
    CHECK_EQ(rom_of(installer, 1).state, MOTECH_ROM_ADDED); /* one failure stops no other */
    motech_installer_destroy(installer);
}

static void tells_a_broken_extraction_and_a_file_that_waits(void) {
    MoTechInstallerConfig config = fresh();
    config.in_match = true;
    g_step_status = MOTECH_ERR_FORMAT;
    MoTechInstaller *installer = opened(&config);
    mark(installer, "b-us.rom");
    check_marked(installer);
    run_chosen(installer);
    CHECK_STR(rom_of(installer, 0).reason, "the ROM cannot be unpacked");
    g_step_status = MOTECH_OK;
    click(installer, 0);
    CHECK_EQ(motech_installer_rom_count(installer), 0u);
    mark(installer, "b-us.rom");
    check_marked(installer);
    run_chosen(installer);
    CHECK(shows(installer, "Ready after this match"));
    click(installer, 0);
    mark(installer, "a-eu.rom");
    check_marked(installer);
    g_fs.stuck_from = 1;
    run_chosen(installer);
    CHECK_EQ(rom_of(installer, 0).state, MOTECH_ROM_PENDING);
    CHECK(shows(installer, "Restart the game to complete what is installed"));
    MoTechInstallerTotals totals = motech_installer_totals(installer);
    CHECK(totals.added == 1 && totals.pending == 1 && totals.failed == 1);
    g_fs.stuck_from = 0;
    motech_installer_destroy(installer);
}

static void browses_places_and_folders(void) {
    MoTechInstallerConfig config = fresh();
    config.place_count = 2;
    put_rom("more/deep.rom", "x");
    put_rom("notes.txt", "x");
    put_rom(".hidden.rom", "x");
    MoTechInstaller *installer = opened(&config);
    CHECK(shows(installer, "ROM folder") && shows(installer, "Disk"));
    press(installer, MOTECH_INSET_ACCEPT);
    CHECK(shows(installer, "user/roms") && shows(installer, "more/") && shows(installer, ".."));
    CHECK(!shows(installer, "notes.txt") && !shows(installer, ".hidden.rom"));
    click(installer, 1);
    CHECK_EQ(motech_installer_rom_count(installer), 2u);
    click(installer, 1);
    CHECK_EQ(motech_installer_rom_count(installer), 0u);
    press(installer, MOTECH_INSET_UP);
    press(installer, MOTECH_INSET_PAGE_UP);
    press(installer, MOTECH_INSET_DOWN);
    press(installer, MOTECH_INSET_ACCEPT);
    CHECK(shows(installer, "user/roms/more") && shows(installer, "deep.rom"));
    press(installer, MOTECH_INSET_ACCEPT); /* the way up */
    CHECK(shows(installer, "b-us.rom"));
    press(installer, MOTECH_INSET_BACK);
    CHECK(shows(installer, "ROM folder"));
    press(installer, MOTECH_INSET_BACK);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_CLOSED);
    motech_installer_destroy(installer);
}

static void tells_a_folder_that_cannot_be_read(void) {
    MoTechInstallerConfig config = fresh();
    static const MoTechInstallerPlace gone[] = {{"Gone", "user/gone"}};
    config.places = gone;
    MoTechInstaller *installer = opened(&config);
    CHECK(shows(installer, "This folder cannot be read"));
    click(installer, 0);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_BROWSE);
    motech_installer_destroy(installer);
}

static void reads_a_rom_in_pieces(void) {
    const MoTechInstallerConfig config = fresh();
    memset(g_big, 'b', sizeof g_big);
    g_editions[US].edition.parts[0] = part_of(g_big, sizeof g_big);
    CHECK_EQ(memfs_put(&g_fs, "user/roms/big.rom", g_big, sizeof g_big, false), MOTECH_OK);
    MoTechInstaller *installer = opened(&config);
    mark(installer, "big.rom");
    click(installer, 0);
    CHECK_EQ(motech_installer_step(installer), MOTECH_OK);
    CHECK_EQ(motech_installer_step(installer), MOTECH_OK);
    CHECK_EQ(g_lent, 1);
    CHECK(shows(installer, "Reading big.rom") && shows(installer, "Reading"));
    press(installer, MOTECH_INSET_ACCEPT);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_BROWSE);
    CHECK_EQ(g_lent, 0);
    check_marked(installer);
    CHECK_EQ(rom_of(installer, 0).edition, &g_editions[US]);
    motech_installer_destroy(installer);
}

static void a_destroy_in_the_middle_leaves_nothing(void) {
    const MoTechInstallerConfig config = fresh();
    MoTechInstaller *installer = opened(&config);
    mark(installer, "b-us.rom");
    check_marked(installer);
    click(installer, 0);
    CHECK_EQ(motech_installer_step(installer), MOTECH_OK);
    CHECK(g_lent == 1 && g_working == 1);
    motech_installer_destroy(installer);
    motech_installer_destroy(nullptr);
    CHECK(g_lent == 0 && g_working == 0);
    CHECK_EQ(memfs_kind(&g_fs, "user/games"), MOTECH_FS_MISSING);
    CHECK_EQ(memfs_kind(&g_fs, "user/installs/stage/quest.us"), MOTECH_FS_MISSING);
}

static void the_pointer_moves_scrolls_and_never_hits_an_old_picture(void) {
    const MoTechInstallerConfig config = fresh();
    for (int i = 0; i < 12; i++) {
        char name[MEMFS_PATH];
        test_format(name, sizeof name, "c%02d.rom", i);
        put_rom(name, "x");
    }
    MoTechInstaller *installer = opened(&config);
    const MoTechInstallerPointer early = {MOTECH_INSTALLER_PRESS, 640.0f, 300.0f, 0};
    CHECK_EQ(motech_installer_pointer(installer, early), MOTECH_OK);
    CHECK_EQ(motech_installer_rom_count(installer), 0u);
    (void)frame_of(installer);
    CHECK_EQ(motech_installer_pointer(installer, early), MOTECH_OK);
    CHECK_EQ(motech_installer_pointer(installer, early), MOTECH_OK);
    CHECK_EQ(motech_installer_rom_count(installer), 1u);
    CHECK(!shows(installer, "c11.rom"));
    const MoTechInstallerPointer wheel = {MOTECH_INSTALLER_WHEEL, 0.0f, 0.0f, 20};
    CHECK_EQ(motech_installer_pointer(installer, wheel), MOTECH_OK);
    CHECK(shows(installer, "c11.rom"));
    const MoTechInstallerPointer over = {MOTECH_INSTALLER_POINT, 640.0f, 300.0f, 0};
    CHECK_EQ(motech_installer_pointer(installer, over), MOTECH_OK);
    CHECK_EQ(motech_installer_rom_count(installer), 1u);
    motech_installer_destroy(installer);
}

/* A phone turned from portrait to landscape, to reverse landscape, to reverse portrait and back.
 * A half turn keeps the size of the surface. */
static const float k_turns[][2] = {{1080, 2400}, {2400, 1080}, {2400, 1080},
                                   {1080, 2400}, {2400, 1080}, {1080, 2400}};
enum { TURNS = sizeof k_turns / sizeof k_turns[0] };

static bool inside(MoTechRect r, float width, float height) {
    return r.x >= 0.0f && r.y >= 0.0f && r.x + r.w <= width && r.y + r.h <= height;
}

static bool apart(MoTechRect a, MoTechRect b) {
    bool beside = a.x + a.w <= b.x || b.x + b.w <= a.x;
    return beside || a.y + a.h <= b.y || b.y + b.h <= a.y;
}

/* Where a line stands on the surface. */
static MoTechRect box_of(const MoTechExtractLine *line) {
    float text = 0.0f;
    MoTechExtractPlacement placed = {0};
    CHECK_EQ(motech_font_measure(line->text, line->size, &text), MOTECH_OK);
    CHECK_EQ(motech_extract_line_place(line, text, &placed), MOTECH_OK);
    return (MoTechRect){placed.pen_x, line->baseline_y - line->size, text, line->size};
}

static bool within(MoTechRect outer, MoTechRect r) {
    bool across = r.x >= outer.x - 0.01f && r.x + r.w <= outer.x + outer.w + 0.01f;
    return across && r.y >= outer.y - 0.01f && r.y + r.h <= outer.y + outer.h + 0.01f;
}

static const MoTechExtractLine *line_of(const MoTechInsetFrame *frame, const char *text) {
    for (size_t i = 0; i < frame->line_count; i++) {
        if (test_same_text(frame->lines[i].text, text)) {
            return &frame->lines[i];
        }
    }
    return nullptr;
}

/* Every size of a turn has a short side of 1080, which is 1.5 times the 720 of the design. */
constexpr float TURN_SCALE = 1.5f;

/* Draws at a size and checks that nothing is cut off, overlaps or stays at an old size. */
static MoTechInsetFrame *turned_to(MoTechInstaller *installer, size_t turn) {
    static MoTechInsetFrame frame;
    float width = k_turns[turn][0];
    float height = k_turns[turn][1];
    CHECK_EQ(motech_installer_frame(installer, width, height, &frame), MOTECH_OK);
    CHECK(frame.fills[0].rect.w == width && frame.fills[0].rect.h == height);
    CHECK(inside(frame.panel, width, height));
    CHECK_NEAR(frame.panel.x * 2 + frame.panel.w, width, 0.01);
    CHECK_NEAR(frame.panel.y * 2 + frame.panel.h, height, 0.01);
    for (size_t i = 1; i < frame.fill_count; i++) {
        CHECK(within(frame.panel, frame.fills[i].rect));
    }
    for (size_t i = 0; i < frame.hit_count; i++) {
        CHECK(within(frame.panel, frame.hits[i].rect));
        for (size_t k = 0; k < i; k++) {
            CHECK(apart(frame.hits[i].rect, frame.hits[k].rect));
        }
    }
    for (size_t i = 0; i < frame.line_count; i++) {
        MoTechRect box = box_of(&frame.lines[i]);
        CHECK(within(frame.panel, box));
        for (size_t k = 0; k < i; k++) {
            CHECK(apart(box, box_of(&frame.lines[k])));
        }
    }
    for (size_t i = 0; i < MOTECH_EXTRACT_WORDMARK_PARTS; i++) {
        CHECK(within(frame.panel, frame.wordmark[i].dst));
    }
    return &frame;
}

/* Turns through every size. The words stand whole and at one size in each of them. */
static void check_turns(MoTechInstaller *installer, const char *title, const char *button) {
    for (size_t turn = 0; turn < TURNS; turn++) {
        const MoTechInsetFrame *frame = turned_to(installer, turn);
        const MoTechExtractLine *head = line_of(frame, title);
        const MoTechExtractLine *word = line_of(frame, button);
        CHECK(head != nullptr && word != nullptr);
        if (head != nullptr && word != nullptr) {
            CHECK_NEAR(head->size, 32.0f * TURN_SCALE, 0.01);
            CHECK_NEAR(word->size, 20.0f * TURN_SCALE, 0.01);
        }
    }
}

static MoTechRect row_place(const MoTechInsetFrame *frame, size_t index) {
    for (size_t i = 0; i < frame->hit_count; i++) {
        if (frame->hits[i].target.part == MOTECH_INSET_ROW &&
            frame->hits[i].target.index == index) {
            return frame->hits[i].rect;
        }
    }
    CHECK(false);
    return (MoTechRect){0};
}

static void turns_in_the_middle_of_browsing(void) {
    const MoTechInstallerConfig config = fresh();
    for (int i = 0; i < 12; i++) {
        char name[MEMFS_PATH];
        test_format(name, sizeof name, "c%02d-a-rom-with-a-very-long-file-name-to-cut.rom", i);
        put_rom(name, "x");
    }
    MoTechInstaller *installer = opened(&config);
    (void)turned_to(installer, 0);
    const MoTechInstallerPointer wheel = {MOTECH_INSTALLER_WHEEL, 0.0f, 0.0f, 3};
    CHECK_EQ(motech_installer_pointer(installer, wheel), MOTECH_OK);
    check_turns(installer, "Add Content", "Check marked files");
    for (size_t turn = 0; turn < TURNS; turn++) {
        const MoTechInsetFrame *frame = turned_to(installer, turn);
        /* the scroll stays, and the row under the pointer is the one this picture shows */
        MoTechRect row = row_place(frame, 5);
        const MoTechInstallerPointer press_row = {MOTECH_INSTALLER_PRESS, row.x + row.w / 2.0f,
                                                  row.y + row.h / 2.0f, 0};
        size_t marked = motech_installer_rom_count(installer);
        CHECK_EQ(motech_installer_pointer(installer, press_row), MOTECH_OK);
        CHECK_EQ(motech_installer_rom_count(installer), marked == 0 ? 1u : 0u);
    }
    motech_installer_destroy(installer);
}

/* A press where a button was before a turn hits nothing after it. */
static void a_turn_leaves_no_old_place(void) {
    const MoTechInstallerConfig config = fresh();
    MoTechInstaller *installer = opened(&config);
    mark(installer, "b-us.rom");
    const MoTechInsetFrame *frame = turned_to(installer, 0);
    CHECK(frame->hit_count > 0);
    MoTechRect old = frame->hits[frame->hit_count - 1].rect;
    float x = old.x + old.w / 2.0f;
    float y = old.y + old.h / 2.0f;
    frame = turned_to(installer, 1);
    CHECK_EQ(motech_inset_hit(frame, x, y).part, MOTECH_INSET_NOTHING);
    const MoTechInstallerPointer stale = {MOTECH_INSTALLER_PRESS, x, y, 0};
    CHECK_EQ(motech_installer_pointer(installer, stale), MOTECH_OK);
    CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_BROWSE);
    motech_installer_destroy(installer);
}

static void turns_in_the_middle_of_an_install(void) {
    const MoTechInstallerConfig config = fresh();
    MoTechInstaller *installer = opened(&config);
    mark(installer, "b-us.rom");
    check_marked(installer);
    check_turns(installer, "Choose What to Install", "Install");
    click(installer, 0);
    CHECK_EQ(motech_installer_step(installer), MOTECH_OK);
    check_turns(installer, "Installing", "Cancel");
    for (size_t turn = 0; turn < TURNS; turn++) {
        (void)turned_to(installer, turn);
        CHECK_EQ(motech_installer_phase(installer), MOTECH_INSTALLER_RUN);
        CHECK(g_lent == 1 && g_working == 1); /* a turn restarts nothing */
    }
    work(installer);
    CHECK_EQ(motech_installer_totals(installer).added, 1u);
    check_turns(installer, "Done", "Add more");
    motech_installer_destroy(installer);
}

static void refuses_a_broken_contract(void) {
    const MoTechInstallerConfig sound = fresh();
    MoTechInstaller *installer = nullptr;
    MoTechInstallerConfig bad[7] = {sound, sound, sound, sound, sound, sound, sound};
    bad[5].release = nullptr;
    bad[6].release = "";
    bad[0].edition_count = 0;
    bad[1].host.step = nullptr;
    bad[2].places = nullptr;
    bad[3].store.root = "";
    static const char *const empty[] = {""};
    bad[4].endings = empty;
    bad[4].ending_count = 1;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_installer_create(&bad[i], &installer), MOTECH_ERR_CONTRACT);
    }
    g_editions[EU].edition.parts[0] = g_editions[US].edition.parts[0];
    CHECK_EQ(motech_installer_create(&sound, &installer), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_installer_create(nullptr, &installer), MOTECH_ERR_INVALID);
    CHECK(installer == nullptr);
    CHECK_EQ(motech_installer_step(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_installer_phase(nullptr), MOTECH_INSTALLER_CLOSED);
    CHECK(!motech_installer_busy(nullptr));
    CHECK_EQ(motech_installer_mark(nullptr, "x"), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    memfs_init(&g_fs);
    installs_every_marked_edition_into_one_pack();
    skips_what_is_installed_until_it_is_chosen();
    tells_a_revision_and_a_repair();
    judges_files_that_cannot_be_installed();
    asks_for_every_rom_of_a_set();
    a_cancel_keeps_the_pack_and_stops_the_rest();
    a_full_disk_keeps_the_pack();
    asks_for_room_before_it_starts();
    tells_a_broken_extraction_and_a_file_that_waits();
    browses_places_and_folders();
    tells_a_folder_that_cannot_be_read();
    reads_a_rom_in_pieces();
    a_destroy_in_the_middle_leaves_nothing();
    the_pointer_moves_scrolls_and_never_hits_an_old_picture();
    turns_in_the_middle_of_browsing();
    a_turn_leaves_no_old_place();
    turns_in_the_middle_of_an_install();
    refuses_a_broken_contract();
    memfs_free(&g_fs);
    return test_finish();
}
