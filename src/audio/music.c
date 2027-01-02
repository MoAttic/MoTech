/* The music transport: one current track, its fade out partner and the ramps between them. */
#include "motech/music.h"

#include <limits.h>
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

/* A deck or the hold at full loudness, and what is silent. */
constexpr uint32_t FULL_LEVEL = 1u << 30;
/* The gain of a mix in Q12. */
constexpr int64_t GAIN_UNITY = 4096;
constexpr uint32_t MILLIS_PER_SECOND = 1000;
/* The place of the effect send in a frame, after left and right. */
constexpr size_t SEND = 2;

constexpr size_t SOURCE_BYTES = MOTECH_TABLE_BYTES_THROUGH(MoTechMusicSource, render);

static_assert(ATOMIC_INT_LOCK_FREE == 2, "the drain needs lock free 32 bit atomics");
static_assert((MOTECH_MUSIC_DRAIN_SONGS & (MOTECH_MUSIC_DRAIN_SONGS - 1)) == 0,
              "the counts of the drain wrap at a power of two");

/** A ring of released sources. The transport moves the head and the taker moves the tail. */
struct MoTechMusicDrain {
    _Atomic uint32_t head;
    _Atomic uint32_t tail;
    const MoTechMusicSource *sources[MOTECH_MUSIC_DRAIN_SONGS];
};

int motech_music_init(MoTechMusic *music, uint32_t sample_rate) {
    bool rated = sample_rate >= MOTECH_MUSIC_MIN_RATE_HZ && sample_rate <= MOTECH_MUSIC_MAX_RATE_HZ;
    if (!music || !rated) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t declick =
        (sample_rate * MOTECH_MUSIC_DECLICK_MS + MILLIS_PER_SECOND - 1) / MILLIS_PER_SECOND;
    const MoTechMusicSide full = {.level = FULL_LEVEL, .aim = FULL_LEVEL, .step = 1};
    *music = (MoTechMusic){
        .rate = sample_rate, .declick = declick, .hold_level = FULL_LEVEL, .sides = {full, full}};
    return MOTECH_OK;
}

/** True when the loop frames and the start of a track fit its samples. */
static bool frames_valid(const MoTechMusicTrack *t) {
    if (!t->loop) {
        return t->loop_start == 0 && t->loop_end == 0 && t->start_frame < t->pcm->frames;
    }
    bool looped = t->loop_start < t->loop_end && t->loop_end <= t->pcm->frames;
    return looped && t->start_frame < t->loop_end;
}

/** Checks that a track is whole samples or a whole source, and not both. */
static int track_check(const MoTechMusicTrack *t) {
    if (!t->source) {
        bool whole = motech_audio_pcm_playable(t->pcm) && frames_valid(t);
        return whole ? MOTECH_OK : MOTECH_ERR_INVALID;
    }
    bool looped = t->loop || t->loop_start != 0 || t->loop_end != 0;
    if (t->pcm || looped) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&t->source->table, SOURCE_BYTES);
    if (rc != MOTECH_OK) {
        return rc;
    }
    return t->source->render ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

/** True when a deck holds a track. */
static bool loaded(const MoTechMusicDeck *deck) {
    return deck->track.pcm || deck->track.source;
}

/** True when a deck plays this very track. */
static bool plays(const MoTechMusicDeck *deck, const MoTechMusicTrack *t) {
    bool same = deck->track.pcm == t->pcm && deck->track.source == t->source;
    same = same && deck->track.loop == t->loop;
    return same && deck->track.loop_start == t->loop_start && deck->track.loop_end == t->loop_end;
}

/** The change of level for each frame that covers a distance in at most this many frames. */
static uint32_t ramp_step(uint32_t distance, uint32_t frames) {
    uint32_t step = distance / frames + (distance % frames != 0 ? 1u : 0u);
    return step != 0 ? step : 1u;
}

