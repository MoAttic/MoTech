/* The headers of music files: sound ones, broken ones, cut ones and random damage. */
#include "motech/music_meta.h"

#include "check.h"
#include "motech/rng.h"
#include "music_files.h"

static int read_file(const TestFile *file, MoTechMusicMeta *out) {
    return motech_music_meta_read(file->bytes, file->size, out);
}

/* The loop that the comments of a song of 1000 frames give. */
static MoTechMusicLoop loop_of(const char *lines) {
    const TestFile file = ogg_song(lines, 1000);
    MoTechMusicMeta meta = {0};
    CHECK_EQ(read_file(&file, &meta), MOTECH_OK);
    CHECK_EQ(meta.sample_rate, 44100u);
    CHECK_EQ(meta.channels, 2u);
    CHECK_EQ(meta.frames, 1000u);
    return meta.tagged;
}

static void check_loop(MoTechMusicLoop loop, size_t start, size_t end) {
    CHECK(loop.loop);
    CHECK_EQ(loop.start, start);
    CHECK_EQ(loop.end, end);
}

static void check_no_loop(MoTechMusicLoop loop) {
    CHECK(!loop.loop);
    CHECK_EQ(loop.start, 0u);
    CHECK_EQ(loop.end, 0u);
}

static void test_ogg_tags(void) {
    check_loop(loop_of("LOOPSTART=100\nLOOPEND=900"), 100, 900);
    check_loop(loop_of("LOOPSTART=100\nLOOPLENGTH=300"), 100, 400);
    check_loop(loop_of("LOOPSTART=100"), 100, MOTECH_MUSIC_TO_END);
    check_loop(loop_of("LOOPEND=900"), 0, 900);
    check_loop(loop_of("LOOPLENGTH=300"), 0, 300);
    check_loop(loop_of("title=x\nloopstart=5\nLoopEnd=6\nARTIST=y"), 5, 6);
    check_loop(loop_of("LOOPEND=900\nLOOPLENGTH=1\nLOOPSTART=100"), 100, 900);
    check_loop(loop_of("LOOPSTART=1\nLOOPSTART=2"), 1, MOTECH_MUSIC_TO_END);
    check_loop(loop_of("LOOPSTART=0000000000000000007"), 7, MOTECH_MUSIC_TO_END);
    /* A length that no count holds ends at the end */
    check_loop(loop_of("LOOPSTART=9\nLOOPLENGTH=18446744073709551615"), 9, MOTECH_MUSIC_TO_END);
    check_no_loop(loop_of(""));
    check_no_loop(loop_of("TITLE=no loop\nXLOOPSTART=5\nLOOPSTARTS=5\nLOOPSTART"));
}

static void test_ogg_bad_tags(void) {
    static const char *const lines[] = {
        "LOOPSTART=",
        "LOOPSTART=-1",
        "LOOPSTART= 1",
        "LOOPSTART=1.5",
        "LOOPSTART=1s\nLOOPEND=9",
        "LOOPSTART=5\nLOOPEND=x",
        "LOOPSTART=900\nLOOPEND=100",
        "LOOPSTART=100\nLOOPEND=100",
        "LOOPSTART=100\nLOOPLENGTH=0",
        "LOOPEND=0",
        "LOOPSTART=99999999999999999999",
        "LOOPSTART=000000000000000000000000000000000000000000000000000000000001",
    };
    for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) {
        check_no_loop(loop_of(lines[i]));
    }
}

/* A picture among the comments spans pages, and another stream stands between them. */
static void test_ogg_pages(void) {
    char lines[1400] = "COVER=";
    memset(lines + 6, 'A', 1294);
    test_append(lines, sizeof lines, "\nLOOPSTART=12\nLOOPEND=34");
    const TestFile format = vorbis_format();
    const TestFile comments = vorbis_comments(lines);
    for (uint32_t gap = 1; gap <= 2; gap++) {
        TestFile file = {0};
        ogg_page(&file, (TestPage){.flags = 2, .serial = 7}, format.bytes, format.size);
        ogg_page(&file, (TestPage){.flags = 2, .serial = 8}, format.bytes, format.size);
        ogg_page(&file, (TestPage){.granule = NO_GRANULE, .serial = 7, .number = 1, .more = true},
                 comments.bytes, 1020);
        ogg_page(&file, (TestPage){.serial = 8, .number = 1, .granule = 5}, comments.bytes, 9);
        ogg_page(&file, (TestPage){.flags = 1, .serial = 7, .number = 1 + gap},
                 comments.bytes + 1020, comments.size - 1020);
        ogg_page(&file, (TestPage){.granule = 50, .serial = 7, .number = 3}, comments.bytes, 9);
        ogg_page(&file, (TestPage){.granule = NO_GRANULE, .serial = 7, .number = 4}, comments.bytes,
                 9);
        ogg_page(&file, (TestPage){.granule = 99, .serial = 8, .number = 2}, comments.bytes, 9);
        MoTechMusicMeta meta = {0};
        if (gap == 2) { /* a page of the comments is lost */
            CHECK_EQ(read_file(&file, &meta), MOTECH_ERR_FORMAT);
            continue;
        }
        CHECK_EQ(read_file(&file, &meta), MOTECH_OK);
        check_loop(meta.tagged, 12, 34);
        CHECK_EQ(meta.frames, 50u);
    }
}

