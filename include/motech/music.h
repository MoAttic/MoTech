#ifndef MOTECH_MUSIC_H
#define MOTECH_MUSIC_H

#include <stddef.h>
#include <stdint.h>

#include "motech/audio.h"
#include "motech/plugin.h"

/**
 * @module The music transport: one current track, never two songs that both play on. A new track
 * takes the place of the old one in one call, which fades out under it or before it. A track is
 * finished samples or a source that renders its frames live. Looping samples wrap from their loop
 * end to their loop start at one exact frame. The soft mixer holds one transport and mixes it under
 * s_volume and s_musicvolume. A host with its own mixer holds its own.
 *
 * Every change of loudness is a ramp of MOTECH_MUSIC_DECLICK_MS or more, so a replace, a stop, a
 * fade, a hold or a release never jumps. Only motech_music_drain_create allocates. Samples and
 * sources are borrowed and MUST outlive their sound, fade out included. A host that mixes on
 * another thread locks around every call, or makes every call on that thread and takes its sources
 * back through a drain.
 */

/* The shortest ramp of a change. */
constexpr uint32_t MOTECH_MUSIC_DECLICK_MS = 5;
/* The highest output rate and source rate, as of the soft mixer. */
constexpr uint32_t MOTECH_MUSIC_MIN_RATE_HZ = 8000;
constexpr uint32_t MOTECH_MUSIC_MAX_RATE_HZ = 192000;
/* The frames that a source renders in one call, whatever the host mixes at a time. */
constexpr uint32_t MOTECH_MUSIC_RENDER_FRAMES = 64;
/* The largest size of a rendered sample, which is 256 times full scale. */
constexpr int32_t MOTECH_MUSIC_SAMPLE_MAX = 256 * 32768;
/* The channels of a deck: left, right and the effect send. */
constexpr size_t MOTECH_MUSIC_CHANNELS = 3;
/* The most live songs that a transport with a drain holds and that wait in the drain. */
constexpr size_t MOTECH_MUSIC_DRAIN_SONGS = 8;

/**
 * The frames that a source renders next.
 * @behavior Names where the frames go, their count, the output rate and the place in the song.
 * starts is set in the first call of a song, also when it plays again. frame is the start_frame of
 * the track there, and a source goes to that place. It then grows by frames with each call, without
 * a gap.
 * @invariant Samples are in 16 bit units, may pass full scale and stay within plus and minus
 * MOTECH_MUSIC_SAMPLE_MAX. Both buffers are given and come zeroed, so a source may add to them.
 */
typedef struct MoTechMusicBlock {
    int32_t *stereo;      /* interleaved left and right, 2 * frames samples */
    int32_t *send;        /* the share for the effect bus, frames samples, left at 0 for none */
    size_t frames;        /* MOTECH_MUSIC_RENDER_FRAMES */
    uint32_t sample_rate; /* output rate */
    uint64_t frame;       /* of the first frame here, counted from the start of the song */
    bool starts;          /* the song starts here, at frame */
} MoTechMusicBlock;

/**
 * A song that is rendered live, such as by a synthesizer.
 * @behavior render writes the next frames and returns how many it wrote. Fewer than asked end the
 * song after them. The source keeps its own loops, one for each of its tracks if it likes, and a
 * song that repeats always fills the block.
 * @invariant render is set. It runs inside the mix, up to MOTECH_MUSIC_RENDER_FRAMES frames ahead
 * of what is heard, so it MUST NOT block or call the transport. A negative status, a count above
 * the frames or a sample out of bounds fails the song.
 */
typedef struct MoTechMusicSource {
    MoTechTableHeader table;
    void *self;
    int (*render)(void *self, const MoTechMusicBlock *block);
} MoTechMusicSource;

/**
 * One song to play.
 * @behavior Names the samples and, for a looping song, the frames of its loop. A looping song
 * plays from start_frame, then repeats the frames from loop_start up to and without loop_end. A
 * live song names its source instead. start_frame is the place of a restored song, or 0.
 * @invariant Exactly one of pcm and source is set. With loop set, loop_start is below loop_end and
 * loop_end is at most the frame count. Without it both are 0. A source keeps its own loops, so loop
 * is false with one. start_frame counts source frames, below loop_end or without a loop below the
 * frame count. For a source it counts output frames and may be any.
 */
