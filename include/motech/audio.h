#ifndef MOTECH_AUDIO_H
#define MOTECH_AUDIO_H

#include <stddef.h>
#include <stdint.h>

#include "motech/cvar.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The Audio plugin contract, the deterministic software mixer and the WAV loader. Borrowed
 * samples MUST outlive every voice that plays them.
 */

/* Archived cvars every Audio plugin honors. All run from 0 to 1. */
#define MOTECH_CVAR_S_VOLUME "s_volume"           /* master, default 0.8 */
#define MOTECH_CVAR_S_SFXVOLUME "s_sfxvolume"     /* effect voices only, default 1 */
#define MOTECH_CVAR_S_MUSICVOLUME "s_musicvolume" /* music voices only, default 0.25 */
#define MOTECH_CVAR_S_VOICEVOLUME "s_voicevolume" /* speech voices only, default 1 */

/**
 * 16 bit signed PCM, interleaved. One or two channels.
 * @behavior Holds a block of samples with its frame count, channel count and sample rate.
 * @invariant One frame holds `channels` samples.
 */
typedef struct MoTechPcm {
    int16_t *samples;
    size_t frames; /* one frame holds `channels` samples */
    uint32_t channels;
    uint32_t sample_rate;
} MoTechPcm;

/**
 * The class of a voice.
 * @behavior Picks which volume cvars scale a voice.
 * @invariant MOTECH_AUDIO_SFX is 0.
 */
typedef enum MoTechAudioClass {
    MOTECH_AUDIO_SFX = 0, /* scaled by s_volume and s_sfxvolume */
    MOTECH_AUDIO_MUSIC,   /* scaled by s_volume and s_musicvolume */
    MOTECH_AUDIO_VOICE,   /* scaled by s_volume and s_voicevolume */
    MOTECH_AUDIO_UI       /* a menu cue, scaled by s_volume and s_sfxvolume, never held */
} MoTechAudioClass;

/* The release of a voice that names none. */
constexpr uint32_t MOTECH_AUDIO_RELEASE_US = 5000;

/**
 * Describes one voice to play.
 * @behavior Names the pcm, the class, the gain, the pan, whether the voice loops, how long it fades
 * once it is stopped or stolen and how much it matters when every voice is taken.
 * @invariant The pcm is borrowed and must outlive the voice and its release.
 */
typedef struct MoTechPlayDesc {
    const MoTechPcm *pcm; /* borrowed: it must outlive the voice */
    uint32_t audio_class; /* MoTechAudioClass */
    float gain;           /* 0 to 1 */
    float pan;            /* -1 left, 0 center, 1 right */
    bool loop;
    uint32_t release_us; /* 0 for MOTECH_AUDIO_RELEASE_US */
    uint32_t priority;   /* a voice of a higher one is stolen later, 0 is the lowest */
} MoTechPlayDesc;

/**
 * Audio plugin contract. Every callback is mandatory. A voice id is a positive
 * number that is never reused, so a stale id returns MOTECH_ERR_NOT_FOUND.
 * @behavior Plays, stops and scales voices and mixes them into stereo frames on request. A plugin
 * with an audio device MUST stop it when a host calls mix_frames.
 * @invariant Every callback is set, a voice id is never reused and mix_frames has one driver at a
 * time.
 */
