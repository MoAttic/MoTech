/* The music cues of layered packs, from the document to the transport. */
#include "motech/music_catalog.h"

#include "check.h"
#include "memfs.h"
#include "music_files.h"

#define ROOT "game"
#define DOC(cues) "{\"schema\":\"motech.music/1\",\"cues\":{" cues "}}"
#define CUE(name, tracks, pick, more)                                                              \
    "\"" name "\":{\"tracks\":[" tracks "],\"pick\":\"" pick                                       \
    "\",\"loop\":true,\"transition\":\"crossfade\",\"fade_ms\":100,\"gain\":0.5" more "}"
#define ABC "\"music/a.ogg\",\"music/b.ogg\",\"music/c.ogg\""

static MemFs g_fs;
static MoTechVfs *g_vfs;
static MoTechMusicCatalog *g_catalog;
static MoTechPackFault g_fault;
static MoTechRng g_rng;

static void add_song(const char *path) {
    const TestFile song = ogg_song("LOOPSTART=10\nLOOPEND=90", 100);
    memfs_bytes(&g_fs, ROOT, path, song.bytes, song.size);
}

/* A base and two mods, the second over the first. Songs a, b and c are in the base. */
static void start(const char *base) {
    static const char *const mods[] = {"low", "high"};
    memfs_init(&g_fs);
    add_song("base/music/a.ogg");
    add_song("base/music/b.ogg");
    add_song("base/music/c.ogg");
    memfs_text(&g_fs, ROOT, "mods/low/data/note.txt", "low");
    memfs_text(&g_fs, ROOT, "mods/high/data/note.txt", "high");
    if (base != nullptr) {
        memfs_text(&g_fs, ROOT, "base/data/music.json", base);
    }
    g_vfs = motech_vfs_create();
    CHECK(g_vfs != nullptr);
    motech_vfs_set_fs(g_vfs, &g_fs.api);
    CHECK_EQ(motech_vfs_mount(g_vfs, ROOT, mods, 2), MOTECH_OK);
    motech_rng_seed(&g_rng, 1, motech_rng_key("music"));
}

static int load(void) {
    g_fault = (MoTechPackFault){0};
    motech_music_catalog_destroy(g_catalog);
    g_catalog = nullptr;
    return motech_music_catalog_load(g_vfs, &g_catalog, &g_fault);
}

static void stop(void) {
    motech_music_catalog_destroy(g_catalog);
    g_catalog = nullptr;
    motech_vfs_destroy(g_vfs);
    g_vfs = nullptr;
    memfs_free(&g_fs);
}

static MoTechMusicChoice pick(const char *cue) {
    MoTechMusicChoice choice = {0};
    CHECK_EQ(motech_music_catalog_pick(g_catalog, cue, &g_rng, &choice), MOTECH_OK);
    return choice;
}

static void test_reads_cues(void) {
    start(DOC(
        CUE("menu", ABC, "first",
            "") ","
                "\"victory\":{\"tracks\":[\"music/b.ogg\"],\"pick\":\"sequence\",\"loop\":false,"
                "\"transition\":\"after_fade_out\",\"fade_ms\":0,\"gain\":1}," CUE(
                    "level/harbor", "\"music/c.ogg\"", "shuffle",
                    ",\"loop_start\":5,\"loop_end\":50,\"fallback\":\"menu\"")));
    CHECK_EQ(load(), MOTECH_OK);
    CHECK_STR(g_fault.text, "");
    CHECK_EQ(motech_music_catalog_count(g_catalog), 3u);
    CHECK(motech_music_catalog_at(g_catalog, 0) == motech_music_catalog_find(g_catalog, "menu"));
    CHECK(motech_music_catalog_at(g_catalog, 3) == nullptr);
    CHECK(motech_music_catalog_find(g_catalog, "level") == nullptr);
    const MoTechMusicCue *victory = motech_music_catalog_find(g_catalog, "victory");
    const MoTechMusicCue *level = motech_music_catalog_find(g_catalog, "level/harbor");
    CHECK(victory != nullptr && level != nullptr);
    if (victory != nullptr && level != nullptr) {
        CHECK_EQ(victory->pick, MOTECH_MUSIC_PICK_SEQUENCE);
        CHECK_EQ(victory->transition, MOTECH_MUSIC_AFTER_FADE_OUT);
        CHECK(!victory->loop && !victory->range.loop && victory->gain == 1.0f);
        CHECK_EQ(level->pick, MOTECH_MUSIC_PICK_SHUFFLE);
        CHECK_EQ(level->transition, MOTECH_MUSIC_CROSSFADE);
        CHECK(level->loop && level->range.loop && level->gain == 0.5f);
        CHECK_EQ(level->range.start, 5u);
        CHECK_EQ(level->range.end, 50u);
        CHECK_EQ(level->fade_ms, 100u);
        CHECK_STR(level->fallback, "menu");
        CHECK_EQ(level->track_count, 1u);
    }
    stop();
}