/** Empties a deck and hands its source to the drain. A play made sure that there is room. */
static void release_deck(MoTechMusic *m, MoTechMusicDeck *deck) {
    const MoTechMusicSource *source = deck->track.source;
    *deck = (MoTechMusicDeck){0};
    if (!m->drain || !source) {
        return;
    }
    uint32_t head = atomic_load_explicit(&m->drain->head, memory_order_relaxed);
    m->drain->sources[head % MOTECH_MUSIC_DRAIN_SONGS] = source;
    atomic_store_explicit(&m->drain->head, head + 1u, memory_order_release);
}

/** Tells whether the drain can take one more song and does not hold this one already. */
static int drain_check(const MoTechMusic *m, const MoTechMusicSource *source) {
    if (!m->drain || !source) {
        return MOTECH_OK;
    }
    uint32_t head = atomic_load_explicit(&m->drain->head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&m->drain->tail, memory_order_acquire);
    size_t held = head - tail;
    for (uint32_t i = tail; i != head; i++) {
        if (m->drain->sources[i % MOTECH_MUSIC_DRAIN_SONGS] == source) {
            return MOTECH_ERR_EXISTS;
        }
    }
    held += m->current.track.source ? 1u : 0u;
    held += m->fading.track.source ? 1u : 0u;
    return held < MOTECH_MUSIC_DRAIN_SONGS ? MOTECH_OK : MOTECH_ERR_FULL;
}

/** Ramps down what a deck last added, on top of what is left of an earlier cut, and empties it. */
static void cut_deck(MoTechMusic *m, MoTechMusicDeck *deck) {
    if (loaded(deck)) {
        for (size_t ch = 0; ch < MOTECH_MUSIC_CHANNELS; ch++) {
            int64_t left = (int64_t)m->cut[ch] * m->cut_left / m->declick;
            m->cut[ch] = (int32_t)left + deck->last[ch];
        }
        m->cut_left = m->declick;
    }
    release_deck(m, deck);
}

/** Lets go of what fades out and of the ramp of a cut, which nobody hears. */
static void drop_fading(MoTechMusic *m) {
    release_deck(m, &m->fading);
    m->cut_left = 0;
}

/** Hands the current track over to the fade out. One that was never heard is just dropped. */
static void retire_current(MoTechMusic *m, uint32_t fade) {
    if (!loaded(&m->current)) {
        return;
    }
    if (m->current.level > 0) {
        cut_deck(m, &m->fading);
        m->fading = m->current;
        m->fading.aim = 0;
        m->fading.step = ramp_step(m->fading.level, fade);
        m->current = (MoTechMusicDeck){0};
    }
    release_deck(m, &m->current);
}

/** Makes a track the current one, under the old one or after it. */
static int change_track(MoTechMusic *m, const MoTechMusicTrack *track, uint32_t fade_frames,
                        bool after) {
    bool given = m && m->rate != 0 && track;
    int rc = given ? track_check(track) : MOTECH_ERR_INVALID;
    if (rc != MOTECH_OK || plays(&m->current, track)) {
        return rc;
    }
    bool back = plays(&m->fading, track);
    rc = back ? MOTECH_OK : drain_check(m, track->source);
    if (rc != MOTECH_OK) {
        return rc;
    }
    uint32_t fade = fade_frames > m->declick ? fade_frames : m->declick;
    MoTechMusicDeck next = {
        .track = *track, .frame = track->start_frame, .rendered = track->start_frame};
    if (back) {
        next = m->fading;
        next.stopped = false;
        m->fading = (MoTechMusicDeck){0};
    }
    m->waits = after && !back;
    retire_current(m, fade);
    next.aim = FULL_LEVEL;
    next.step = ramp_step(FULL_LEVEL - next.level, m->waits ? m->declick : fade);
    m->current = next;
    return MOTECH_OK;
}

int motech_music_play(MoTechMusic *m, const MoTechMusicTrack *track, uint32_t fade_frames) {
    return change_track(m, track, fade_frames, false);
}

int motech_music_play_after(MoTechMusic *m, const MoTechMusicTrack *track, uint32_t fade_frames) {
    return change_track(m, track, fade_frames, true);
}

