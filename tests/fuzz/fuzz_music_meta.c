#include "fuzz.h"
#include "motech/music_meta.h"

/* The reader of Ogg Vorbis and WAV headers, on any bytes. */

constexpr size_t SONG_FRAMES = 1000;

static const char *parse(const uint8_t *bytes, size_t size) {
    MoTechMusicMeta meta = {0};
    if (motech_music_meta_read(bytes, size, &meta) != MOTECH_OK) {
        return meta.sample_rate == 0 ? nullptr : "a refused file writes nothing";
    }
    if (meta.sample_rate == 0 || meta.channels == 0) {
        return "a song has a rate and channels";
    }
    if (meta.tagged.loop ? meta.tagged.start >= meta.tagged.end : meta.tagged.end != 0) {
        return "a tagged loop has a frame";
    }
    MoTechMusicLoop loop = {0};
    if (motech_music_meta_loop(&meta, SONG_FRAMES, true, &loop) != MOTECH_OK) {
        return "every song has a loop";
    }
    return loop.start < loop.end && loop.end <= SONG_FRAMES ? nullptr : "a loop fits its song";
}

static const MoTechFuzzParser PARSER = {.parse = parse};
const MoTechFuzzTarget motech_fuzz_target = {.parser = &PARSER};