typedef struct MoTechAudioApi {
    void *self;
    /*
     * Returns a voice id, or a negative status. When no voice is free it steals the one that
     * motech_audio_steal names, or returns MOTECH_ERR_FULL.
     */
    int (*play_pcm)(void *self, const MoTechPlayDesc *desc);
    /* Fades the voice out over its release. The id is stale at once. */
    int (*stop_voice)(void *self, int voice);
    int (*set_gain)(void *self, int voice, float gain);
    /*
     * Writes `frames` interleaved stereo frames (2 * frames samples) and advances
     * every voice. A pull model, so the host drives the clock. Returns the frame
     * count or a negative status.
     *
     * One self has one driver, which is its audio device or the host and never both.
     * A plugin with an audio device MUST stop it when a host calls mix_frames: no
     * device callback runs any more before the call writes its first frame, and none
     * starts again while self lives. The device of a plugin mixes without this slot,
     * so every call here is one of the host. A host MUST NOT call it on one self
     * from two threads at once.
     */
    int (*mix_frames)(void *self, int16_t *out, size_t frames);
    /*
     * Holds or releases the gameplay voices, the classes MOTECH_AUDIO_SFX and
     * MOTECH_AUDIO_VOICE. A held voice is silent and keeps its place. Music and UI
     * voices play on. A gameplay one shot that starts during a hold is over at
     * once, so a release never plays a burst of old sounds. A loop that starts
     * during a hold plays from its start on the release.
     */
    int (*set_gameplay_hold)(void *self, bool held);
} MoTechAudioApi;

/**
 * Checks a table.
 * @behavior Returns true when every callback of the table is set.
 * @invariant The table is not changed.
 */
bool motech_audio_api_complete(const MoTechAudioApi *api);

/**
 * Counts the frames of a release.
 * @behavior Returns the frames that release_us lasts at the rate, rounded up, and those of
 * MOTECH_AUDIO_RELEASE_US for 0. A release is a straight line: with n frames in all and k of them
 * left the voice plays at k / n.
 * @invariant The count is above 0. A rate outside 8000 through 192000 gives 0.
 */
[[nodiscard]] uint32_t motech_audio_release_frames(uint32_t release_us, uint32_t sample_rate);

/**
 * What decides which voice gives way.
 * @behavior Holds the priority, the loudness and the start of one voice.
 * @invariant level is finite. It is the gain that is heard, so with the volume of its class.
 */
typedef struct MoTechAudioRank {
    uint32_t priority;
    float level;
    uint64_t started; /* a lower one started earlier, such as the voice id */
} MoTechAudioRank;

/**
 * Picks the voice that gives way to a new one.
 * @behavior Returns the index of the quietest voice of the lowest priority, the oldest of equal
 * ones. A new voice of a lower priority than that one, or of the same and quieter, does not play:
 * the call returns MOTECH_ERR_FULL.
 * @invariant `started` of the new voice is not read. Returns MOTECH_ERR_INVALID on a null argument,
 * a count of 0 or above INT_MAX or a level that is not finite.
 */
[[nodiscard]] int motech_audio_steal(const MoTechAudioRank *voices, size_t count,
                                     const MoTechAudioRank *next);

constexpr size_t MOTECH_AUDIO_MAX_VOICES = 32;

/**
 * Deterministic software mixer, the reference Audio plugin. The voices mix in integer math: each
 * output frame takes the source frame at or before its position (a 32.32 step, rounded down) and
 * gains are Q12. The sum is one bus of motech_audio_limit at a bus_gain of 1 under the ceiling of
 * the mixer, so a sum within it passes bit for bit. The same calls give the same bytes everywhere.
 *
 * It registers s_volume, s_sfxvolume, s_musicvolume and s_voicevolume (archived)
 * in `cvars` and reads them at every mix, so a change is heard at once. All are
 * clamped to 0 through 1. `cvars` may be nullptr: every volume then stays at 1.
 *
 * play_pcm returns MOTECH_ERR_INVALID for a missing desc, pcm or samples, a
 * frame count of 0 or of 2^30 and more, channels other than 1 or 2, a source
 * rate of 0 or above 768000, an unknown class or a gain or pan that is not
 * finite. It clamps gain to 0 through 1 and pan to -1 through 1. When all voices
 * play it steals one by motech_audio_steal, and it returns MOTECH_ERR_FULL when
 * that names none or the ids are spent. A voice that does not loop is freed once
 * its last frame is mixed. A stopped or stolen voice frees its place at once and
 * fades out beside the others, up to MOTECH_AUDIO_MAX_VOICES of them. One more
 * cuts the quietest of them with a ramp of MOTECH_AUDIO_RELEASE_US. A voice that
 * is stopped or stolen while it is held ends at once. stop_voice returns
 * MOTECH_ERR_NOT_FOUND for an id that is not playing. set_gain does the same,
 * after MOTECH_ERR_INVALID for a gain that is not finite. mix_frames returns
 * MOTECH_ERR_INVALID for a null out with frames or frames above INT_MAX. When a live
 * song of motech/music.h fails, it writes every frame and returns that status.
 *
 * The mixer has no audio device. Its mix_frames returns MOTECH_ERR_CONTRACT while another one of
 * the same mixer runs, and then writes nothing and advances no voice. That catches calls that
 * overlap. Two drivers that happen to take turns are not seen, so the single driver rule of
 * MoTechAudioApi still binds the caller. Two mixers are independent.
 * @behavior Mixes up to MOTECH_AUDIO_MAX_VOICES voices into 16 bit stereo.
 * @invariant The same calls produce the same bytes on every machine and two mix_frames calls of
 * one mixer never mix at once.
 */