int motech_music_stop(MoTechMusic *m, uint32_t fade_frames) {
    if (!m || m->rate == 0) {
        return MOTECH_ERR_INVALID;
    }
    retire_current(m, fade_frames > m->declick ? fade_frames : m->declick);
    m->fading.stopped = loaded(&m->fading);
    if (m->hold_level == 0) {
        drop_fading(m);
    }
    return MOTECH_OK;
}

int motech_music_fade(MoTechMusic *m, float level, uint32_t fade_frames) {
    bool started = m && m->rate != 0;
    bool ranged = level >= 0.0f && level <= 1.0f;
    if (!started || !ranged) {
        return MOTECH_ERR_INVALID;
    }
    MoTechMusicDeck *deck = &m->current;
    if (!loaded(deck)) {
        return MOTECH_OK;
    }
    deck->aim = (uint32_t)(level * (float)FULL_LEVEL);
    if (m->waits && deck->aim == 0) {
        release_deck(m, deck);
        return MOTECH_OK;
    }
    bool longer = !m->waits && fade_frames > m->declick;
    uint32_t distance = deck->aim > deck->level ? deck->aim - deck->level : deck->level - deck->aim;
    deck->step = ramp_step(distance, longer ? fade_frames : m->declick);
    return MOTECH_OK;
}

int motech_music_hold(MoTechMusic *m, bool held) {
    if (!m || m->rate == 0) {
        return MOTECH_ERR_INVALID;
    }
    m->held = held;
    return MOTECH_OK;
}

/** Sends one side to a gain. Without a ramp it is there at once. */
static void aim_side(MoTechMusicSide *side, float gain, uint32_t ramp) {
    side->aim = (uint32_t)(gain * (float)FULL_LEVEL);
    if (ramp == 0) {
        side->level = side->aim;
        return;
    }
    bool up = side->aim > side->level;
    side->step = ramp_step(up ? side->aim - side->level : side->level - side->aim, ramp);
}

int motech_music_set_gain(MoTechMusic *m, float left, float right, uint32_t ramp_frames) {
    bool started = m && m->rate != 0;
    bool ranged = left >= 0.0f && left <= 1.0f && right >= 0.0f;
    if (!started || !ranged || !(right <= 1.0f)) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t ramp = ramp_frames > m->declick ? ramp_frames : m->declick;
    if (m->hold_level == 0 || !motech_music_active(m)) {
        ramp = 0;
    }
    aim_side(&m->sides[0], left, ramp);
    aim_side(&m->sides[1], right, ramp);
    return MOTECH_OK;
}

/** True when no sample of a rendered run is larger than a source may give. */
static bool samples_bounded(const int32_t *samples, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (samples[i] > MOTECH_MUSIC_SAMPLE_MAX || samples[i] < -MOTECH_MUSIC_SAMPLE_MAX) {
            return false;
        }
    }
    return true;
}

/** Renders the next block of a live song once the last one is used up. An ended song is emptied. */
static int render_block(MoTechMusic *m, MoTechMusicDeck *deck) {
    const MoTechMusicSource *source = deck->track.source;
    if (!source || deck->read < deck->ready) {
        return MOTECH_OK;
    }
    memset(deck->stereo, 0, sizeof deck->stereo);
    memset(deck->send, 0, sizeof deck->send);
    MoTechMusicBlock block = {.stereo = deck->stereo,
                              .send = deck->send,
                              .frames = MOTECH_MUSIC_RENDER_FRAMES,
                              .sample_rate = m->rate,
                              .frame = deck->rendered,
                              .starts = deck->ready == 0};
    int count = source->render(source->self, &block);
    if (count < 0) {
        return count;
    }
    uint32_t ready = (uint32_t)count;
    bool fits = ready <= MOTECH_MUSIC_RENDER_FRAMES;
    if (!fits || !samples_bounded(deck->stereo, (size_t)ready * 2u) ||
        !samples_bounded(deck->send, ready)) {
        return MOTECH_ERR_CONTRACT;
    }
    deck->rendered += ready;
    deck->ready = ready;
    deck->read = 0;
    if (ready == 0) {
        release_deck(m, deck);
    }
    return MOTECH_OK;
}

