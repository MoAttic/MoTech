/* The reader of a voice: the curve between samples and the run over steady frames. */
#include "motech/voice_run.h"

/* A place is split into whole frames and this many bits of the way to the next. */
constexpr unsigned CURVE_BITS = 16;
constexpr int64_t CURVE_ONE = (int64_t)1 << CURVE_BITS;
/* The source frames around a place: one before it, the two it lies between and one after them. */
constexpr size_t TAPS = 4;
/* What each of them weighs in the cubic and the square part of a Catmull-Rom curve, doubled. */
static const int64_t CUBIC[TAPS] = {-1, 3, -3, 1};
static const int64_t SQUARE[TAPS] = {2, -5, 4, -1};

/** Divides by a power of two and rounds toward minus infinity. */
static int64_t floor_div(int64_t v, int64_t d) {
    return v / d - (v % d < 0);
}

/** Returns the way of a place to the next source frame in Q16. */
static int64_t place_way(uint64_t pos) {
    const unsigned under = MOTECH_VOICE_PLACE_BITS - CURVE_BITS;
    return (int64_t)((pos >> under) & (uint64_t)(CURVE_ONE - 1));
}

/** Adds up the samples by their weights. */
static int64_t weigh(const int32_t tap[TAPS], const int64_t weights[TAPS]) {
    int64_t sum = 0;
    for (size_t i = 0; i < TAPS; i++) {
        sum += tap[i] * weights[i];
    }
    return sum;
}

/** Follows the curve between the middle two of the samples. */
static int32_t curve(const int32_t tap[TAPS], int64_t way) {
    int64_t acc = floor_div(weigh(tap, CUBIC) * way, CURVE_ONE) + weigh(tap, SQUARE);
    acc = floor_div(acc * way, CURVE_ONE) + tap[2] - tap[0];
    acc = floor_div(acc * way, CURVE_ONE);
    acc = tap[1] + floor_div(acc, 2);
    if (acc > INT16_MAX) {
        return INT16_MAX;
    }
    return acc < INT16_MIN ? INT16_MIN : (int32_t)acc;
}

/** Returns the source frame behind the last one that the cursor reads. */
static size_t cursor_end(const MoTechVoiceCursor *c) {
    return c->loop ? c->loop_end : c->pcm->frames;
}

/** Returns the source frame that is heard one before behind, which may be 0 or past the end. */
static size_t frame_before(const MoTechVoiceCursor *c, size_t behind) {
    const size_t end = cursor_end(c);
    if (behind == 0) {
        return c->loop && c->loop_start == 0 ? end - 1u : 0;
    }
    if (behind <= end) {
        return behind - 1u;
    }
    return c->loop ? c->loop_start + (behind - 1u - end) % (end - c->loop_start) : end - 1u;
}

int32_t motech_voice_read(const MoTechVoiceCursor *cursor, uint32_t channel) {
    const MoTechPcm *pcm = cursor->pcm;
    const size_t at = (size_t)(cursor->pos >> MOTECH_VOICE_PLACE_BITS);
    int32_t tap[TAPS];
    for (size_t i = 0; i < TAPS; i++) {
        tap[i] = pcm->samples[frame_before(cursor, at + i) * pcm->channels + channel];
    }
    return curve(tap, place_way(cursor->pos));
}

size_t motech_voice_run_frames(const MoTechVoiceCursor *cursor, size_t frames) {
    const size_t at = (size_t)(cursor->pos >> MOTECH_VOICE_PLACE_BITS);
    /* The curve reads one frame before the place and two behind it. */
    const size_t end = cursor_end(cursor);
    const bool clear = at >= 1 && end > 2 && at < end - 2;
    if (!clear || cursor->pcm->channels != 1) {
        return 0;
    }
    const uint64_t way = ((uint64_t)(end - 2) << MOTECH_VOICE_PLACE_BITS) - 1u - cursor->pos;
    /* The frame at the place itself is clear, and so is each one that a step still reaches. */
    const uint64_t more = cursor->step == 0 ? UINT64_MAX - 1u : way / cursor->step;
    return more + 1u < frames ? (size_t)more + 1u : frames;
}

int32_t motech_voice_run(MoTechVoiceCursor *cursor, const MoTechVoiceWeights *weights,
                         const MoTechVoiceBus *bus, size_t frames) {
    const int16_t *samples = cursor->pcm->samples;
    const MoTechVoiceWeights w = *weights;
    const uint64_t step = cursor->step;
    float *stereo = bus->stereo;
    float *send = bus->send;
    uint64_t pos = cursor->pos;
    int32_t last = 0;
    for (size_t f = 0; f < frames; f++) {
        const int16_t *s = samples + (size_t)(pos >> MOTECH_VOICE_PLACE_BITS) - 1;
        int32_t tap[TAPS];
        for (size_t i = 0; i < TAPS; i++) {
            tap[i] = s[i];
        }
        last = curve(tap, place_way(pos));
        const float heard = (float)last;
        stereo[f * 2u] += heard * w.left;
        stereo[f * 2u + 1u] += heard * w.right;
        send[f] += heard * w.send;
        pos += step;
    }
    cursor->pos = pos;
    return last;
}
