#ifndef MOTECH_VOICE_RUN_H
#define MOTECH_VOICE_RUN_H

#include <stddef.h>
#include <stdint.h>

#include "motech/audio.h"
#include "motech/safety.h"

/**
 * @module The reader of a voice: a place in a sound that moves at any pitch, a curve between its
 * samples and a fast way over the frames in which nothing but the place changes. A mixer keeps the
 * fades, the releases and the voices themselves.
 */

/* The bits of a place under one whole source frame. */
constexpr unsigned MOTECH_VOICE_PLACE_BITS = 32;

/**
 * Where a voice reads its sound.
 * @behavior pos is the source frame in 32.32 fixed point and step is what one output frame adds.
 * @invariant pcm is playable and outlives the cursor. A loop has loop_start < loop_end, and
 * loop_end is not past the frames of the sound. Without a loop both are 0. The sound has fewer than
 * 2^31 frames.
 */
typedef struct MoTechVoiceCursor {
    const MoTechPcm *pcm;
    bool loop;
    size_t loop_start, loop_end;
    uint64_t pos;
    uint64_t step;
} MoTechVoiceCursor;

/**
 * How loud a voice is heard.
 * @behavior Scales its samples for the left channel, the right channel and the effect send.
 * @invariant Every weight is finite.
 */
typedef struct MoTechVoiceWeights {
    float left, right, send;
} MoTechVoiceWeights;

/**
 * Where voices are added.
 * @behavior stereo holds interleaved frames and send one sample for each of them.
 * @invariant The two do not overlap and have room for the frames of a run.
 */
typedef struct MoTechVoiceBus {
    float *stereo;
    float *send;
} MoTechVoiceBus;

/**
 * Reads one channel at the place of a cursor.
 * @behavior Follows a Catmull-Rom curve through the four frames around the place and holds it
 * inside 16 bit. A zero order hold would repeat each sample of a low rate and leave harsh mirror
 * images above its band. A loop reads on at its start and a sound without one holds its last frame.
 * @invariant The place is before the end of the sound or its loop, and channel is one of the sound.
 */
[[nodiscard]] int32_t motech_voice_read(const MoTechVoiceCursor *cursor MOTECH_BORROWED,
                                        uint32_t channel);
/**
 * Tells how many of the next frames motech_voice_run may add.
 * @behavior Returns the frames, up to the given ones, that stay clear of the start and the end of
 * the sound and of the wrap of its loop. 0 means that the next frame needs motech_voice_read.
 * @invariant It is 0 for a sound of more than one channel. Any step is taken.
 */
[[nodiscard]] size_t motech_voice_run_frames(const MoTechVoiceCursor *cursor MOTECH_BORROWED,
                                             size_t frames);
/**
 * Adds frames of a voice whose weights stand still.
 * @behavior Adds the same samples that motech_voice_read gives, moves the cursor past them and
 * returns the last one, so a mixer knows where a cut voice stood.
 * @invariant motech_voice_run_frames allowed the frames, and there is one or more.
 */
int32_t motech_voice_run(MoTechVoiceCursor *cursor, const MoTechVoiceWeights *weights,
                         const MoTechVoiceBus *bus, size_t frames);

#endif