typedef struct MoTechMusicTrack {
    const MoTechPcm *pcm;
    size_t loop_start;
    size_t loop_end;
    bool loop;
    const MoTechMusicSource *source;
    size_t start_frame;
} MoTechMusicTrack;

/**
 * One sounding track of a transport.
 * @behavior Holds the track, its place and its own fade.
 * @invariant Only the transport changes it. A track without pcm and source sounds no more.
 */
typedef struct MoTechMusicDeck {
    MoTechMusicTrack track;
    size_t frame;                        /* the source frame that plays next */
    uint32_t phase;                      /* of the output rate, so a resampled place never drifts */
    uint32_t level;                      /* of the fade */
    uint32_t aim;                        /* where the level goes, 0 to end the track there */
    uint32_t step;                       /* the change of level for each output frame */
    int32_t last[MOTECH_MUSIC_CHANNELS]; /* the last frame that it added */
    uint64_t rendered;                   /* the frame that the source renders next */
    uint32_t ready;                      /* frames of the rendered block */
    uint32_t read;                       /* frames of it that were played */
    int32_t stereo[MOTECH_MUSIC_RENDER_FRAMES * 2];
    int32_t send[MOTECH_MUSIC_RENDER_FRAMES];
    bool stopped; /* fades out because of a stop, so a hold ends it */
} MoTechMusicDeck;

/**
 * The gain of one side of a transport.
 * @behavior Holds the level, where it goes and how fast.
 * @invariant Only the transport changes it.
 */
typedef struct MoTechMusicSide {
    uint32_t level;
    uint32_t aim;
    uint32_t step; /* the change of level for each output frame */
} MoTechMusicSide;

/**
 * The way back of live songs from the thread that mixes to the thread that frees them.
 * @behavior Holds the sources that the transport has let go, oldest first, without a lock.
 * @invariant One thread drives the transport and one thread takes sources out.
 */
typedef struct MoTechMusicDrain MoTechMusicDrain;

/**
 * The transport of the music.
 * @behavior Holds the current track, the one that fades out under it, what is left of a track that
 * was cut while it faded, the hold, the gain of each side and whether the current track waits for
 * silence.
 * @invariant motech_music_init comes first and only the music calls change it.
 */
typedef struct MoTechMusic {
    MoTechMusicDeck current;
    MoTechMusicDeck fading;
    uint32_t rate;                      /* output rate */
    uint32_t declick;                   /* frames of the shortest ramp */
    int32_t cut[MOTECH_MUSIC_CHANNELS]; /* where the ramp of a cut track started */
    uint32_t cut_left;
    uint32_t hold_level;
    bool held;
    bool waits; /* the current track starts once the old one is silent */
    MoTechMusicDrain *drain;
    MoTechMusicSide sides[2]; /* left and right */
} MoTechMusic;

/**
 * Starts a silent transport.
 * @behavior Sets the output rate and a gain of 1 on both sides.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the transport unchanged on a null pointer or a
 * rate outside MOTECH_MUSIC_MIN_RATE_HZ through MOTECH_MUSIC_MAX_RATE_HZ.
 */
[[nodiscard]] int motech_music_init(MoTechMusic *music, uint32_t sample_rate);
/**
 * Makes a track the current one.
 * @behavior Fades the track in over fade_frames or the shortest ramp, whichever is longer, while
 * the old one fades out as long. A call for the current track changes nothing, so a game may make
 * it every frame. A call for the track that still fades out turns it back from where it is, so no
 * second copy starts. A third track cuts the one that fades out with the shortest ramp. A track
 * that ended starts again at its start_frame.
 * @invariant Changes nothing when it refuses. Returns MOTECH_ERR_INVALID on a null argument,
 * samples that the soft mixer would refuse or a track that breaks the rule of MoTechMusicTrack.
 * Returns MOTECH_ERR_CONTRACT on a source without render and the status of motech_table_check on
 * one with a wrong prefix. With a drain it returns MOTECH_ERR_EXISTS on a source that still waits
 * in the drain and MOTECH_ERR_FULL when the drain has no room for one more song. Two tracks are the
 * same one when pcm, source and both loop frames are equal. start_frame does not count, so no call
 * moves a song that plays.
 */