/* Every byte that the reader needs, damaged one at a time. */
static void test_ogg_broken(void) {
    const TestFile sound = ogg_song("LOOPSTART=1", 10);
    const size_t packet = PAGE_HEAD + 1;
    const size_t second = packet + 30;
    const size_t places[] = {0,           4,           packet,      packet + 1,
                             packet + 7,  packet + 29, second,      second + 4,
                             second + 18, second + 28, second + 29, second + 35};
    for (size_t i = 0; i < sizeof places / sizeof places[0]; i++) {
        TestFile file = sound;
        file.bytes[places[i]] ^= 0x41;
        MoTechMusicMeta meta = {.frames = 77};
        CHECK_EQ(read_file(&file, &meta), MOTECH_ERR_FORMAT);
        CHECK_EQ(meta.frames, 77u);
    }
    TestFile file = sound;
    file.bytes[second + 5] = 1; /* goes on with a packet that has ended */
    MoTechMusicMeta meta = {0};
    CHECK_EQ(read_file(&file, &meta), MOTECH_ERR_FORMAT);
    file = sound;
    file.bytes[packet + 11] = 0; /* no channels */
    CHECK_EQ(read_file(&file, &meta), MOTECH_ERR_FORMAT);
}

static void test_wav(void) {
    const TestLoop loops[] = {{1, 1, 2}, {0, 9, 3}, {0, 10, 99}, {0, 20, 30}};
    TestFile file = wav_song(loops, 4, 200);
    MoTechMusicMeta meta = {0};
    CHECK_EQ(read_file(&file, &meta), MOTECH_OK);
    CHECK_EQ(meta.sample_rate, 22050u);
    CHECK_EQ(meta.channels, 2u);
    CHECK_EQ(meta.frames, 200u);
    check_loop(meta.tagged, 10, 100); /* the last frame is part of the loop */
    CHECK_EQ(read_file(&(TestFile){0}, &meta), MOTECH_ERR_FORMAT);

    file = wav_song(loops, 2, 200);
    CHECK_EQ(read_file(&file, &meta), MOTECH_OK);
    check_no_loop(meta.tagged);
    file = wav_song(nullptr, 0, 200);
    CHECK_EQ(read_file(&file, &meta), MOTECH_OK);
    check_no_loop(meta.tagged);
    const TestLoop endless = {0, 5, UINT32_MAX};
    file = wav_song(&endless, 1, 200);
    CHECK_EQ(read_file(&file, &meta), MOTECH_OK);
    CHECK(meta.tagged.loop && meta.tagged.start == 5 && meta.tagged.end >= UINT32_MAX);

    /* The count says more loops than the chunk holds */
    file = wav_song(loops, 1, 200);
    file.bytes[file.size - 24 - 8] = 0xff;
    CHECK_EQ(read_file(&file, &meta), MOTECH_OK);
    check_no_loop(meta.tagged);

    /* A chunk of odd size before the format, as a music program writes it */
    const TestFile plain = wav_song(loops + 2, 1, 200);
    const TestFile note = {.bytes = "abc", .size = 3};
    file = (TestFile){0};
    file_add(&file, plain.bytes, 12);
    wav_chunk(&file, "note", &note);
    file_add(&file, plain.bytes + 12, plain.size - 12);
    CHECK_EQ(read_file(&file, &meta), MOTECH_OK);
    check_loop(meta.tagged, 10, 100);
    CHECK_EQ(meta.frames, 200u);
}

static void test_wav_broken(void) {
    const TestLoop loop = {0, 10, 99};
    const TestFile sound = wav_song(&loop, 1, 200);
    /* the form, the format tag, the channels, the rate, the block and the samples tag */
    const struct {
        size_t at, count;
    } holes[] = {{8, 4}, {12, 4}, {22, 2}, {24, 4}, {32, 2}, {36, 4}};
    for (size_t i = 0; i < sizeof holes / sizeof holes[0]; i++) {
        TestFile file = sound;
        memset(file.bytes + holes[i].at, 0, holes[i].count);
        MoTechMusicMeta meta = {0};
        CHECK_EQ(read_file(&file, &meta), MOTECH_ERR_FORMAT);
    }
    TestFile file = sound;
    MoTechMusicMeta meta = {0};
    file.bytes[20] = 2; /* a packed codec */
    CHECK_EQ(read_file(&file, &meta), MOTECH_OK);
    CHECK_EQ(meta.frames, 0u);
    file = sound;
    file.size = 44 + 41; /* ends inside the samples */
    CHECK_EQ(read_file(&file, &meta), MOTECH_OK);
    CHECK_EQ(meta.frames, 10u);
    check_no_loop(meta.tagged);
}

