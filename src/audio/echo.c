/* An echo of all pass sections on one delay line. */
#include "motech/echo.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/** A section while it runs. */
typedef struct Section {
    MoTechEchoSection is;
    float filtered; /* its last output */
} Section;

/** The sections, the line they share and how long it has been silent. */
struct MoTechEcho {
    Section *sections;
    size_t section_count;
    float silence;
    float *line;
    size_t length;
    size_t cursor;
    size_t quiet; /* the frames in a row, up to length, that wrote nothing but zeros */
};

/** True for a section whose delays and factors an echo can run. */
static bool section_valid(const MoTechEchoSection *s) {
    const bool delayed = s->input > 0 && s->output > 0;
    const bool kept = s->lowpass >= 0.0f && s->lowpass <= 1.0f;
    const bool finite = isfinite(s->gain) && isfinite(s->feedback) && isfinite(s->feed_forward);
    return delayed && kept && finite;
}

/** Returns the longest delay of the sections, or 0 when one of them breaks its rule. */
static size_t longest_delay(const MoTechEchoDesc *desc) {
    size_t longest = 0;
    for (size_t i = 0; i < desc->section_count; i++) {
        const MoTechEchoSection *s = &desc->sections[i];
        if (!section_valid(s)) {
            return 0;
        }
        longest = s->input > longest ? s->input : longest;
        longest = s->output > longest ? s->output : longest;
    }
    return longest;
}

int motech_echo_create(const MoTechEchoDesc *desc, MoTechEcho **out) {
    if (!out) {
        return MOTECH_ERR_INVALID;
    }
    *out = nullptr;
    const bool given = desc && desc->sections && isfinite(desc->silence);
    if (!given || !(desc->silence > 0.0f)) {
        return MOTECH_ERR_INVALID;
    }
    const size_t longest = longest_delay(desc);
    if (longest == 0) {
        return MOTECH_ERR_INVALID;
    }
    if (longest == SIZE_MAX) {
        return MOTECH_ERR_NOMEM;
    }
    MoTechEcho *echo = calloc(1, sizeof *echo);
    if (!echo) {
        return MOTECH_ERR_NOMEM;
    }
    echo->length = longest + 1u;
    echo->section_count = desc->section_count;
    echo->silence = desc->silence;
    echo->sections = calloc(desc->section_count, sizeof *echo->sections);
    echo->line = calloc(echo->length, sizeof *echo->line);
    if (!echo->sections || !echo->line) {
        motech_echo_destroy(echo);
        return MOTECH_ERR_NOMEM;
    }
    for (size_t i = 0; i < desc->section_count; i++) {
        echo->sections[i].is = desc->sections[i];
    }
    *out = echo;
    return MOTECH_OK;
}

void motech_echo_destroy(MoTechEcho *echo) {
    if (!echo) {
        return;
    }
    free(echo->sections);
    free(echo->line);
    free(echo);
}

/** Finds the place in the line of some frames ago, fewer than its length. */
static size_t place_ago(const MoTechEcho *echo, size_t delay) {
    const size_t cursor = echo->cursor;
    return cursor >= delay ? cursor - delay : cursor + echo->length - delay;
}

/** Runs one frame through every section and notes whether it wrote a sound. */
static float echo_frame(MoTechEcho *echo, float sent) {
    float *line = echo->line;
    bool still = sent == 0.0f;
    float wet = 0.0f;
    line[echo->cursor] = sent;
    for (size_t i = 0; i < echo->section_count; i++) {
        Section *s = &echo->sections[i];
        const size_t input = place_ago(echo, s->is.input);
        const size_t output = place_ago(echo, s->is.output);
        const float delayed = line[output] + line[input] * s->is.feed_forward;
        line[input] += delayed * s->is.feedback;
        s->filtered = delayed * (1.0f - s->is.lowpass) + s->filtered * s->is.lowpass;
        if (fabsf(s->filtered) < echo->silence) {
            s->filtered = 0.0f;
        }
        line[output] = s->filtered;
        still = still && line[input] == 0.0f && s->filtered == 0.0f;
        wet += s->filtered * s->is.gain;
    }
    echo->quiet = still ? echo->quiet + 1u : 0;
    return wet;
}

void motech_echo_run(MoTechEcho *echo, const float *send, float *wet, size_t frames) {
    if (!echo || !send || !wet) {
        return;
    }
    for (size_t f = 0; f < frames; f++) {
        const float sent = isfinite(send[f]) ? send[f] : 0.0f;
        /* Each place of the line was written since it last held a sound, so all of it is zero. */
        const bool rests = sent == 0.0f && echo->quiet == echo->length;
        wet[f] = rests ? 0.0f : echo_frame(echo, sent);
        echo->cursor = echo->cursor + 1u == echo->length ? 0 : echo->cursor + 1u;
    }
}