static void test_layers(void) {
    start(DOC(CUE("menu", ABC, "first", "") "," CUE("results", "\"music/b.ogg\"", "first", "")));
    memfs_text(&g_fs, ROOT, "mods/low/data/music.json",
               DOC(CUE("menu", "\"music/low.ogg\"", "first", "") "," CUE("extra", "\"music/c.ogg\"",
                                                                         "first", "")));
    memfs_text(&g_fs, ROOT, "mods/high/data/music.json",
               DOC(CUE("menu", "\"music/high.ogg\"", "first", "")));
    add_song("mods/low/music/low.ogg");
    add_song("mods/high/music/high.ogg");
    CHECK_EQ(load(), MOTECH_OK);
    CHECK_EQ(motech_music_catalog_count(g_catalog), 3u);
    const MoTechMusicChoice menu = pick("menu");
    CHECK_STR(menu.path, "music/high.ogg");
    CHECK_EQ(menu.layer, 2u);
    CHECK_EQ(menu.cue->layer, 2u);
    CHECK_EQ(menu.cue->track_count, 1u); /* the whole cue is replaced, not added to */
    CHECK(!menu.replaced);
    CHECK_STR(pick("results").path, "music/b.ogg");
    CHECK_STR(pick("extra").path, "music/c.ogg");
    stop();
}

/* Files alone replace songs: by path, by stem with another ending, and by the name of the cue. */
static void test_drop_ins(void) {
    start(
        DOC(CUE("menu", "\"music/a.ogg\",\"music/b.ogg\"", "sequence", ",\"loop_end\":50") "," CUE(
            "level/harbor", "\"music/b.ogg\",\"music/c.ogg\"", "sequence",
            "") "," CUE("a", "\"music/a.ogg\",\"music/c.ogg\"", "sequence",
                        "") "," CUE("old", "\"music/old.mid\",\"audio/old.wav\"", "sequence", "")));
    memfs_mid(&g_fs, ROOT, "base/music/old.mid");
    memfs_wav(&g_fs, ROOT, "base/audio/old.wav");
    memfs_wav(&g_fs, ROOT, "mods/low/music/a.wav");
    add_song("mods/high/music/level/harbor.ogg");
    memfs_wav(&g_fs, ROOT, "mods/high/music/old.wav");
    add_song("mods/high/music/old.ogg");
    memfs_wav(&g_fs, ROOT, "base/music/b.wav"); /* of the same layer, so it replaces nothing */
    CHECK_EQ(load(), MOTECH_OK);

    MoTechMusicChoice choice = pick("menu");
    CHECK_STR(choice.path, "music/a.wav");
    CHECK(choice.replaced);
    CHECK_EQ(choice.layer, 1u);
    MoTechMusicLoop loop = {0};
    CHECK_EQ(motech_music_choice_loop(&choice, nullptr, 100, &loop), MOTECH_OK);
    CHECK_EQ(loop.end, 100u); /* the range of the cue was for the old file */
    choice = pick("menu");
    CHECK_STR(choice.path, "music/b.ogg");
    CHECK(!choice.replaced);
    CHECK_EQ(motech_music_choice_loop(&choice, nullptr, 100, &loop), MOTECH_OK);
    CHECK_EQ(loop.end, 50u);

    choice = pick("level/harbor");
    CHECK_STR(choice.path, "music/level/harbor.ogg");
    CHECK_EQ(choice.cue->track_count, 1u);
    CHECK_EQ(choice.layer, 2u);
    /* The cue "a" lists a song of its own name, so only that song is replaced */
    CHECK_STR(pick("a").path, "music/a.wav");
    CHECK_STR(pick("a").path, "music/c.ogg");
    CHECK_STR(pick("old").path, "music/old.ogg"); /* .ogg goes before .wav in one layer */
    CHECK_STR(pick("old").path, "audio/old.wav");

    add_song("mods/high/music/b.ogg"); /* the same path in a higher layer */
    CHECK_EQ(load(), MOTECH_OK);
    (void)pick("menu");
    choice = pick("menu");
    CHECK_STR(choice.path, "music/b.ogg");
    CHECK(choice.replaced && choice.layer == 2);
    stop();
}

