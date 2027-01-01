#include "motech/audio_spatial.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#include "internal.h"

constexpr float TURN_RAD = 6.28318530718f;
constexpr float QUARTER_TURN_RAD = 1.57079632679f;
constexpr float EIGHTH_TURN_RAD = 0.78539816340f;
/* One over the time constant of a glide. A jump of a gain is all but done after 5 of them. */
constexpr float GLIDE_PER_SECOND = 750.0f;
/* A glide this close to its end is there, and a filter below the other one is silent. */
constexpr float GLIDE_DONE = 0x1p-20f;
constexpr float FILTER_SILENCE = 0x1p-80f;
/* The way round the head to the far ear lasts 1/3000 of a second and dulls the sound. */
constexpr uint32_t FAR_EAR_PER_SECOND = 3000;
constexpr float FAR_EAR_CUTOFF_HZ = 3291.0f;
constexpr float NEAR_EAR_GAIN = 0.78f;
constexpr float FAR_EAR_GAIN = 0.3f;
/* The bound of a sample on its way into the output stage: twice as much is still a float. */
constexpr float SAMPLE_BOUND = FLT_MAX / 2.0f;
constexpr size_t MAX_RING_SPEAKERS = 7;

static_assert(MOTECH_SPATIAL_MAX_CHANNELS == MOTECH_AUDIO_MAX_CHANNELS,
              "the limiter takes the bus of every layout");

constexpr size_t HOOKS_BYTES = MOTECH_TABLE_BYTES_THROUGH(MoTechSpatialHooks, hrtf);

/** One speaker of a ring and the azimuth where it stands. */
typedef struct Speaker {
    size_t channel;
    float azimuth;
} Speaker;

/**
 * The speakers of a layout: how much of the left and the right channel each one plays of a stereo
 * bus, and the ring that a positioned voice goes round. Two channels have no ring.
 */
typedef struct SpeakerFeeds {
    size_t channels;
    float feeds[MOTECH_SPATIAL_MAX_CHANNELS][2];
    size_t ring_count;
    Speaker ring[MAX_RING_SPEAKERS]; /* from the left behind over the front to the right behind */
} SpeakerFeeds;

/*
 * By MoTechSpeakerLayout. A layout without channels is one that the output stage refuses. The
 * speakers stand at 30 and 110 degrees for 5.1 and at 30, 90 and 150 degrees for 7.1.
 */
static const SpeakerFeeds LAYOUTS[MOTECH_SPEAKERS_COUNT] = {
    [MOTECH_SPEAKERS_HEADPHONES] = {.channels = 2, .feeds = {{1.0f, 0.0f}, {0.0f, 1.0f}}},
    [MOTECH_SPEAKERS_STEREO] = {.channels = 2, .feeds = {{1.0f, 0.0f}, {0.0f, 1.0f}}},
    [MOTECH_SPEAKERS_SURROUND51] =
        {.channels = 6,
         .feeds =
             {{1.0f, 0.0f}, {0.0f, 1.0f}, {0.35f, 0.35f}, {0.0f, 0.0f}, {0.5f, 0.0f}, {0.0f, 0.5f}},
         .ring_count = 5,
         .ring =
             {{4, -1.91986218f}, {0, -0.52359878f}, {2, 0.0f}, {1, 0.52359878f}, {5, 1.91986218f}}},
    [MOTECH_SPEAKERS_SURROUND71] = {.channels = 8,
                                    .feeds = {{1.0f, 0.0f},
                                              {0.0f, 1.0f},
                                              {0.35f, 0.35f},
                                              {0.0f, 0.0f},
                                              {0.35f, 0.0f},
                                              {0.0f, 0.35f},
                                              {0.5f, 0.0f},
                                              {0.0f, 0.5f}},
                                    .ring_count = 7,
                                    .ring = {{4, -2.61799388f},
                                             {6, -1.57079633f},
                                             {0, -0.52359878f},
                                             {2, 0.0f},
                                             {1, 0.52359878f},
                                             {7, 1.57079633f},
                                             {5, 2.61799388f}}},
};