/** Moves a live deck one frame on and empties it past the last frame of a block cut short. */
static void advance_live(MoTechMusic *m, MoTechMusicDeck *deck) {
    deck->frame++;
    deck->read++;
    if (deck->read == deck->ready && deck->ready < MOTECH_MUSIC_RENDER_FRAMES) {
        release_deck(m, deck);
    }
}

/** Moves a deck one output frame on, wraps its loop and empties it past the end of a song. */
static void advance_samples(MoTechMusicDeck *deck, uint32_t rate) {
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

/** Reads the frame that a deck plays now: left, right and the effect send. */
static void read_deck(const MoTechMusicDeck *deck, int64_t *sample) {
    const MoTechPcm *p = deck->track.pcm;
    if (!p) {
        size_t left = (size_t)deck->read * 2u;
        sample[0] = deck->stereo[left];
        sample[1] = deck->stereo[left + 1u];
        sample[SEND] = deck->send[deck->read];
        return;
    }
    size_t left = deck->frame * p->channels;
    sample[0] = p->samples[left];
    sample[1] = p->samples[left + p->channels - 1u];
    sample[SEND] = 0;
}

/** Returns a level one step nearer to its aim. */
static uint32_t step_level(uint32_t level, uint32_t aim, uint32_t step) {
    if (level < aim) {
        return level + (step < aim - level ? step : aim - level);
    }
    return level - (step < level - aim ? step : level - aim);
}

/** Moves the level of a deck one step toward its aim and tells whether the deck ends there. */
static bool level_ends(MoTechMusicDeck *deck) {
    deck->level = step_level(deck->level, deck->aim, deck->step);
    return deck->aim == 0 && deck->level == 0;
}

/** Adds the next frame of a deck, if any. One at the end of its fade is let go, a failed one cut.
 */
static int play_deck(MoTechMusic *m, MoTechMusicDeck *deck, int64_t *frame) {
    if (!loaded(deck)) {
        return MOTECH_OK;
    }
    if (level_ends(deck)) {
        release_deck(m, deck);
        return MOTECH_OK;
    }
    int rc = render_block(m, deck);
    if (rc != MOTECH_OK) {
        cut_deck(m, deck);
        return rc;
    }
    if (!loaded(deck)) {
        return MOTECH_OK;
    }
    int64_t sample[MOTECH_MUSIC_CHANNELS];
    read_deck(deck, sample);
    for (size_t ch = 0; ch < MOTECH_MUSIC_CHANNELS; ch++) {
        deck->last[ch] = (int32_t)(sample[ch] * deck->level / FULL_LEVEL);
        frame[ch] += deck->last[ch];
    }
    if (deck->track.source) {
        advance_live(m, deck);
    } else {
        advance_samples(deck, m->rate);
    }
    return MOTECH_OK;
}

/** Ramps the hold toward its side and tells whether the transport moves in this frame. */
static bool hold_moves(MoTechMusic *m) {
    bool sounding = m->hold_level > 0;
    uint32_t aim = m->held ? 0 : FULL_LEVEL;
    m->hold_level = step_level(m->hold_level, aim, ramp_step(FULL_LEVEL, m->declick));
    if (sounding && m->hold_level == 0 && m->fading.stopped) {
        drop_fading(m);
    }
    return sounding || !m->held;
}

/** Moves the gain of both sides on and applies the hold, the sides and the gain of the mix. */
static void apply_gains(MoTechMusic *m, int64_t *frame, int64_t gain) {
    for (size_t side = 0; side < 2; side++) {
        MoTechMusicSide *s = &m->sides[side];
        s->level = step_level(s->level, s->aim, s->step);
    }
    const int64_t left = m->sides[0].level;
    const int64_t right = m->sides[1].level;
    const int64_t levels[MOTECH_MUSIC_CHANNELS] = {left, right, (left + right) / 2};
    for (size_t ch = 0; ch < MOTECH_MUSIC_CHANNELS; ch++) {
        frame[ch] = frame[ch] * m->hold_level / FULL_LEVEL * levels[ch] / FULL_LEVEL;
        frame[ch] = frame[ch] * gain / GAIN_UNITY;
    }
}

/** Adds one output frame of the whole transport to the sums and to an effect bus, if any. */
static int mix_frame(MoTechMusic *m, int32_t *sum, int32_t *send, int64_t gain) {
    if (!hold_moves(m)) {
        return MOTECH_OK;
    }
    int64_t frame[MOTECH_MUSIC_CHANNELS] = {0};
    int faded = play_deck(m, &m->fading, frame);
    bool sounding = loaded(&m->fading) || m->cut_left > 0;
    m->waits = m->waits && sounding;
    int played = m->waits ? MOTECH_OK : play_deck(m, &m->current, frame);
    if (m->cut_left > 0) {
        m->cut_left--;
        for (size_t ch = 0; ch < MOTECH_MUSIC_CHANNELS; ch++) {
            frame[ch] += (int64_t)m->cut[ch] * m->cut_left / m->declick;
        }
    }
    apply_gains(m, frame, gain);
    sum[0] += (int32_t)frame[0];
    sum[1] += (int32_t)frame[1];
    if (send) {
        *send += (int32_t)frame[SEND];
    }
    return faded != MOTECH_OK ? faded : played;
}

/** True when a level stands at its aim. */
static bool side_rests(const MoTechMusicSide *side) {
    return side->level == side->aim;
}

/** True when one live song plays at full level and no hold, fade, cut or gain moves. */
static bool rests(const MoTechMusic *m) {
    bool held = m->held || m->hold_level != FULL_LEVEL;
    bool alone = !loaded(&m->fading) && m->cut_left == 0 && !m->waits;
    bool sides = side_rests(&m->sides[0]) && side_rests(&m->sides[1]);
    const MoTechMusicDeck *deck = &m->current;
    bool full = deck->level == FULL_LEVEL && deck->aim == FULL_LEVEL;
    bool live = full && deck->track.source;
    bool still = sides && !held;
    return alone && still && live;
}

/**
 * Returns how many frames mix_run may add at once, 0 for none. The last frame of a block goes
 * through mix_frame, which ends the song or renders the next block.
 */
static size_t resting_frames(const MoTechMusic *m, size_t frames) {
    const MoTechMusicDeck *deck = &m->current;
    if (!rests(m) || deck->read + 1u >= deck->ready) {
        return 0;
    }
    size_t left = deck->ready - deck->read - 1u;
    return frames < left ? frames : left;
}

/** Adds frames of a transport that rests, as mix_frame does. */
static void mix_run(MoTechMusic *m, int32_t *sum, int32_t *send, size_t frames, int64_t gain) {
    MoTechMusicDeck *deck = &m->current;
    const int64_t left = m->sides[0].level;
    const int64_t right = m->sides[1].level;
    const int64_t middle = (left + right) / 2;
    const int32_t *stereo = deck->stereo + (size_t)deck->read * 2u;
    const int32_t *effect = deck->send + deck->read;
    for (size_t f = 0; f < frames; f++) {
        sum[f * 2u] += (int32_t)(stereo[f * 2u] * left / FULL_LEVEL * gain / GAIN_UNITY);
        sum[f * 2u + 1u] += (int32_t)(stereo[f * 2u + 1u] * right / FULL_LEVEL * gain / GAIN_UNITY);
    }
    for (size_t f = 0; send && f < frames; f++) {
        send[f] += (int32_t)(effect[f] * middle / FULL_LEVEL * gain / GAIN_UNITY);
    }
    deck->last[0] = stereo[(frames - 1u) * 2u];
    deck->last[1] = stereo[(frames - 1u) * 2u + 1u];
    deck->last[SEND] = effect[frames - 1u];
    deck->frame += frames;
    deck->read += (uint32_t)frames;
}

/** Adds frames to the sums and to an effect bus, if any, and returns the first failure. */
static int mix_buses(MoTechMusic *m, int32_t *sum, int32_t *send, size_t frames, float gain) {
    bool started = m && m->rate != 0;
    bool placed = frames == 0 || sum;
    bool bounded = frames <= (size_t)INT_MAX && isfinite(gain);
    if (!started || !placed || !bounded) {
        return MOTECH_ERR_INVALID;
    }
    float held_in = fminf(fmaxf(gain, 0.0f), 1.0f);
    int64_t q12 = (int64_t)lroundf(held_in * (float)GAIN_UNITY);
    int status = MOTECH_OK;
    for (size_t f = 0; f < frames;) {
        int32_t *effect = send ? send + f : nullptr;
        size_t run = resting_frames(m, frames - f);
        if (run > 0) {
            mix_run(m, sum + f * 2u, effect, run, q12);
            f += run;
            continue;
        }
        int rc = mix_frame(m, sum + f * 2u, effect, q12);
        status = status != MOTECH_OK ? status : rc;
        f++;
    }
    return status != MOTECH_OK ? status : (int)frames;
}

int motech_music_mix(MoTechMusic *m, int32_t *sum, size_t frames, float gain) {
    return mix_buses(m, sum, nullptr, frames, gain);
}

int motech_music_mix_send(MoTechMusic *m, int32_t *sum, int32_t *send, size_t frames, float gain) {
    if (frames > 0 && !send) {
        return MOTECH_ERR_INVALID;
    }
    return mix_buses(m, sum, send, frames, gain);
}

bool motech_music_uses(const MoTechMusic *m, const MoTechPcm *pcm) {
    if (!m || !pcm) {
        return false;
    }
    return m->current.track.pcm == pcm || m->fading.track.pcm == pcm;
}

bool motech_music_uses_source(const MoTechMusic *m, const MoTechMusicSource *source) {
    if (!m || !source) {
        return false;
    }
    return m->current.track.source == source || m->fading.track.source == source;
}

bool motech_music_active(const MoTechMusic *m) {
    if (!m) {
        return false;
    }
    return loaded(&m->current) || loaded(&m->fading) || m->cut_left > 0;
}

const MoTechPcm *motech_music_current(const MoTechMusic *m) {
    return m ? m->current.track.pcm : nullptr;
}

const MoTechMusicSource *motech_music_current_source(const MoTechMusic *m) {
    return m ? m->current.track.source : nullptr;
}

size_t motech_music_position(const MoTechMusic *m) {
    return m ? m->current.frame : 0;
}

MoTechMusicDrain *motech_music_drain_create(void) {
    return (MoTechMusicDrain *)calloc(1, sizeof(MoTechMusicDrain));
}

void motech_music_drain_destroy(MoTechMusicDrain *drain) {
    free(drain);
}

int motech_music_set_drain(MoTechMusic *m, MoTechMusicDrain *drain) {
    bool started = m && m->rate != 0;
    if (!started || !drain) {
        return MOTECH_ERR_INVALID;
    }
    if (m->drain || motech_music_active(m)) {
        return MOTECH_ERR_EXISTS;
    }
    m->drain = drain;
    return MOTECH_OK;
}

const MoTechMusicSource *motech_music_drain_next(MoTechMusicDrain *drain) {
    if (!drain) {
        return nullptr;
    }
    uint32_t tail = atomic_load_explicit(&drain->tail, memory_order_relaxed);
    if (tail == atomic_load_explicit(&drain->head, memory_order_acquire)) {
        return nullptr;
    }
    const MoTechMusicSource *source = drain->sources[tail % MOTECH_MUSIC_DRAIN_SONGS];
    atomic_store_explicit(&drain->tail, tail + 1u, memory_order_release);
    return source;
}