static void test_fallbacks(void) {
    start(DOC(
        CUE("arena/harbor/finale", "\"music/none.ogg\"", "first", ",\"fallback\":\"arena/finale\"") "," CUE(
            "arena/finale", "", "first",
            ",\"fallback\":\"arena\"") "," CUE("arena", "\"music/c.ogg\"", "first",
                                               "") "," CUE("lost", "\"music/none.ogg\"", "first",
                                                           "")));
    CHECK_EQ(load(), MOTECH_OK);
    const MoTechMusicChoice choice = pick("arena/harbor/finale");
    CHECK_STR(choice.path, "music/c.ogg");
    CHECK_STR(choice.cue->name, "arena");
    MoTechMusicChoice same = {0};
    CHECK_EQ(motech_music_catalog_pick(g_catalog, "lost", &g_rng, &same), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_music_catalog_pick(g_catalog, "arena/none", &g_rng, &same),
             MOTECH_ERR_NOT_FOUND);
    CHECK(same.cue == nullptr);
    add_song("mods/low/music/arena/finale.ogg");
    CHECK_EQ(load(), MOTECH_OK);
    CHECK_STR(pick("arena/harbor/finale").path, "music/arena/finale.ogg");
    stop();
}

/* Picks one of the songs a, b and c and returns its place. */
static size_t pick_place(const char *cue) {
    static const char *const paths[] = {"music/a.ogg", "music/b.ogg", "music/c.ogg"};
    const MoTechMusicChoice choice = pick(cue);
    for (size_t i = 0; i < 3; i++) {
        if (test_same_text(choice.path, paths[i])) {
            return i;
        }
    }
    CHECK_STR(choice.path, "one of a, b and c");
    return 0;
}

static void test_picks(void) {
    start(DOC(CUE("first", ABC, "first", "") "," CUE("random", ABC, "random", "") "," CUE(
        "shuffle", ABC, "shuffle", "") "," CUE("sequence", ABC, "sequence",
                                               "") "," CUE("two", "\"music/a.ogg\",\"music/b.ogg\"",
                                                           "shuffle", "")));
    CHECK_EQ(load(), MOTECH_OK);
    size_t drawn[3] = {0};
    size_t last = 3;
    size_t last_of_two = 3;
    for (size_t round = 0; round < 60; round++) {
        unsigned heard = 0;
        for (size_t i = 0; i < 3; i++) {
            CHECK_STR(pick("first").path, "music/a.ogg");
            CHECK_EQ(pick_place("sequence"), i);
            drawn[pick_place("random")]++;
            const size_t shuffled = pick_place("shuffle");
            CHECK(shuffled != last);
            last = shuffled;
            heard |= 1u << shuffled;
            const size_t of_two = pick_place("two");
            CHECK(of_two != last_of_two);
            last_of_two = of_two;
        }
        CHECK_EQ(heard, 7u); /* each song once in a round */
    }
    CHECK(drawn[0] > 30 && drawn[1] > 30 && drawn[2] > 30);

    MoTechMusicChoice choice = {0};
    CHECK_EQ(motech_music_catalog_pick(g_catalog, "first", nullptr, &choice), MOTECH_OK);
    CHECK_EQ(motech_music_catalog_pick(g_catalog, "sequence", nullptr, &choice), MOTECH_OK);
    CHECK_EQ(motech_music_catalog_pick(g_catalog, "random", nullptr, &choice), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_catalog_pick(g_catalog, "shuffle", nullptr, &choice), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_catalog_pick(nullptr, "first", &g_rng, &choice), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_catalog_pick(g_catalog, nullptr, &g_rng, &choice), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_catalog_pick(g_catalog, "first", &g_rng, nullptr), MOTECH_ERR_INVALID);
    stop();
}

