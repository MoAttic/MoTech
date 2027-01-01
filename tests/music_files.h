#ifndef MOTECH_TEST_MUSIC_FILES_H
#define MOTECH_TEST_MUSIC_FILES_H

#include "check.h"

/* Builds the headers of Ogg Vorbis and WAV files in memory. No sample in them is real. */
constexpr size_t FILE_CAP = 8192;
constexpr size_t PAGE_HEAD = 27;
constexpr uint64_t NO_GRANULE = UINT64_MAX;

typedef struct TestFile {
    unsigned char bytes[FILE_CAP];
    size_t size;
} TestFile;

static inline void file_add(TestFile *file, const void *data, size_t size) {
    CHECK(size <= FILE_CAP - file->size);
    if (size <= FILE_CAP - file->size) {
        memcpy(file->bytes + file->size, data, size);
        file->size += size;
    }
}

static inline void file_number(TestFile *file, uint64_t value, size_t bytes) {
    for (size_t i = 0; i < bytes; i++) {
        const unsigned char byte = (unsigned char)(value >> (8 * i) & 0xff);
        file_add(file, &byte, 1);
    }
}

/* One page. `split` bytes of the packet stand in it, and `more` tells that it goes on. */
typedef struct TestPage {
    unsigned flags;
    uint64_t granule;
    uint32_t serial, number;
    bool more;
} TestPage;

static inline void ogg_page(TestFile *file, TestPage page, const unsigned char *body, size_t size) {
    const size_t segments = page.more ? size / 255 : size / 255 + 1;
    file_add(file, "OggS", 4);
    file_number(file, 0, 1);
    file_number(file, page.flags, 1);
    file_number(file, page.granule, 8);
    file_number(file, page.serial, 4);
    file_number(file, page.number, 4);
    file_number(file, 0, 4); /* the checksum, which the reader leaves to the decoder */
    file_number(file, segments, 1);
    for (size_t i = 0; i < segments; i++) {
        file_number(file, i < size / 255 ? 255 : size % 255, 1);
    }
    file_add(file, body, size);
}

/* The first packet of a Vorbis stream, stereo at 44100 Hz. */
static inline TestFile vorbis_format(void) {
    TestFile packet = {0};
    file_add(&packet, "\1vorbis", 7);
    file_number(&packet, 0, 4);
    file_number(&packet, 2, 1);
    file_number(&packet, 44100, 4);
    file_number(&packet, 0, 8);
    file_number(&packet, 0, 4);
    file_number(&packet, 0xb8, 1);
    file_number(&packet, 1, 1);
    return packet;
}

/* The comment packet. The tags stand one to a line. */
static inline TestFile vorbis_comments(const char *lines) {
    TestFile packet = {0};
    uint32_t count = 0;
    for (const char *at = lines; *at != 0;
         at += strcspn(at, "\n") + (strchr(at, '\n') != nullptr)) {
        count++;
    }
    file_add(&packet, "\3vorbis", 7);
    file_number(&packet, 4, 4);
    file_add(&packet, "test", 4);
    file_number(&packet, count, 4);
    while (*lines != 0) {
        const size_t length = strcspn(lines, "\n");
        file_number(&packet, length, 4);
        file_add(&packet, lines, length);
        lines += length + (lines[length] == '\n' ? 1 : 0);
    }
    file_number(&packet, 1, 1);
    return packet;
}

/* A song of `frames` frames whose comments are these lines. */
static inline TestFile ogg_song(const char *lines, uint64_t frames) {
    const TestFile format = vorbis_format();
    const TestFile comments = vorbis_comments(lines);
    TestFile file = {0};
    ogg_page(&file, (TestPage){.flags = 2, .serial = 7}, format.bytes, format.size);
    ogg_page(&file, (TestPage){.serial = 7, .number = 1}, comments.bytes, comments.size);
    ogg_page(&file, (TestPage){.flags = 4, .granule = frames, .serial = 7, .number = 2},
             (const unsigned char *)"sound", 5);
    return file;
}

static inline void wav_chunk(TestFile *file, const char *tag, const TestFile *body) {
    file_add(file, tag, 4);
    file_number(file, body->size, 4);
    file_add(file, body->bytes, body->size);
    file_number(file, 0, body->size % 2);
}

/* One loop record of a sampler chunk. */
typedef struct TestLoop {
    uint32_t kind, start, last;
} TestLoop;

/* A stereo song of 16 bits whose sampler chunk holds the loops. Without one it has no such chunk.
 */
static inline TestFile wav_song(const TestLoop *loops, size_t count, size_t frames) {
    TestFile format = {0};
    file_number(&format, 1, 2);
    file_number(&format, 2, 2);
    file_number(&format, 22050, 4);
    file_number(&format, 88200, 4);
    file_number(&format, 4, 2);
    file_number(&format, 16, 2);
    TestFile sampler = {0};
    for (size_t i = 0; i < 7; i++) {
        file_number(&sampler, 0, 4);
    }
    file_number(&sampler, count, 4);
    file_number(&sampler, 0, 4);
    for (size_t i = 0; i < count; i++) {
        file_number(&sampler, i, 4);
        file_number(&sampler, loops[i].kind, 4);
        file_number(&sampler, loops[i].start, 4);
        file_number(&sampler, loops[i].last, 4);
        file_number(&sampler, 0, 8);
    }
    TestFile samples = {.size = frames * 4};
    TestFile file = {0};
    file_add(&file, "RIFF\0\0\0\0WAVE", 12);
    wav_chunk(&file, "fmt ", &format);
    wav_chunk(&file, "data", &samples);
    if (count > 0) {
        wav_chunk(&file, "smpl", &sampler);
    }
    return file;
}

#endif