/** The output stage. The delay is a ring of stereo frames and only headphones have one. */
struct MoTechSpatialOutput {
    const SpeakerFeeds *speakers;
    size_t length; /* frames of the ring, 0 without one */
    size_t at;     /* the next frame to write */
    size_t whole;  /* the delay is whole + part frames */
    float part;
    float keep; /* what the low pass keeps of itself each frame */
    float low[2];
    float delay[];
};

/** The seat set. One block holds the listeners and behind them their seats. */
struct MoTechSpatialSeats {
    size_t capacity;
    size_t count;
    uint32_t *seats;
    MoTechSpatialListener listeners[];
};

/* The bytes that one seat of capacity takes. */
constexpr size_t SEAT_BYTES = sizeof(MoTechSpatialListener) + sizeof(uint32_t);
static_assert(alignof(MoTechSpatialListener) >= alignof(uint32_t),
              "the seats start right behind the listeners");

/** The axes of a head, each of unit length. */
typedef struct HeadFrame {
    MoTechVec3 right;
    MoTechVec3 front;
    MoTechVec3 top;
} HeadFrame;

/** What a one pole filter keeps of itself each frame. An open path keeps nothing. */
static float pole_keep(float cutoff_hz, uint32_t sample_rate) {
    return expf(-TURN_RAD * cutoff_hz / (float)sample_rate);
}

/** Moves a one pole filter by one sample. It ends in silence, so it never idles on subnormals. */
static float pole_step(float state, float sample, float keep) {
    /* In double: the difference of two huge samples would leave the float range. */
    float next = (float)((double)sample + (double)keep * ((double)state - (double)sample));
    return fabsf(next) < FILTER_SILENCE ? 0.0f : next;
}

/** Moves a gain by one frame towards its target. */
static float glide_step(float value, float target, float keep) {
    float next = target + keep * (value - target);
    return fabsf(next - target) < GLIDE_DONE ? target : next;
}

/** True for a finite number that is not negative. */
static bool is_amount(float value) {
    return isfinite(value) && value >= 0.0f;
}

/** True for a cutoff above 0, which may be infinite. */
static bool is_cutoff(float hz) {
    return hz > 0.0f;
}

