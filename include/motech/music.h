#ifndef MOTECH_MUSIC_H
#define MOTECH_MUSIC_H

#include <stddef.h>
#include <stdint.h>

#include "motech/audio.h"

/**
 * @module The music transport: one current track, never two songs that both play on. A new track
 * takes the place of the old one in one call, which fades out under it. A looping track wraps from
 * its loop end to its loop start at one exact frame. The soft mixer holds one transport and mixes
 * it under s_volume and s_musicvolume. A host with its own mixer holds its own.
 *
 * Every change of loudness is a ramp of MOTECH_MUSIC_DECLICK_MS or more, so a replace, a stop, a
 * hold or a release never jumps. No call here allocates. Samples are borrowed and MUST outlive
 * their sound, fade out included. A host that mixes on another thread locks around every call.
 */

/* The shortest ramp of a change. */
constexpr uint32_t MOTECH_MUSIC_DECLICK_MS = 5;
/* The highest output rate and source rate, as of the soft mixer. */
constexpr uint32_t MOTECH_MUSIC_MIN_RATE_HZ = 8000;
constexpr uint32_t MOTECH_MUSIC_MAX_RATE_HZ = 192000;

/**
 * One song to play.
 * @behavior Names the samples and, for a looping song, the frames of its loop. A looping song
 * plays from frame 0, then repeats the frames from loop_start up to and without loop_end.
 * @invariant With loop set, loop_start is below loop_end and loop_end is at most the frame count.
 * Without it both are 0.
 */
typedef struct MoTechMusicTrack {
    const MoTechPcm *pcm;
    size_t loop_start;
    size_t loop_end;
    bool loop;
} MoTechMusicTrack;

/**
 * One sounding track of a transport.
 * @behavior Holds the track, its place and its own fade.
 * @invariant Only the transport changes it. A track without pcm sounds no more.
 */
typedef struct MoTechMusicDeck {
    MoTechMusicTrack track;
    size_t frame;    /* the source frame that plays next */
    uint32_t phase;  /* of the output rate, so a resampled place never drifts */
    uint32_t level;  /* of the fade */
    uint32_t step;   /* the change of level for each output frame */
    int32_t last[2]; /* the last frame that it added */
} MoTechMusicDeck;

/**
 * The transport of the music.
 * @behavior Holds the current track, the one that fades out under it, what is left of a track that
 * was cut while it faded, and the hold.
 * @invariant motech_music_init comes first and only the music calls change it.
 */
typedef struct MoTechMusic {
    MoTechMusicDeck current;
    MoTechMusicDeck fading;
    uint32_t rate;    /* output rate */
    uint32_t declick; /* frames of the shortest ramp */
    int32_t cut[2];   /* where the ramp of a cut track started */
    uint32_t cut_left;
    uint32_t hold_level;
    bool held;
} MoTechMusic;

/**
 * Starts a silent transport.
 * @behavior Sets the output rate.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the transport unchanged on a null pointer or a
 * rate outside MOTECH_MUSIC_MIN_RATE_HZ through MOTECH_MUSIC_MAX_RATE_HZ.
 */
[[nodiscard]] int motech_music_init(MoTechMusic *music, uint32_t sample_rate);
/**
 * Makes a track the current one.
 * @behavior Fades the track in over fade_frames or the shortest ramp, whichever is longer, while
 * the old one fades out as long. A call for the current track changes nothing, so a game may make
 * it every frame. A call for the track that still fades out turns it back from where it is, so no
 * second copy starts. A third track cuts the one that fades out with the shortest ramp.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing on a null argument, samples that the
 * soft mixer would refuse or a loop that breaks the rule of MoTechMusicTrack. Two tracks are the
 * same one when pcm and both loop frames are equal.
 */
[[nodiscard]] int motech_music_play(MoTechMusic *music, const MoTechMusicTrack *track,
                                    uint32_t fade_frames);
/**
 * Ends the current track.
 * @behavior Fades it out over fade_frames or the shortest ramp, whichever is longer.
 * @invariant Returns MOTECH_ERR_INVALID on a null transport. Without a current track nothing
 * changes and a track that fades out goes on fading.
 */
[[nodiscard]] int motech_music_stop(MoTechMusic *music, uint32_t fade_frames);
/**
 * Holds or releases the music.
 * @behavior A held transport ramps down over the shortest ramp and then keeps every place and
 * fade. A release ramps it up again. A gameplay pause leaves music playing, so this is for a stop
 * that silences music too, such as a window that loses focus.
 * @invariant Returns MOTECH_ERR_INVALID on a null transport.
 */
[[nodiscard]] int motech_music_hold(MoTechMusic *music, bool held);
/**
 * Adds the next frames to a mix.
 * @behavior Adds frames interleaved stereo frames, at gain from 0 to 1, to the sums and moves the
 * transport on. The caller clips the sums. A mono song goes to both sides.
 * @invariant Returns the frame count, or MOTECH_ERR_INVALID and changes nothing on a null or
 * unstarted transport, a null sum with frames, frames above INT_MAX or a gain that is not finite.
 */
int motech_music_mix(MoTechMusic *music, int32_t *sum, size_t frames, float gain);
/**
 * Tells whether the transport still borrows a song.
 * @behavior Returns true while the song is current or fades out. A game frees its samples only
 * once this is false, under the same lock as the free.
 * @invariant Returns false for a null argument.
 */
[[nodiscard]] bool motech_music_uses(const MoTechMusic *music, const MoTechPcm *pcm);
/**
 * The current track.
 * @behavior Returns the samples of the current track, or nullptr without one.
 * @invariant A track that only fades out is not current.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechPcm *) motech_music_current(const MoTechMusic *music);
/**
 * The source frame that plays next.
 * @behavior Returns the place of the current track, or 0 without one.
 * @invariant A looping track is below its loop_end.
 */
[[nodiscard]] size_t motech_music_position(const MoTechMusic *music);
/**
 * The transport of a soft mixer.
 * @behavior Returns the transport that mix_frames of the mixer plays under s_volume and
 * s_musicvolume, or nullptr without a mixer. set_gameplay_hold leaves it playing.
 * @invariant It lives as long as the mixer.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechMusic *)
    motech_soft_mixer_music(MoTechSoftMixer *mixer MOTECH_BORROWED);

#endif