typedef struct MoTechSoftMixer MoTechSoftMixer;

/**
 * Creates a mixer.
 * @behavior Returns a mixer for the sample rate whose output stays within the ceiling, or nullptr.
 * @invariant A sample rate outside 8000 through 192000 gives nullptr, as does a ceiling not above 0
 * and at most 1. The cvars registry, when set, holds the four volume cvars and must outlive it.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechSoftMixer *)
    motech_soft_mixer_create(uint32_t sample_rate, MoTechCvarRegistry *cvars, float ceiling);
/**
 * Destroys a mixer.
 * @behavior Frees the mixer and its voices.
 * @invariant The table of the mixer is invalid afterwards.
 */
void motech_soft_mixer_destroy(MoTechSoftMixer *mixer);
/**
 * The Audio plugin table of a mixer.
 * @behavior Returns the table that drives the mixer.
 * @invariant The table lives as long as the mixer.
 */
const MoTechAudioApi *motech_soft_mixer_api(const MoTechSoftMixer *mixer MOTECH_BORROWED);
/**
 * Counts live voices.
 * @behavior Returns the number of voices with a live id. A voice in its release has none.
 * @invariant The count never exceeds MOTECH_AUDIO_MAX_VOICES.
 */
size_t motech_soft_mixer_active_voices(const MoTechSoftMixer *mixer);

/*
 * The final stage of a game mix and its exit stats. Samples here are interleaved floats where 1.0
 * is full scale, stereo where a call names no channel count. No call of this part allocates. Every
 * bus stays in float and unclamped up to the limiter, the last stage that changes a level.
 */

/* The most buses that the final limiter sums and the most channels of one. */
constexpr size_t MOTECH_AUDIO_MAX_BUSES = 8;
constexpr size_t MOTECH_AUDIO_MAX_CHANNELS = 8;
/* -1.5 dBFS of sample peak, which leaves room between the samples for an AAC encode. */
constexpr float MOTECH_AUDIO_CEILING = 27570.0f / 32768.0f;
/*
 * How long a lowered gain stays after the last peak that needed it. A steady wave from 25 Hz up
 * meets its next peak inside it, so its shape does not move.
 */
constexpr uint32_t MOTECH_AUDIO_LIMIT_HOLD_MS = 20;
/* The time constant of the way back after the hold. */
constexpr uint32_t MOTECH_AUDIO_LIMIT_RECOVER_MS = 100;
/* The length of the fade out and of the fade in around a dry ring. */
constexpr uint32_t MOTECH_AUDIO_DRY_FADE_MS = 5;

/**
 * A count of samples for each channel.
 * @behavior Holds one counter for each channel, in the order of the bus: left first, then right.
 * @invariant A value is a plain copy. The counters past the channels of the limiter stay 0.
 */
typedef struct MoTechAudioChannels {
    uint64_t channel[MOTECH_AUDIO_MAX_CHANNELS];
} MoTechAudioChannels;