/** True when the three components are finite. */
static bool is_place(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** Checks the prefix of the hooks. None at all are fine. */
static int hooks_check(const MoTechSpatialHooks *hooks) {
    return hooks ? motech_table_check(&hooks->table, HOOKS_BYTES) : MOTECH_OK;
}

/** Builds the axes of a listener, or returns false when it has no direction. */
static bool head_frame(const MoTechSpatialListener *listener, HeadFrame *out) {
    MoTechVec3 up = motech_vec3_normalize(listener->up);
    out->front = motech_vec3_normalize(listener->forward);
    out->right = motech_vec3_normalize(motech_vec3_cross(out->front, up));
    out->top = motech_vec3_cross(out->right, out->front);
    return motech_vec3_dot(out->right, out->right) > 0.0f;
}

/** True when a listener has a place and a direction. */
static bool listener_valid(const MoTechSpatialListener *listener) {
    HeadFrame frame;
    return is_place(listener->position) && head_frame(listener, &frame);
}

int motech_spatial_seats_create(size_t capacity, MoTechSpatialSeats **out) {
    if (!out) {
        return MOTECH_ERR_INVALID;
    }
    *out = nullptr;
    if (capacity == 0 || capacity > (SIZE_MAX - sizeof(MoTechSpatialSeats)) / SEAT_BYTES) {
        return MOTECH_ERR_INVALID;
    }
    MoTechSpatialSeats *made =
        (MoTechSpatialSeats *)calloc(1, sizeof(MoTechSpatialSeats) + capacity * SEAT_BYTES);
    if (!made) {
        return MOTECH_ERR_NOMEM;
    }
    made->capacity = capacity;
    made->seats = (uint32_t *)(made->listeners + capacity);
    *out = made;
    return MOTECH_OK;
}

void motech_spatial_seats_destroy(MoTechSpatialSeats *seats) {
    free(seats);
}

int motech_spatial_seat_set(MoTechSpatialSeats *seats, uint32_t seat,
                            const MoTechSpatialListener *listener) {
    bool given = seats && listener && seat < seats->capacity;
    if (!given || !listener_valid(listener)) {
        return MOTECH_ERR_INVALID;
    }
    size_t at = 0;
    while (at < seats->count && seats->seats[at] < seat) {
        at++;
    }
    if (at == seats->count || seats->seats[at] != seat) {
        for (size_t i = seats->count; i > at; i--) {
            seats->listeners[i] = seats->listeners[i - 1u];
            seats->seats[i] = seats->seats[i - 1u];
        }
        seats->count++;
    }
    seats->listeners[at] = *listener;
    seats->seats[at] = seat;
    return MOTECH_OK;
}

void motech_spatial_seats_clear(MoTechSpatialSeats *seats) {
    if (seats) {
        seats->count = 0;
    }
}

size_t motech_spatial_seats_count(const MoTechSpatialSeats *seats) {
    return seats ? seats->count : 0;
}

const MoTechSpatialListener *motech_spatial_seats_listeners(const MoTechSpatialSeats *seats) {
    return seats ? seats->listeners : nullptr;
}

const uint32_t *motech_spatial_seats_indices(const MoTechSpatialSeats *seats) {
    return seats ? seats->seats : nullptr;
}

/** True when the members that shape the fade of an emitter are in range. */
static bool curve_valid(const MoTechSpatialEmitter *e) {
    if (e->curve == MOTECH_SPATIAL_CURVE_NONE) {
        return true;
    }
    bool distanced = is_amount(e->distance) && e->distance > 0.0f;
    if (!distanced) {
        return false;
    }
    if (e->curve == MOTECH_SPATIAL_CURVE_LINEAR) {
        return is_amount(e->floor) && e->floor <= 1.0f;
    }
    return is_amount(e->power) && e->power > 0.0f;
}

/** True when every member of an emitter is in range. */
static bool emitter_valid(const MoTechSpatialEmitter *e) {
    bool placed = is_place(e->position) && is_amount(e->radius) && is_amount(e->gain);
    return placed && e->curve < MOTECH_SPATIAL_CURVE_COUNT && curve_valid(e);
}

/** The fade of an emitter at a distance, from 0 to 1. */
static float fade_at(const MoTechSpatialEmitter *e, float distance) {
    if (e->curve == MOTECH_SPATIAL_CURVE_NONE) {
        return 1.0f;
    }
    float ratio = distance / e->distance;
    if (e->curve == MOTECH_SPATIAL_CURVE_RANGE) {
        return ratio < 1.0f ? powf(1.0f - ratio * ratio, e->power) : 0.0f;
    }
    if (e->curve == MOTECH_SPATIAL_CURVE_LINEAR) {
        return ratio < 1.0f ? e->floor + (1.0f - e->floor) * (1.0f - ratio) : e->floor;
    }
    return ratio > 1.0f ? 1.0f / (1.0f + e->power * (ratio - 1.0f)) : 1.0f;
}

/** Finds the nearest listener and its axes. Every listener has to be valid, near or not. */
static bool find_listener(const MoTechSpatialScene *scene, MoTechVec3 source,
                          MoTechSpatialPlacement *out, HeadFrame *head) {
    for (size_t i = 0; i < scene->count; i++) {
        const MoTechSpatialListener *listener = &scene->listeners[i];
        HeadFrame frame;
        if (!is_place(listener->position) || !head_frame(listener, &frame)) {
            return false;
        }
        MoTechVec3 offset = motech_vec3_sub(source, listener->position);
        float distance = fminf(motech_vec3_length(offset), FLT_MAX);
        if (i == 0 || distance < out->distance) {
            out->listener = i;
            out->distance = distance;
            *head = frame;
        }
    }
    return scene->count > 0;
}

/** Writes the angles of a sound and its split between the sides, along a quarter circle. */
static void aim(MoTechVec3 offset, const HeadFrame *head, float radius,
                MoTechSpatialPlacement *out) {
    MoTechVec3 way = motech_vec3_normalize(offset);
    float lateral = motech_vec3_dot(way, head->right);
    float ahead = motech_vec3_dot(way, head->front);
    float level = hypotf(lateral, ahead);
    out->azimuth = atan2f(lateral, ahead);
    out->elevation = atan2f(motech_vec3_dot(way, head->top), level);
    float side = level > 0.0f ? fminf(fabsf(lateral) / level, 1.0f) : 0.0f;
    float beside = level * out->distance; /* how far the sound is from the axis of the head */
    out->focus = level > 0.0f ? 1.0f : 0.0f;
    if (beside < radius) {
        out->focus = beside / radius;
        side *= out->focus;
    }
    /* The middle and the far side are exact: rounding tips neither ear nor leaks into the other. */
    float loud = sinf((1.0f + side) * EIGHTH_TURN_RAD);
    float quiet = side > 0.0f ? cosf((1.0f + side) * EIGHTH_TURN_RAD) : loud;
    quiet = side < 1.0f ? fminf(quiet, loud) : 0.0f;
    out->left = lateral > 0.0f ? quiet : loud;
    out->right = lateral > 0.0f ? loud : quiet;
    out->gain = loud * out->attenuation;
    out->pan = copysignf(1.0f - quiet / loud, lateral);
}

/** Asks the hook what stands in the way of a sound. */
static int ask_occlusion(const MoTechSpatialHooks *hooks, MoTechVec3 ear, MoTechVec3 source,
                         MoTechSpatialPlacement *placed) {
    /* No number is in range here, so a hook that leaves a member out is refused. */
    MoTechSpatialOcclusion found = {.gain = NAN, .cutoff_hz = NAN};
    int rc = hooks->occlude(hooks->self, ear, source, &found);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!is_amount(found.gain) || found.gain > 1.0f || !is_cutoff(found.cutoff_hz)) {
        return MOTECH_ERR_CONTRACT;
    }
    placed->attenuation *= found.gain;
    placed->cutoff_hz = found.cutoff_hz;
    return MOTECH_OK;
}

