/* The echo against a plain one that divides for each place and never rests. */
#include "check.h"
#include "motech/echo.h"

enum { SECTIONS = 3, PLAIN_LINE = 64, FRAMES = 6000, SOUND = 300 };

static const MoTechEchoSection g_sections[SECTIONS] = {
    {.input = 3,
     .output = 17,
     .feedback = 0.3f,
     .feed_forward = -0.3f,
     .gain = 0.1f,
     .lowpass = 0.5f},
    {.input = 5,
     .output = 11,
     .feedback = 0.4f,
     .feed_forward = -0.4f,
     .gain = 0.0f,
     .lowpass = 0.0f},
    {.input = 1,
     .output = 40,
     .feedback = 0.6f,
     .feed_forward = 0.0f,
     .gain = 0.6f,
     .lowpass = 0.66f},
};
static const MoTechEchoDesc g_desc = {g_sections, SECTIONS, 1e-6f};

/** One frame of the plain echo. */
static float plain_frame(float *line, size_t at, float *filtered, float sent) {
    float wet = 0.0f;
    line[at % PLAIN_LINE] = sent;
    for (size_t i = 0; i < SECTIONS; i++) {
        const MoTechEchoSection *s = &g_sections[i];
        float *input = &line[(at - s->input) % PLAIN_LINE];
        float *output = &line[(at - s->output) % PLAIN_LINE];
        const float delayed = *output + *input * s->feed_forward;
        *input += delayed * s->feedback;
        filtered[i] = delayed * (1.0f - s->lowpass) + filtered[i] * s->lowpass;
        filtered[i] = fabsf(filtered[i]) < g_desc.silence ? 0.0f : filtered[i];
        *output = filtered[i];
        wet += filtered[i] * s->gain;
    }
    return wet;
}

/** A sound, a silence that outlasts its tail, and the sound again. */
static float sent_at(size_t frame) {
    const size_t at = frame % (FRAMES / 2);
    return at < SOUND ? (float)((int)(at * 7919u % 4001u) - 2000) : 0.0f;
}

/* Each frame is the one of the plain echo, before, in and after its rest, however the runs are cut.
 */
static void matches_the_plain_one(size_t cut) {
    static float send[FRAMES], wet[FRAMES];
    float line[PLAIN_LINE] = {0}, filtered[SECTIONS] = {0};
    MoTechEcho *echo = nullptr;
    CHECK_EQ(motech_echo_create(&g_desc, &echo), MOTECH_OK);
    for (size_t f = 0; f < FRAMES; f++) {
        send[f] = sent_at(f);
    }
    for (size_t f = 0; f < FRAMES; f += cut) {
        const size_t n = FRAMES - f < cut ? FRAMES - f : cut;
        motech_echo_run(echo, send + f, wet + f, n);
    }
    size_t apart = 0, heard = 0;
    for (size_t f = 0; f < FRAMES; f++) {
        const float plain = plain_frame(line, f + PLAIN_LINE, filtered, send[f]);
        apart += wet[f] != plain;
        heard += fabsf(plain) > 1.0f;
    }
    CHECK_EQ(apart, 0);
    CHECK(heard > SOUND);
    CHECK_EQ(wet[FRAMES / 2 - 1], 0.0f); /* the tail was over, so the second sound met a rest */
    motech_echo_destroy(echo);
}

/* A send that is no number leaves no trace, and the echo may write over its send. */
static void takes_any_send(void) {
    MoTechEcho *echo = nullptr;
    CHECK_EQ(motech_echo_create(&g_desc, &echo), MOTECH_OK);
    float block[100] = {NAN, INFINITY, -INFINITY};
    motech_echo_run(echo, block, block, 100);
    for (size_t f = 0; f < 100; f++) {
        CHECK_EQ(block[f], 0.0f);
    }
    motech_echo_run(nullptr, block, block, 100);
    motech_echo_run(echo, nullptr, block, 100);
    motech_echo_run(echo, block, nullptr, 100);
    motech_echo_destroy(echo);
    motech_echo_destroy(nullptr);
}

static void refusals(void) {
    MoTechEcho *echo = nullptr;
    CHECK_EQ(motech_echo_create(&g_desc, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_echo_create(nullptr, &echo), MOTECH_ERR_INVALID);
    const MoTechEchoDesc none = {g_sections, 0, 1e-6f}, loud = {g_sections, SECTIONS, 0.0f};
    CHECK_EQ(motech_echo_create(&none, &echo), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_echo_create(&loud, &echo), MOTECH_ERR_INVALID);
    MoTechEchoSection bad[4] = {g_sections[0], g_sections[0], g_sections[0], g_sections[0]};
    bad[0].input = 0;
    bad[1].feedback = NAN;
    bad[2].lowpass = 1.5f;
    bad[3].output = SIZE_MAX;
    for (size_t i = 0; i < 4; i++) {
        const MoTechEchoDesc desc = {&bad[i], 1, 1e-6f};
        CHECK_EQ(motech_echo_create(&desc, &echo), i < 3 ? MOTECH_ERR_INVALID : MOTECH_ERR_NOMEM);
        CHECK(echo == nullptr);
    }
}

int main(void) {
    test_begin();
    static const size_t cuts[] = {1, 7, 128, FRAMES};
    for (size_t i = 0; i < sizeof cuts / sizeof cuts[0]; i++) {
        matches_the_plain_one(cuts[i]);
    }
    takes_any_send();
    refusals();
    return test_finish();
}
