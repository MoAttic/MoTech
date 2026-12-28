/* The music transport: one current track, its fade out partner and the ramps between them. */
#include "motech/music.h"

#include <limits.h>
#include <math.h>
#include <string.h>

#include "internal.h"

/* A deck or the hold at full loudness, and what is silent. */
constexpr uint32_t FULL_LEVEL = 1u << 30;
/* The gain of a mix in Q12. */
constexpr int64_t GAIN_UNITY = 4096;
constexpr uint32_t MILLIS_PER_SECOND = 1000;

int motech_music_init(MoTechMusic *music, uint32_t sample_rate) {
    bool rated = sample_rate >= MOTECH_MUSIC_MIN_RATE_HZ && sample_rate <= MOTECH_MUSIC_MAX_RATE_HZ;
    if (!music || !rated) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t declick =
        (sample_rate * MOTECH_MUSIC_DECLICK_MS + MILLIS_PER_SECOND - 1) / MILLIS_PER_SECOND;
    *music = (MoTechMusic){.rate = sample_rate, .declick = declick, .hold_level = FULL_LEVEL};
    return MOTECH_OK;
}

/** True when the loop frames of a track fit its samples. */
static bool loop_valid(const MoTechMusicTrack *t) {
    if (!t->loop) {
        return t->loop_start == 0 && t->loop_end == 0;
    }
    return t->loop_start < t->loop_end && t->loop_end <= t->pcm->frames;
}

/** True when a deck plays this very track. */
static bool plays(const MoTechMusicDeck *deck, const MoTechMusicTrack *t) {
    bool same = deck->track.pcm == t->pcm && deck->track.loop == t->loop;
    return same && deck->track.loop_start == t->loop_start && deck->track.loop_end == t->loop_end;
}

/** The change of level for each frame that covers a distance in at most this many frames. */
static uint32_t ramp_step(uint32_t distance, uint32_t frames) {
    uint32_t step = distance / frames + (distance % frames != 0 ? 1u : 0u);
    return step != 0 ? step : 1u;
}

/** Ramps down what a deck last added, on top of what is left of an earlier cut, and empties it. */
static void cut_deck(MoTechMusic *m, MoTechMusicDeck *deck) {
    if (deck->track.pcm) {
        for (size_t ch = 0; ch < 2u; ch++) {
            int64_t left = (int64_t)m->cut[ch] * m->cut_left / m->declick;
            m->cut[ch] = (int32_t)left + deck->last[ch];
        }
        m->cut_left = m->declick;
    }
    *deck = (MoTechMusicDeck){0};
}

/** Hands the current track over to the fade out. One that was never heard is just dropped. */
static void retire_current(MoTechMusic *m, uint32_t fade) {
    if (!m->current.track.pcm) {
        return;
    }
    if (m->current.level > 0) {
        cut_deck(m, &m->fading);
        m->fading = m->current;
        m->fading.step = ramp_step(m->fading.level, fade);
    }
    m->current = (MoTechMusicDeck){0};
}

int motech_music_play(MoTechMusic *m, const MoTechMusicTrack *track, uint32_t fade_frames) {
    bool given = m && m->rate != 0 && track;
    if (!given || !motech_audio_pcm_playable(track->pcm) || !loop_valid(track)) {
        return MOTECH_ERR_INVALID;
    }
    if (m->current.track.pcm && plays(&m->current, track)) {
        return MOTECH_OK;
    }
    uint32_t fade = fade_frames > m->declick ? fade_frames : m->declick;
    MoTechMusicDeck next = {.track = *track};
    if (m->fading.track.pcm && plays(&m->fading, track)) {
        next = m->fading;
        m->fading = (MoTechMusicDeck){0};
    }
    retire_current(m, fade);
    next.step = ramp_step(FULL_LEVEL - next.level, fade);
    m->current = next;
    return MOTECH_OK;
}

int motech_music_stop(MoTechMusic *m, uint32_t fade_frames) {
    if (!m || m->rate == 0) {
        return MOTECH_ERR_INVALID;
    }
    retire_current(m, fade_frames > m->declick ? fade_frames : m->declick);
    return MOTECH_OK;
}

int motech_music_hold(MoTechMusic *m, bool held) {
    if (!m || m->rate == 0) {
        return MOTECH_ERR_INVALID;
    }
    m->held = held;
    return MOTECH_OK;
}