/**
 * The audio stats that a game reads at exit. They are always on.
 * @behavior Counts clipped samples of every bus and of the final mix, limiter touches, reported
 * pulls, underruns and silent frames, and holds the loudest sample of the sum, the open and the
 * longest silent hole in frames and the lowest ring fill in frames.
 * @invariant A zeroed value is a fresh one. lowest_ring_fill means nothing while pulls is 0.
 * motech_audio_limit and motech_audio_stats_pull write different members, so a mix thread and a
 * device thread may share one value. Read it once both have stopped.
 */
typedef struct MoTechAudioStats {
    /* written by motech_audio_limit */
    MoTechAudioChannels bus_clipped[MOTECH_AUDIO_MAX_BUSES]; /* bus samples beyond full scale */
    MoTechAudioChannels mix_clipped; /* output samples beyond full scale, which stays 0 */
    uint64_t limiter_touches;        /* samples of the sum beyond the ceiling */
    float sum_peak;                  /* the loudest sample of the sum before the limiter */
    /* written by motech_audio_stats_pull */
    uint64_t pulls;
    uint64_t underruns;
    uint64_t silent_frames; /* both sides exactly 0 */
    uint64_t silent_hole;   /* silent frames at the end of the last pull */
    uint64_t longest_silent_hole;
    uint64_t lowest_ring_fill;
} MoTechAudioStats;

/**
 * The state of the final limiter of one stream.
 * @behavior Remembers the gain and how long it stays, so the result does not depend on how the
 * stream is cut into blocks.
 * @invariant motech_audio_limiter_init comes first and only motech_audio_limit changes it.
 */
typedef struct MoTechAudioLimiter {
    uint32_t channels;
    uint32_t hold;      /* frames that a lowered gain stays */
    uint32_t hold_left; /* frames of it that are left */
    float recover;      /* the share of the lost gain that comes back in a frame */
    float gain;
    float ceiling;  /* of MoTechAudioLimiterDesc */
    float bus_gain; /* of MoTechAudioLimiterDesc */
} MoTechAudioLimiter;

/**
 * What one limiter is started with. Every member is named, none has a default.
 * @behavior Names the channel count, the sample rate, the ceiling and the gain of every bus.
 * @invariant Both levels are above 0 and at most 1. A bus_gain of 0.5 is 6 dB of headroom.
 */
typedef struct MoTechAudioLimiterDesc {
    uint32_t channels;
    uint32_t sample_rate;
    float ceiling;  /* the level that the limiter holds the mix under, linear */
    float bus_gain; /* the linear gain of every bus before the sum */
} MoTechAudioLimiterDesc;

/**
 * Starts a limiter for one stream.
 * @behavior Takes the channel count, ceiling and bus_gain of the desc and sets the times for its
 * rate, at a gain of 1.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the limiter unchanged on a null argument, a
 * channel count of 0 or above MOTECH_AUDIO_MAX_CHANNELS, a rate outside 8000 through 192000 or a
 * ceiling or bus_gain that is not above 0 and at most 1.
 */
[[nodiscard]] int motech_audio_limiter_init(MoTechAudioLimiter *limiter,
                                            const MoTechAudioLimiterDesc *desc);

/**
 * One run of frames of every bus and where their sum goes.
 * @behavior Names the buses, their count, the output and the frame count.
 * @invariant Each bus and out hold frames times the channels of the limiter in samples. out may be
 * one of the buses, or null without frames.
 */
typedef struct MoTechAudioMix {
    const float *const *buses;
    size_t bus_count;
    float *out;
    size_t frames;
} MoTechAudioMix;

/**
 * Sums the buses into the final mix through the one limiter.
 * @behavior Scales every bus by the bus_gain of the limiter and sums them. A sum beyond its
 * ceiling turns the gain of all channels down in that very frame, so the wave keeps
 * its shape and the sound its place. The gain stays for MOTECH_AUDIO_LIMIT_HOLD_MS and then comes
 * back over MOTECH_AUDIO_LIMIT_RECOVER_MS. A mix that needs no limit passes bit for bit. Returns
 * the frame count.
 * @invariant No output sample is beyond the ceiling of the limiter. Finite samples of any size
 * give a finite output with the sign of their sum. Returns MOTECH_ERR_INVALID and changes nothing
 * on a null argument, an unstarted limiter, a bus count of 0 or above MOTECH_AUDIO_MAX_BUSES,
 * frames above INT_MAX or a sample that is not finite.
 */
