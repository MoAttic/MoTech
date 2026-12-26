#include "motech/audio_spatial.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>

#include "internal.h"

constexpr float TURN_RAD = 6.28318530718f;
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
constexpr float FULL_SCALE = 1.0f;

constexpr size_t HOOKS_BYTES = MOTECH_TABLE_BYTES_THROUGH(MoTechSpatialHooks, hrtf);

/** The speakers of a layout and how much of the left and the right channel each one plays. */
typedef struct SpeakerFeeds {
    size_t channels;
    float feeds[MOTECH_SPATIAL_MAX_CHANNELS][2];
} SpeakerFeeds;

/* By MoTechSpeakerLayout. A layout without channels is one that the output stage refuses. */
static const SpeakerFeeds LAYOUTS[MOTECH_SPEAKERS_COUNT] = {
    [MOTECH_SPEAKERS_HEADPHONES] = {2, {{1.0f, 0.0f}, {0.0f, 1.0f}}},
    [MOTECH_SPEAKERS_STEREO] = {2, {{1.0f, 0.0f}, {0.0f, 1.0f}}},
    [MOTECH_SPEAKERS_SURROUND51] =
        {6, {{1.0f, 0.0f}, {0.0f, 1.0f}, {0.35f, 0.35f}, {0.0f, 0.0f}, {0.5f, 0.0f}, {0.0f, 0.5f}}},
    [MOTECH_SPEAKERS_SURROUND71] = {8,
                                    {{1.0f, 0.0f},
                                     {0.0f, 1.0f},
                                     {0.35f, 0.35f},
                                     {0.0f, 0.0f},
                                     {0.35f, 0.0f},
                                     {0.0f, 0.35f},
                                     {0.5f, 0.0f},
                                     {0.0f, 0.5f}}},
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

/** True when every member of an emitter is in range. */
static bool emitter_valid(const MoTechSpatialEmitter *e) {
    bool placed = is_place(e->position) && is_amount(e->radius) && is_amount(e->gain);
    if (!placed || e->curve >= MOTECH_SPATIAL_CURVE_COUNT) {
        return false;
    }
    bool distanced = is_amount(e->distance) && e->distance > 0.0f && is_amount(e->power);
    bool curved = distanced && e->power > 0.0f;
    return e->curve == MOTECH_SPATIAL_CURVE_NONE || curved;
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
    if (beside < radius) {
        side *= beside / radius;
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

/** True when a block and its placement can be rendered. */
static bool render_valid(const MoTechSpatialPlacement *p, const MoTechSpatialBlock *b) {
    bool unset = !p || !b || b->sample_rate == 0;
    if (unset || b->frames > (size_t)INT_MAX) {
        return false;
    }
    bool amounts = is_amount(p->attenuation) && is_amount(p->left) && is_amount(p->right);
    if (!amounts || !is_cutoff(p->cutoff_hz)) {
        return false;
    }
    if (b->frames == 0) {
        return true;
    }
    return b->mono && b->stereo && motech_audio_all_finite(b->mono, b->frames);
}

/** Starts a fresh voice at its placement, with no glide. */
static void start_voice(MoTechSpatialVoice *voice, const MoTechSpatialPlacement *placement) {
    if (!voice->started) {
        voice->level = placement->attenuation;
        voice->left = placement->left;
        voice->right = placement->right;
        voice->started = true;
    }
}

/** Adds a block to the bus by the left and right gains of the voice. */
static void split_block(MoTechSpatialVoice *voice, const MoTechSpatialPlacement *placement,
                        const MoTechSpatialBlock *block, float glide) {
    for (size_t f = 0; f < block->frames; f++) {
        voice->left = glide_step(voice->left, placement->left, glide);
        voice->right = glide_step(voice->right, placement->right, glide);
        block->stereo[f * 2u] += block->mono[f] * voice->left;
        block->stereo[f * 2u + 1u] += block->mono[f] * voice->right;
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
    start_voice(voice, placement);
    float glide = expf(-GLIDE_PER_SECOND / (float)block->sample_rate);
    float keep = pole_keep(placement->cutoff_hz, block->sample_rate);
    float dry[MOTECH_SPATIAL_HOOK_FRAMES];
    for (size_t done = 0; done < block->frames;) {
        size_t rest = block->frames - done;
        size_t count = rest < MOTECH_SPATIAL_HOOK_FRAMES ? rest : MOTECH_SPATIAL_HOOK_FRAMES;
        for (size_t f = 0; f < count; f++) {
            voice->low = pole_step(voice->low, block->mono[done + f], keep);
            voice->level = glide_step(voice->level, placement->attenuation, glide);
            dry[f] = voice->low * voice->level;
        }
        MoTechSpatialBlock part = {dry, block->stereo + done * 2u, count, block->sample_rate};
        if (hooks && hooks->hrtf) {
            rc = hooks->hrtf(hooks->self, voice, placement, &part);
            if (rc != MOTECH_OK) {
                return rc;
            }
        } else {
            split_block(voice, placement, &part, glide);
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

/** Holds a sample within full scale. */
static float clamp_sample(float sample) {
    return fmaxf(-FULL_SCALE, fminf(sample, FULL_SCALE));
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
        /* Clamped on the way in too, so no huge sample leaves the float range in the filters. */
        float frame[2] = {clamp_sample(mix[f * 2u]), clamp_sample(mix[f * 2u + 1u])};
        if (output->length > 0) {
            crossfeed_frame(output, frame);
        }
        for (size_t ch = 0; ch < speakers->channels; ch++) {
            const float *feed = speakers->feeds[ch];
            out[f * speakers->channels + ch] =
                clamp_sample(frame[0] * feed[0] + frame[1] * feed[1]);
        }
    }
    return (int)frames;
}