static void test_refusals(void) {
#define A "\"music/a.ogg\""
#define RAW(body) DOC("\"x\":{" body "}")
#define RULES "\"transition\":\"crossfade\",\"fade_ms\":1,\"gain\":1"
#define WRONG(member) "layer base, cue x: " member " is missing or wrong"
    static const struct {
        const char *text, *why;
    } cases[] = {
        {DOC(CUE("Menu", A, "first", "")), "layer base: a cue has no lowercase name"},
        {DOC(CUE("a//b", A, "first", "")), "layer base: a cue has no lowercase name"},
        {DOC("\"x\":[]"), WRONG("a member")},
        {DOC(CUE("x", A, "first", ",\"mood\":1")), WRONG("a member")},
        {RAW("\"tracks\":[" A "],\"pick\":\"first\",\"loop\":true"), WRONG("a member")},
        {DOC(CUE("x", "", "first", "")), WRONG("tracks")},
        {DOC(CUE("x", "1", "first", "")), WRONG("tracks")},
        {DOC(CUE("x", "\"images/a.png\"", "first", "")), WRONG("tracks")},
        {DOC(CUE("x", "\"../music/a.ogg\"", "first", "")), WRONG("tracks")},
        {RAW("\"tracks\":1,\"pick\":\"first\",\"loop\":true," RULES), WRONG("tracks")},
        {DOC(CUE("x", A, "loudest", "")), WRONG("pick")},
        {RAW("\"tracks\":[" A "],\"pick\":\"first\",\"loop\":1," RULES), WRONG("loop")},
        {RAW("\"tracks\":[" A "],\"pick\":\"first\",\"loop\":true,\"transition\":\"cut\","
             "\"fade_ms\":1,\"gain\":1"),
         WRONG("transition")},
        {RAW("\"tracks\":[" A "],\"pick\":\"first\",\"loop\":true,\"transition\":\"crossfade\","
             "\"fade_ms\":60001,\"gain\":1"),
         WRONG("fade_ms")},
        {RAW("\"tracks\":[" A "],\"pick\":\"first\",\"loop\":true,\"transition\":\"crossfade\","
             "\"fade_ms\":1,\"gain\":0"),
         WRONG("gain")},
        {DOC(CUE("x", A, "first", ",\"loop_start\":-1")), WRONG("loop_start")},
        {DOC(CUE("x", A, "first", ",\"loop_start\":9,\"loop_end\":9")), WRONG("loop_end")},
        {RAW("\"tracks\":[" A "],\"pick\":\"first\",\"loop\":false,\"loop_end\":9," RULES),
         WRONG("loop_start")},
        {DOC(CUE("x", A, "first", ",\"fallback\":\"X\"")), WRONG("fallback")},
        {DOC(CUE("x", A, "first", ",\"fallback\":\"y\"")),
         "cue x falls back to y, which no layer has"},
        {DOC(CUE("x", A, "first", ",\"fallback\":\"x\"")), "cue x falls back in a circle"},
        {DOC(CUE("x", A, "first", ",\"fallback\":\"y\"") "," CUE("y", "", "first",
                                                                 ",\"fallback\":\"x\"")),
         "cue x falls back in a circle"},
        {"{\"schema\":\"motech.music/1\",\"cues\":[]}",
         "layer base: not the members of a motech.music/1 document"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        start(cases[i].text);
        CHECK_EQ(load(), MOTECH_ERR_FORMAT);
        CHECK(g_catalog == nullptr);
        CHECK_STR(g_fault.text, cases[i].why);
        stop();
    }
    start("{\"schema\":\"motech.music/2\",\"cues\":{}}");
    CHECK_EQ(load(), MOTECH_ERR_VERSION);
    stop();
    start("{\"schema\":");
    CHECK_EQ(load(), MOTECH_ERR_FORMAT);
    CHECK_STR(g_fault.text, "layer base: cannot read data/music.json");
    stop();
    start(nullptr);
    CHECK_EQ(load(), MOTECH_ERR_NOT_FOUND);
    CHECK_STR(g_fault.text, "no layer has data/music.json");
    CHECK_EQ(motech_music_catalog_load(nullptr, &g_catalog, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_catalog_load(g_vfs, nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_catalog_load(g_vfs, &g_catalog, nullptr), MOTECH_ERR_NOT_FOUND);
    /* A broken document of a mod refuses the load as well */
    memfs_text(&g_fs, ROOT, "base/data/music.json", DOC(CUE("x", A, "first", "")));
    memfs_text(&g_fs, ROOT, "mods/low/data/music.json", DOC(CUE("x", A, "loudest", "")));
    CHECK_EQ(load(), MOTECH_ERR_FORMAT);
    CHECK_STR(g_fault.text, "layer low, cue x: pick is missing or wrong");
    stop();
}

/* The songs of the transport test. The level is what one frame of a song adds. */
static int16_t g_samples[2][100];
static MoTechPcm g_songs[2] = {{g_samples[0], 100, 1, 8000}, {g_samples[1], 100, 1, 8000}};

/* Mixes some frames and returns the last one. */
static int32_t play_frames(MoTechMusic *music, size_t frames) {
    static int32_t sum[4096];
    memset(sum, 0, sizeof sum);
    CHECK_EQ(motech_music_mix(music, sum, frames, 1.0f), (int)frames);
    return sum[frames * 2 - 1];
}

/* Makes the track of a picked song as a game does: read, tell the loop, start at the frame. */
static MoTechMusicTrack track_of(const MoTechMusicChoice *choice, const MoTechPcm *pcm,
                                 size_t start_frame) {
    void *data = nullptr;
    size_t size = 0;
    CHECK_EQ(motech_vfs_read(g_vfs, choice->path, &data, &size), MOTECH_OK);
    MoTechMusicMeta meta = {0};
    CHECK_EQ(motech_music_meta_read(data, size, &meta), MOTECH_OK);
    motech_vfs_free(data);
    MoTechMusicLoop loop = {0};
    CHECK_EQ(motech_music_choice_loop(choice, &meta, pcm->frames, &loop), MOTECH_OK);
    return (MoTechMusicTrack){.pcm = pcm,
                              .loop_start = loop.start,
                              .loop_end = loop.end,
                              .loop = loop.loop,
                              .start_frame = start_frame};
}

static MoTechMusicContext context_of(const char *cue, const MoTechMusicChoice *choice) {
    MoTechMusicContext made = {0};
    test_format(made.cue, sizeof made.cue, "%s", cue);
    test_format(made.path, sizeof made.path, "%s", choice->path);
    return made;
}

/* A stinger over a level and back: the same song goes on at its saved frame. */
static void test_plays_and_comes_back(void) {
    start(DOC(CUE("level", ABC, "shuffle",
                  "") ","
                      "\"victory\":{\"tracks\":[\"music/b.ogg\"],\"pick\":\"first\",\"loop\":false,"
                      "\"transition\":\"after_fade_out\",\"fade_ms\":10,\"gain\":1}"));
    CHECK_EQ(load(), MOTECH_OK);
    for (size_t i = 0; i < 100; i++) {
        g_samples[0][i] = 8000;
        g_samples[1][i] = -4000;
    }
    MoTechMusic music = {0};
    MoTechMusicStack stack = {0};
    CHECK_EQ(motech_music_init(&music, 8000), MOTECH_OK);

    const MoTechMusicChoice level = pick("level");
    const MoTechMusicTrack song = track_of(&level, &g_songs[0], 0);
    CHECK(song.loop && song.loop_start == 10 && song.loop_end == 90);
    CHECK_EQ(motech_music_choice_play(&level, &music, &song), MOTECH_OK);
    const MoTechMusicContext first = context_of("level", &level);
    CHECK_EQ(motech_music_stack_push(&stack, &first, 0), MOTECH_OK);
    (void)play_frames(&music, 400);
    CHECK_EQ(motech_music_choice_play(&level, &music, &song), MOTECH_OK); /* asks every frame */
    const int32_t half = play_frames(&music, 405);
    CHECK_NEAR(half, 4000, 8); /* the gain of the cue is a half */
    const size_t left = motech_music_position(&music);

    const MoTechMusicChoice victory = pick("victory");
    const MoTechMusicTrack stinger = track_of(&victory, &g_songs[1], 0);
    CHECK(!stinger.loop && stinger.loop_end == 0);
    const MoTechMusicContext second = context_of("victory", &victory);
    CHECK_EQ(motech_music_stack_push(&stack, &second, left), MOTECH_OK);
    CHECK_EQ(motech_music_choice_play(&victory, &music, &stinger), MOTECH_OK);
    (void)play_frames(&music, 60);
    CHECK_EQ(motech_music_position(&music), 0u); /* waits until the old song is silent */
    (void)play_frames(&music, 400);
    CHECK(motech_music_current(&music) == nullptr); /* and plays once */

    MoTechMusicContext back = {0};
    MoTechMusicChoice again = {0};
    CHECK_EQ(motech_music_stack_pop(&stack, &back), MOTECH_OK);
    CHECK_EQ(motech_music_catalog_recall(g_catalog, back.cue, back.path, &again), MOTECH_OK);
    CHECK_STR(again.path, level.path);
    const MoTechMusicTrack rest = track_of(&again, &g_songs[0], back.start_frame);
    CHECK_EQ(motech_music_choice_play(&again, &music, &rest), MOTECH_OK);
    CHECK_EQ(motech_music_position(&music), left);

    CHECK_EQ(motech_music_catalog_recall(g_catalog, "level", "music/gone.ogg", &again),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_music_catalog_recall(g_catalog, "none", level.path, &again),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_music_catalog_recall(g_catalog, "level", nullptr, &again), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_choice_play(nullptr, &music, &rest), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_choice_play(&again, nullptr, &rest), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_choice_loop(nullptr, nullptr, 1, &(MoTechMusicLoop){0}),
             MOTECH_ERR_INVALID);
    stop();
}

/* A live song goes the same way, and keeps its own loops. */
static int render_level(void *self, const MoTechMusicBlock *block) {
    (void)self;
    for (size_t i = 0; i < block->frames * 2; i++) {
        block->stereo[i] = 1000;
    }
    return (int)block->frames;
}

static void test_plays_live_song(void) {
    start(DOC(CUE("menu", "\"music/live.mid\"", "first", "")));
    memfs_mid(&g_fs, ROOT, "base/music/live.mid");
    CHECK_EQ(load(), MOTECH_OK);
    const MoTechMusicSource source = {.table = MOTECH_TABLE_HEADER(MoTechMusicSource),
                                      .render = render_level};
    const MoTechMusicTrack track = {.source = &source};
    const MoTechMusicChoice choice = pick("menu");
    MoTechMusic music = {0};
    CHECK_EQ(motech_music_init(&music, 8000), MOTECH_OK);
    CHECK_EQ(motech_music_choice_play(&choice, &music, &track), MOTECH_OK);
    CHECK(motech_music_current_source(&music) == &source);
    const int32_t heard = play_frames(&music, 1600);
    CHECK_NEAR(heard, 500, 2);
    stop();
}

static void test_most_cues(void) {
    enum : size_t { ROOM = 200000 };
    char *text = malloc(ROOM);
    CHECK(text != nullptr);
    if (text == nullptr) {
        return;
    }
    size_t at = 0;
    for (size_t i = 0; i <= MOTECH_MUSIC_CUES_MAX; i++) {
        const int length = snprintf(text + at, ROOM - at,
                                    "%s\"c%zu\":{\"tracks\":[\"music/a.ogg\"],\"pick\":\"first\","
                                    "\"loop\":true," RULES "}",
                                    i == 0 ? "{\"schema\":\"motech.music/1\",\"cues\":{" : ",", i);
        CHECK(length > 0);
        at += length > 0 ? (size_t)length : 0;
    }
    CHECK(at + 3 < ROOM);
    memcpy(text + at, "}}", 3);
    start(text);
    CHECK_EQ(load(), MOTECH_ERR_FULL);
    stop();
    free(text);
}

int main(void) {
    test_begin();
    test_reads_cues();
    test_layers();
    test_drop_ins();
    test_fallbacks();
    test_picks();
    test_refusals();
    test_plays_and_comes_back();
    test_plays_live_song();
    test_most_cues();
    return test_finish();
}