int motech_audio_limit(MoTechAudioLimiter *limiter, const MoTechAudioMix *mix,
                       MoTechAudioStats *stats);
/**
 * Turns the final mix into 16 bit samples.
 * @behavior Rounds each sample to the nearest step, holds it within 16 bit and returns the sample
 * count. The output of motech_audio_limit is never cut here.
 * @invariant samples counts single samples and not frames. Returns MOTECH_ERR_INVALID and writes
 * nothing on a null buffer with samples, samples above INT_MAX or a sample that is not finite.
 */
int motech_audio_to_pcm16(const float *mix, int16_t *out, size_t samples);
/**
 * Records one block that went to the device.
 * @behavior Counts the pull, an underrun when the ring ran dry, the silent frames and the longest
 * silent hole across pulls, and keeps the lowest ring fill seen.
 * @invariant The block is not changed. A host that wants the priming of its ring left out starts to
 * report once it is primed. Returns MOTECH_ERR_INVALID and records nothing on null stats, a null
 * block with frames or frames above INT_MAX.
 */
int motech_audio_stats_pull(MoTechAudioStats *stats, const float *block, size_t frames,
                            size_t ring_fill, bool ran_dry);

/**
 * The fade state of one stream out of a ring that can run dry.
 * @behavior Remembers the fade position and the last frame written, so a fade carries across blocks
 * of any size.
 * @invariant motech_audio_dry_fade_init comes first and only the dry fade calls change it.
 */
typedef struct MoTechAudioDryFade {
    uint32_t length; /* frames of one fade */
    uint32_t rise;   /* frames of the fade in done */
    uint32_t tail;   /* frames of the fade out left */
    float from[2];   /* the frame that the fade out started at */
    float last[2];   /* the last frame written */
    bool dry;
} MoTechAudioDryFade;

/**
 * Starts a fade for the sample rate of a stream.
 * @behavior Sets a fade of MOTECH_AUDIO_DRY_FADE_MS, so the first audio fades in.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the fade unchanged on a null fade or a rate
 * outside 8000 through 192000.
 */
[[nodiscard]] int motech_audio_dry_fade_init(MoTechAudioDryFade *fade, uint32_t sample_rate);
/**
 * Smooths one block of a ring that may have run dry.
 * @behavior Treats the first real_frames as ring audio and the rest as dry. It fades the last
 * written frame out over the dry frames, fades returning audio in and returns the frame count.
 * @invariant The samples of a dry frame are overwritten and never read. Audio within full scale
 * stays within full scale and finite audio of any size stays finite. Returns MOTECH_ERR_INVALID
 * and changes nothing on a null or unstarted fade, a null block with frames, frames above INT_MAX,
 * real_frames above frames or a real sample that is not finite.
 */
int motech_audio_dry_fade_apply(MoTechAudioDryFade *fade, float *block, size_t frames,
                                size_t real_frames);

/**
 * Reads a PCM WAV (RIFF, format 1, 8 or 16 bit, mono or stereo) from memory. The
 * samples are converted to 16 bit and heap allocated: release them with
 * motech_pcm_release. MOTECH_ERR_FORMAT for anything else, never reads out of bounds.
 * @behavior Decodes the WAV into 16 bit PCM or refuses with MOTECH_ERR_FORMAT.
 * @invariant No read goes past the given size. Returns MOTECH_ERR_INVALID for null data or out and
 * MOTECH_ERR_NOMEM when there is no memory for the samples. A refused call with data and out
 * leaves out zeroed. Any sample rate above 0 loads, and the mixer refuses the ones it cannot play.
 */
int motech_audio_wav_load(const void *data, size_t size, MoTechPcm *out);
/**
 * Releases decoded samples.
 * @behavior Frees the samples of the pcm.
 * @invariant Only pcm from motech_audio_wav_load is valid input.
 */
void motech_pcm_release(MoTechPcm *pcm);

#endif