/* Reads a copy that ends where the heap block ends, so the sanitizer sees a read past it. */
static int read_exact(const unsigned char *bytes, size_t size, MoTechMusicMeta *out) {
    unsigned char *copy = malloc(size + 1);
    CHECK(copy != nullptr);
    if (copy == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    memcpy(copy + 1, bytes, size);
    const int status = motech_music_meta_read(copy + 1, size, out);
    free(copy);
    return status;
}

/* What every file that was read must hold, and that its loop fits a track. */
static void check_meta(const MoTechMusicMeta *meta) {
    MoTechMusicLoop loop = {0};
    CHECK(meta->sample_rate > 0 && meta->channels > 0);
    CHECK(meta->tagged.loop ? meta->tagged.start < meta->tagged.end : meta->tagged.end == 0);
    CHECK_EQ(motech_music_meta_loop(meta, 64, true, &loop), MOTECH_OK);
    CHECK(loop.loop && loop.start < loop.end && loop.end <= 64);
}

static void test_cut_and_damaged(void) {
    const TestLoop loop = {0, 3, 9};
    const TestFile files[] = {ogg_song("TITLE=x\nLOOPSTART=3\nLOOPLENGTH=9", 64),
                              wav_song(&loop, 1, 16)};
    MoTechRng rng;
    motech_rng_seed(&rng, 1, motech_rng_key("damage"));
    for (size_t i = 0; i < 2; i++) {
        const size_t whole = files[i].size;
        CHECK(whole > 0);
        for (size_t size = 0; size < files[i].size; size++) {
            MoTechMusicMeta meta = {0};
            const int status = read_exact(files[i].bytes, size, &meta);
            CHECK(status == MOTECH_OK || status == MOTECH_ERR_FORMAT);
            if (status == MOTECH_OK) {
                check_meta(&meta);
            }
        }
        for (size_t round = 0; whole > 0 && round < 3000; round++) {
            TestFile file;
            file.size = whole;
            memcpy(file.bytes, files[i].bytes, whole);
            const uint32_t hits = 1 + motech_rng_next_u32(&rng) % 4;
            for (uint32_t hit = 0; hit < hits; hit++) {
                const uint32_t draw = motech_rng_next_u32(&rng);
                file.bytes[(draw >> 8) % whole] = (unsigned char)(draw & 0xff);
            }
            MoTechMusicMeta meta = {0};
            if (read_exact(file.bytes, file.size, &meta) == MOTECH_OK) {
                check_meta(&meta);
            }
        }
    }
}

static void test_settle(void) {
    MoTechMusicLoop out = {0};
    MoTechMusicMeta meta = {.sample_rate = 1, .channels = 1, .tagged = {true, 10, 500}};
    CHECK_EQ(motech_music_meta_loop(&meta, 1000, true, &out), MOTECH_OK);
    check_loop(out, 10, 500);
    CHECK_EQ(motech_music_meta_loop(&meta, 400, true, &out), MOTECH_OK);
    check_loop(out, 10, 400); /* the end is clamped */
    CHECK_EQ(motech_music_meta_loop(&meta, 10, true, &out), MOTECH_OK);
    check_loop(out, 0, 10); /* nothing is left, so the whole song repeats */
    CHECK_EQ(motech_music_meta_loop(&meta, 1000, false, &out), MOTECH_OK);
    check_no_loop(out); /* a stinger plays once, whatever its tags say */
    CHECK_EQ(motech_music_meta_loop(nullptr, 1000, true, &out), MOTECH_OK);
    check_loop(out, 0, 1000);
    meta.tagged = (MoTechMusicLoop){0};
    CHECK_EQ(motech_music_meta_loop(&meta, 1000, true, &out), MOTECH_OK);
    check_loop(out, 0, 1000);
    CHECK_EQ(motech_music_meta_loop(&meta, 0, true, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_meta_loop(&meta, 1, true, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_loop_settle(nullptr, 1, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_meta_read(nullptr, 1, &meta), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_meta_read("x", 1, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_meta_read("MThd\0\0\0\6", 8, &meta), MOTECH_ERR_FORMAT);
}

int main(void) {
    test_begin();
    test_ogg_tags();
    test_ogg_bad_tags();
    test_ogg_pages();
    test_ogg_broken();
    test_wav();
    test_wav_broken();
    test_cut_and_damaged();
    test_settle();
    return test_finish();
}