/** Moves a deck one output frame on, wraps its loop and empties it past the end of a song. */
static void advance(MoTechMusicDeck *deck, uint32_t rate) {
    const MoTechMusicTrack *t = &deck->track;
    deck->phase += t->pcm->sample_rate;
    deck->frame += deck->phase / rate;
    deck->phase %= rate;
    if (t->loop && deck->frame >= t->loop_end) {
        deck->frame = t->loop_start + (deck->frame - t->loop_end) % (t->loop_end - t->loop_start);
    } else if (!t->loop && deck->frame >= t->pcm->frames) {
        *deck = (MoTechMusicDeck){0};
    }
}

/** Adds one frame of a deck at its fade level and moves it on. */
static void play_deck(MoTechMusicDeck *deck, uint32_t rate, int64_t *frame) {
    const MoTechPcm *p = deck->track.pcm;
    size_t right = p->channels - 1u;
    for (size_t ch = 0; ch < 2u; ch++) {
        int64_t sample = p->samples[deck->frame * p->channels + (ch == 0 ? 0 : right)];
        deck->last[ch] = (int32_t)(sample * deck->level / FULL_LEVEL);
        frame[ch] += deck->last[ch];
    }
    advance(deck, rate);
}

/** Adds one frame of the current track, which first rises toward full. */
static void play_current(MoTechMusic *m, int64_t *frame) {
    MoTechMusicDeck *deck = &m->current;
    if (!deck->track.pcm) {
        return;
    }
    uint32_t room = FULL_LEVEL - deck->level;
    deck->level += deck->step < room ? deck->step : room;
    play_deck(deck, m->rate, frame);
}

/** Adds one frame of the track that fades out and empties it once it is silent. */
static void play_fading(MoTechMusic *m, int64_t *frame) {
    MoTechMusicDeck *deck = &m->fading;
    if (!deck->track.pcm) {
        return;
    }
    deck->level -= deck->step < deck->level ? deck->step : deck->level;
    bool silent = deck->level == 0;
    play_deck(deck, m->rate, frame);
    if (silent) {
        *deck = (MoTechMusicDeck){0};
    }
}

/** Ramps the hold toward its side and tells whether the transport moves in this frame. */
static bool hold_moves(MoTechMusic *m) {
    uint32_t step = ramp_step(FULL_LEVEL, m->declick);
    if (m->held) {
        bool sounding = m->hold_level > 0;
        m->hold_level -= step < m->hold_level ? step : m->hold_level;
        return sounding;
    }
    uint32_t room = FULL_LEVEL - m->hold_level;
    m->hold_level += step < room ? step : room;
    return true;
}

/** Adds one output frame of the whole transport. */
static void mix_frame(MoTechMusic *m, int32_t *sum, int64_t gain) {
    if (!hold_moves(m)) {
        return;
    }
    int64_t frame[2] = {0, 0};
    play_fading(m, frame);
    play_current(m, frame);
    if (m->cut_left > 0) {
        m->cut_left--;
        for (size_t ch = 0; ch < 2u; ch++) {
            frame[ch] += (int64_t)m->cut[ch] * m->cut_left / m->declick;
        }
    }
    for (size_t ch = 0; ch < 2u; ch++) {
        sum[ch] += (int32_t)(frame[ch] * m->hold_level / FULL_LEVEL * gain / GAIN_UNITY);
    }
}

int motech_music_mix(MoTechMusic *m, int32_t *sum, size_t frames, float gain) {
    bool started = m && m->rate != 0;
    bool placed = frames == 0 || sum;
    bool bounded = frames <= (size_t)INT_MAX && isfinite(gain);
    if (!started || !placed || !bounded) {
        return MOTECH_ERR_INVALID;
    }
    float held_in = fminf(fmaxf(gain, 0.0f), 1.0f);
    int64_t q12 = (int64_t)lroundf(held_in * (float)GAIN_UNITY);
    for (size_t f = 0; f < frames; f++) {
        mix_frame(m, sum + f * 2u, q12);
    }
    return (int)frames;
}

bool motech_music_uses(const MoTechMusic *m, const MoTechPcm *pcm) {
    if (!m || !pcm) {
        return false;
    }
    return m->current.track.pcm == pcm || m->fading.track.pcm == pcm;
}

const MoTechPcm *motech_music_current(const MoTechMusic *m) {
    return m ? m->current.track.pcm : nullptr;
}

size_t motech_music_position(const MoTechMusic *m) {
    return m ? m->current.frame : 0;
}