[[nodiscard]] int motech_music_play(MoTechMusic *music, const MoTechMusicTrack *track,
                                    uint32_t fade_frames);
/**
 * Makes a track the current one that starts once the old one is silent.
 * @behavior Fades the old track out over fade_frames or the shortest ramp, whichever is longer, and
 * only then starts the new one at its start_frame with the shortest ramp. The new one is current at
 * once and waits at that frame. A track that already fades out keeps its fade. Another play or a
 * stop drops a track that still waits. With nothing to fade it starts at once. A call for the
 * current track changes nothing, and one for the track that still fades out turns it back, both as
 * in motech_music_play.
 * @invariant Refuses what motech_music_play refuses, with the same status. No source of a track
 * that waits is asked to render.
 */
[[nodiscard]] int motech_music_play_after(MoTechMusic *music, const MoTechMusicTrack *track,
                                          uint32_t fade_frames);
/**
 * Ends the current track.
 * @behavior Fades it out over fade_frames or the shortest ramp, whichever is longer. A held
 * transport is silent, so every song ends at once there and nothing of it is borrowed any more. A
 * hold that comes during the fade, or whose ramp still runs, ends the song when it is silent. The
 * hold itself stays.
 * @invariant Returns MOTECH_ERR_INVALID on a null transport. Without a current track a track that
 * fades out goes on fading, unless the transport is held.
 */
[[nodiscard]] int motech_music_stop(MoTechMusic *music, uint32_t fade_frames);
/**
 * Fades the current track to a level.
 * @behavior Moves the current track to level, from 0 to 1, over fade_frames or the shortest ramp,
 * whichever is longer, and keeps it there. At 0 the track ends as a finished song does, so nothing
 * renders it and a play starts it again. A track that waits starts at that level, or is dropped at
 * once for 0. Every play of another track goes to level 1.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing on a null or unstarted transport or a
 * level that is not from 0 to 1. Without a current track nothing changes.
 */
[[nodiscard]] int motech_music_fade(MoTechMusic *music, float level, uint32_t fade_frames);
/**
 * Holds or releases the music.
 * @behavior A held transport ramps down over the shortest ramp and then keeps every place and
 * fade, but for a song that was stopped. A release ramps it up again. A gameplay pause leaves music
 * playing, so this is for a stop that silences music too, such as a window that loses focus.
 * @invariant Returns MOTECH_ERR_INVALID on a null transport.
 */
[[nodiscard]] int motech_music_hold(MoTechMusic *music, bool held);
/**
 * Sets the gain of each side.
 * @behavior Moves the left and the right side to their gains, from 0 to 1, over ramp_frames or the
 * shortest ramp, whichever is longer. They stay for every later song and come on top of the fades
 * and of the gain of a mix. While nothing can be heard they are set at once. The effect send gets
 * the mean of both.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing on a null or unstarted transport or a
 * gain that is not from 0 to 1.
 */
[[nodiscard]] int motech_music_set_gain(MoTechMusic *music, float left, float right,
                                        uint32_t ramp_frames);
/**
 * Adds the next frames to a mix.
 * @behavior Adds frames interleaved stereo frames, at gain from 0 to 1, to the sums and moves the
 * transport on. The caller clips the sums. A mono song goes to both sides. This mix has no effect
 * bus, so the effect send of a live song is not heard.
 * @invariant Returns the frame count, or MOTECH_ERR_INVALID and changes nothing on a null or
 * unstarted transport, a null sum with frames, frames above INT_MAX or a gain that is not finite.
 * When a source fails, its song is cut with the shortest ramp, every frame is still added and the
 * call returns the first failure: the status of render, or MOTECH_ERR_CONTRACT for a count or a
 * sample out of bounds.
 */
