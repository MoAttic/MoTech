#ifndef MOTECH_MUSIC_META_H
#define MOTECH_MUSIC_META_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module What an Ogg Vorbis or a WAV file says about its song: the rate, the channels, the length
 * and the frames of its loop. It reads headers alone and decodes no sample, so a game keeps its own
 * decoder. Nothing here allocates, and no byte past the given size is read.
 */

/* The end of a loop that runs to the last frame, whatever the length of the song. */
constexpr size_t MOTECH_MUSIC_TO_END = SIZE_MAX;

/**
 * The loop of a song.
 * @behavior Repeats the frames from start up to and without end. Its fields fill those of a
 * MoTechMusicTrack as they are.
 * @invariant start is below end. Without loop both are 0.
 */
typedef struct MoTechMusicLoop {
    bool loop;
    size_t start;
    size_t end;
} MoTechMusicLoop;

/**
 * What a music file says about its song.
 * @behavior Holds the format, the count of frames and the loop that the file is tagged with.
 * @invariant sample_rate and channels are above 0. frames is 0 when the headers do not tell it. A
 * file without a usable loop tag has no loop in tagged. The end of tagged may lie past the song or
 * be MOTECH_MUSIC_TO_END, which motech_music_loop_settle resolves.
 */
typedef struct MoTechMusicMeta {
    uint32_t sample_rate;
    uint32_t channels;
    size_t frames;
    MoTechMusicLoop tagged;
} MoTechMusicMeta;

/**
 * Reads the headers of an Ogg Vorbis or a WAV file.
 * @behavior Takes the loop of an Ogg Vorbis file from its comments LOOPSTART, LOOPEND and
 * LOOPLENGTH, in any case. They count frames and LOOPEND is the first frame after the loop. A
 * missing LOOPSTART is 0, LOOPEND wins over LOOPLENGTH, and without both the loop runs to the end.
 * The loop of a WAV file is the first forward one of its smpl chunk. A file whose end is cut off
 * tells the frames that are left.
 * @invariant A tag that is no whole number, and a start at or past its end, leave the file without
 * a loop. Returns MOTECH_ERR_FORMAT for any other or a broken file and MOTECH_ERR_INVALID for a
 * null argument, and then writes nothing.
 */
[[nodiscard]] int motech_music_meta_read(const void *data, size_t size, MoTechMusicMeta *out);
/**
 * Fits a loop to the song it is played with.
 * @behavior Clamps the end to the frames of the song. A loop that has no frame left repeats the
 * whole song. One that asks for no loop plays the song once.
 * @invariant The result fits a MoTechMusicTrack of that many frames. Returns MOTECH_ERR_INVALID and
 * writes nothing for a null argument or a song of 0 frames.
 */
[[nodiscard]] int motech_music_loop_settle(const MoTechMusicLoop *asked, size_t frames,
                                           MoTechMusicLoop *out);
/**
 * Chooses the loop of a song from its file.
 * @behavior Takes the tagged loop of the file, or the whole song without one. With looped off it is
 * a stinger that plays once, whatever its tags say. frames is the count that the decoder gave.
 * @invariant A null meta is a file without tags. Otherwise as motech_music_loop_settle.
 */
[[nodiscard]] int motech_music_meta_loop(const MoTechMusicMeta *meta, size_t frames, bool looped,
                                         MoTechMusicLoop *out);

#endif