int motech_spatial_place(const MoTechSpatialScene *scene, const MoTechSpatialEmitter *emitter,
                         MoTechSpatialPlacement *out) {
    bool unset = !scene || !scene->listeners || !emitter;
    if (unset || !out || !emitter_valid(emitter)) {
        return MOTECH_ERR_INVALID;
    }
    int rc = hooks_check(scene->hooks);
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechSpatialPlacement placed = {.cutoff_hz = INFINITY};
    HeadFrame head = {0};
    if (!find_listener(scene, emitter->position, &placed, &head)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechVec3 ear = scene->listeners[placed.listener].position;
    placed.attenuation = emitter->gain * fade_at(emitter, placed.distance);
    if (placed.attenuation > 0.0f && scene->hooks && scene->hooks->occlude) {
        rc = ask_occlusion(scene->hooks, ear, emitter->position, &placed);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    aim(motech_vec3_sub(emitter->position, ear), &head, emitter->radius, &placed);
    *out = placed;
    return MOTECH_OK;
}

/** True when every member of a placement that a render reads is in range. */
static bool placement_valid(const MoTechSpatialPlacement *p) {
    bool amounts = is_amount(p->attenuation) && is_amount(p->left) && is_amount(p->right);
    bool aimed = isfinite(p->azimuth) && is_amount(p->focus) && p->focus <= 1.0f;
    return amounts && aimed && is_cutoff(p->cutoff_hz);
}

/** True when a block names speakers, a rate and samples that can be rendered. */
static bool block_valid(const MoTechSpatialBlock *b) {
    bool sized = b->sample_rate > 0 && b->frames <= (size_t)INT_MAX;
    bool speakers = b->layout < MOTECH_SPEAKERS_COUNT && LAYOUTS[b->layout].channels > 0;
    if (!sized || !speakers) {
        return false;
    }
    bool stored = b->mono && b->bus;
    bool readable = stored && motech_audio_all_finite(b->mono, b->frames);
    return b->frames == 0 || readable;
}

/** True when a block can be rendered at a placement. */
static bool render_valid(const MoTechSpatialPlacement *p, const MoTechSpatialBlock *b) {
    bool given = p && b;
    return given && placement_valid(p) && block_valid(b);
}

/** Splits an azimuth over the two speakers of a ring around it, along a quarter circle. */
static void aim_ring(const SpeakerFeeds *speakers, float azimuth, float *gains) {
    /* The last speaker at or before the azimuth. Before the first one it is the last of the ring.
     */
    size_t before = speakers->ring_count - 1u;
    for (size_t i = 0; i < speakers->ring_count; i++) {
        before = azimuth >= speakers->ring[i].azimuth ? i : before;
    }
    const Speaker *from = &speakers->ring[before];
    const Speaker *to = &speakers->ring[(before + 1u) % speakers->ring_count];
    float width = to->azimuth - from->azimuth;
    width += width < 0.0f ? TURN_RAD : 0.0f;
    float way = azimuth - from->azimuth;
    way += way < 0.0f ? TURN_RAD : 0.0f;
    float turn = fminf(way / width, 1.0f) * QUARTER_TURN_RAD;
    gains[from->channel] = fmaxf(cosf(turn), 0.0f);
    gains[to->channel] = sinf(turn);
}

/** Writes the gain of each channel of a layout for a placement. */
static void aim_channels(const SpeakerFeeds *speakers, const MoTechSpatialPlacement *p,
                         float *gains) {
    if (speakers->ring_count == 0) {
        gains[0] = p->left;
        gains[1] = p->right;
        return;
    }
    aim_ring(speakers, p->azimuth, gains);
    /* What has no direction is shared by the whole ring. Powers add up, so they are blended. */
    float shared = (1.0f - p->focus) / (float)speakers->ring_count;
    for (size_t i = 0; i < speakers->ring_count; i++) {
        float *gain = &gains[speakers->ring[i].channel];
        *gain = sqrtf(p->focus * *gain * *gain + shared);
    }
}

/** Starts a fresh voice at its placement, with no glide. */
static void start_voice(MoTechSpatialVoice *voice, float level, const float *gains) {
    if (!voice->started) {
        voice->level = level;
        for (size_t ch = 0; ch < MOTECH_SPATIAL_MAX_CHANNELS; ch++) {
            voice->gains[ch] = gains[ch];
        }
        voice->started = true;
    }
}

/** What a glide keeps of its way each frame. */
static float glide_keep(uint32_t sample_rate) {
    return expf(-GLIDE_PER_SECOND / (float)sample_rate);
}

/** Writes a block behind the low pass and at the gliding level of its placement. */
static void dull_block(MoTechSpatialVoice *voice, const MoTechSpatialPlacement *placement,
                       const MoTechSpatialBlock *block, float *out) {
    float glide = glide_keep(block->sample_rate);
    float keep = pole_keep(placement->cutoff_hz, block->sample_rate);
    for (size_t f = 0; f < block->frames; f++) {
        voice->low = pole_step(voice->low, block->mono[f], keep);
        voice->level = glide_step(voice->level, placement->attenuation, glide);
        out[f] = voice->low * voice->level;
    }
}

/** Adds a block to the bus while the gains of the voice glide to those of its placement. */
static void split_block(MoTechSpatialVoice *voice, const float *gains,
                        const MoTechSpatialBlock *block, float glide) {
    size_t channels = LAYOUTS[block->layout].channels;
    for (size_t f = 0; f < block->frames; f++) {
        for (size_t ch = 0; ch < channels; ch++) {
            voice->gains[ch] = glide_step(voice->gains[ch], gains[ch], glide);
            block->bus[f * channels + ch] += block->mono[f] * voice->gains[ch];
        }
    }
}

int motech_spatial_voice_render(MoTechSpatialVoice *voice, const MoTechSpatialPlacement *placement,
                                const MoTechSpatialBlock *block, const MoTechSpatialHooks *hooks) {
    if (!voice || !render_valid(placement, block)) {
        return MOTECH_ERR_INVALID;
    }
    int rc = hooks_check(hooks);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const SpeakerFeeds *speakers = &LAYOUTS[block->layout];
    float gains[MOTECH_SPATIAL_MAX_CHANNELS] = {0};
    aim_channels(speakers, placement, gains);
    start_voice(voice, placement->attenuation, gains);
    bool hooked = hooks && hooks->hrtf && speakers->ring_count == 0;
    float glide = glide_keep(block->sample_rate);
    float dry[MOTECH_SPATIAL_HOOK_FRAMES];
    for (size_t done = 0; done < block->frames;) {
        size_t rest = block->frames - done;
        size_t count = rest < MOTECH_SPATIAL_HOOK_FRAMES ? rest : MOTECH_SPATIAL_HOOK_FRAMES;
        MoTechSpatialBlock part = *block;
        part.mono = block->mono + done;
        part.bus = block->bus + done * speakers->channels;
        part.frames = count;
        dull_block(voice, placement, &part, dry);
        part.mono = dry;
        if (hooked) {
            rc = hooks->hrtf(hooks->self, voice, placement, &part);
            if (rc != MOTECH_OK) {
                return rc;
            }
        } else {
            split_block(voice, gains, &part, glide);
        }
        done += count;
    }
    return (int)block->frames;
}

int motech_spatial_output_create(uint32_t layout, uint32_t sample_rate, MoTechSpatialOutput **out) {
    if (!out) {
        return MOTECH_ERR_INVALID;
    }
    *out = nullptr;
    if (sample_rate == 0 || layout >= MOTECH_SPEAKERS_COUNT || LAYOUTS[layout].channels == 0) {
        return MOTECH_ERR_INVALID;
    }
    size_t whole = sample_rate / FAR_EAR_PER_SECOND;
    /* The frame being written, the whole frames before it and one more to blend the part with. */
    size_t length = layout == MOTECH_SPEAKERS_HEADPHONES ? whole + 2u : 0;
    MoTechSpatialOutput *made =
        (MoTechSpatialOutput *)calloc(1, sizeof(MoTechSpatialOutput) + length * 2u * sizeof(float));
    if (!made) {
        return MOTECH_ERR_NOMEM;
    }
    made->speakers = &LAYOUTS[layout];
    made->length = length;
    made->whole = whole;
    made->part = (float)(sample_rate % FAR_EAR_PER_SECOND) / (float)FAR_EAR_PER_SECOND;
    made->keep = pole_keep(FAR_EAR_CUTOFF_HZ, sample_rate);
    *out = made;
    return MOTECH_OK;
}

void motech_spatial_output_destroy(MoTechSpatialOutput *output) {
    free(output);
}

size_t motech_spatial_output_channels(const MoTechSpatialOutput *output) {
    return output ? output->speakers->channels : 0;
}

/** Holds a sample where the sums of the stage stay floats, far above any full scale. */
static float bound_sample(float sample) {
    return fmaxf(-SAMPLE_BOUND, fminf(sample, SAMPLE_BOUND));
}

/** Gives each ear its own channel and the late, dull sound of the other one. */
static void crossfeed_frame(MoTechSpatialOutput *o, float frame[2]) {
    size_t late = (o->at + o->length - o->whole) % o->length;
    size_t later = (late + o->length - 1u) % o->length;
    float far_ear[2];
    for (size_t ch = 0; ch < 2u; ch++) {
        o->delay[o->at * 2u + ch] = frame[ch];
        float a = o->delay[late * 2u + ch];
        float b = o->delay[later * 2u + ch];
        o->low[ch] = pole_step(o->low[ch], a + (b - a) * o->part, o->keep);
        far_ear[1u - ch] = o->low[ch];
    }
    for (size_t ch = 0; ch < 2u; ch++) {
        frame[ch] = frame[ch] * NEAR_EAR_GAIN + far_ear[ch] * FAR_EAR_GAIN;
    }
    o->at = (o->at + 1u) % o->length;
}

int motech_spatial_output_apply(MoTechSpatialOutput *output, const float *mix, float *out,
                                size_t frames) {
    bool no_buffer = !mix || !out;
    bool unbuffered = frames > 0 && no_buffer;
    bool misshapen = !output || frames > (size_t)INT_MAX || unbuffered;
    if (misshapen || !motech_audio_all_finite(mix, frames * 2u)) {
        return MOTECH_ERR_INVALID;
    }
    const SpeakerFeeds *speakers = output->speakers;
    for (size_t f = 0; f < frames; f++) {
        float frame[2] = {bound_sample(mix[f * 2u]), bound_sample(mix[f * 2u + 1u])};
        if (output->length > 0) {
            crossfeed_frame(output, frame);
        }
        for (size_t ch = 0; ch < speakers->channels; ch++) {
            const float *feed = speakers->feeds[ch];
            out[f * speakers->channels + ch] = frame[0] * feed[0] + frame[1] * feed[1];
        }
    }
    return (int)frames;
}