int motech_music_mix(MoTechMusic *music, int32_t *sum, size_t frames, float gain);
/**
 * Adds the next frames to a mix and to an effect bus.
 * @behavior Does what motech_music_mix does and adds the effect send of a live song to send, one
 * sample for each frame, under the same fades, hold and gain. The caller runs its effect, such as
 * one reverb that it shares with other sounds, on the bus. Samples of a finished song send nothing.
 * @invariant Returns what motech_music_mix returns, and MOTECH_ERR_INVALID with nothing changed on
 * a null send with frames.
 */
int motech_music_mix_send(MoTechMusic *music, int32_t *sum, int32_t *send, size_t frames,
                          float gain);
/**
 * Tells whether the transport still borrows a song.
 * @behavior Returns true while the song is current or fades out. A game frees its samples only
 * once this is false, under the same lock as the free.
 * @invariant Returns false for a null argument.
 */
[[nodiscard]] bool motech_music_uses(const MoTechMusic *music, const MoTechPcm *pcm);
/**
 * Tells whether the transport still borrows a source.
 * @behavior Returns true while the live song is current, waits or fades out. A game frees the
 * source only once this is false, under the same lock as the free.
 * @invariant Returns false for a null argument.
 */
[[nodiscard]] bool motech_music_uses_source(const MoTechMusic *music,
                                            const MoTechMusicSource *source);
/**
 * Tells whether the transport has anything to play.
 * @behavior Returns true while a track sounds, waits, fades out or ramps down after a cut. A held
 * transport keeps its tracks, so it stays active.
 * @invariant Once this is false every mix adds silence until the next play. Returns false for a
 * null argument.
 */
[[nodiscard]] bool motech_music_active(const MoTechMusic *music);
/**
 * The samples of the current track.
 * @behavior Returns the samples of the current track, or nullptr without one or with a live one.
 * @invariant A track that only fades out is not current. One that waits is.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechPcm *) motech_music_current(const MoTechMusic *music);
/**
 * The source of the current track.
 * @behavior Returns the source of the current track, or nullptr without one or with samples.
 * @invariant A track that only fades out is not current. One that waits is.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechMusicSource *)
    motech_music_current_source(const MoTechMusic *music);
/**
 * The source frame that plays next.
 * @behavior Returns the place of the current track, or 0 without one. The place of a live song is
 * its start_frame and the count of frames that it played.
 * @invariant Looping samples are below their loop_end.
 */
[[nodiscard]] size_t motech_music_position(const MoTechMusic *music);
/**
 * Makes a drain.
 * @behavior Returns an empty drain for one transport.
 * @invariant Returns nullptr without memory. The caller frees it with motech_music_drain_destroy.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechMusicDrain *) motech_music_drain_create(void);
/**
 * Frees a drain.
 * @behavior Releases the memory of the drain and leaves the sources alone. Null is ignored.
 * @invariant No thread uses the drain or its transport during or after this call.
 */
void motech_music_drain_destroy(MoTechMusicDrain *drain);
/**
 * Gives a transport the drain for its live songs.
 * @behavior From here on every source that was played comes out of the drain once the transport has
 * let it go: after it ended, faded out, failed, was cut or was dropped while it waited. A source
 * that a play turned back stays.
 * @invariant Comes before the first song. Returns MOTECH_ERR_INVALID on a null argument or an
 * unstarted transport and MOTECH_ERR_EXISTS when it has a drain or a song. motech_music_init drops
 * the drain.
 */
[[nodiscard]] int motech_music_set_drain(MoTechMusic *music, MoTechMusicDrain *drain);
/**
 * Takes the next source out of a drain.
 * @behavior Returns the source that the transport let go first, or nullptr when there is none. Its
 * self is the data of the caller. A game polls until nullptr, such as once a frame, and then frees
 * the source or plays it again.
 * @invariant Needs no lock while another thread mixes. One thread only takes sources out. The
 * transport never touches a source that came out until it is played again.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechMusicSource *)
    motech_music_drain_next(MoTechMusicDrain *drain);
/**
 * The transport of a soft mixer.
 * @behavior Returns the transport that mix_frames of the mixer plays under s_volume and
 * s_musicvolume, or nullptr without a mixer. set_gameplay_hold leaves it playing.
 * @invariant It lives as long as the mixer.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechMusic *)
    motech_soft_mixer_music(MoTechSoftMixer *mixer MOTECH_BORROWED);

#endif
