/* The reader of a voice: its run against one read for each frame, up to the very ends of a sound.
 */
#include "check.h"
#include "motech/voice_run.h"

enum : uint32_t { SOUND = 97, FRAMES = 700, RATE = 22050 };

static int16_t g_samples[SOUND];
static MoTechPcm g_pcm = {g_samples, SOUND, 1, RATE};

static uint64_t place(double frame) {
    return (uint64_t)(frame * 4294967296.0);
}

/** Moves a cursor one frame on and tells whether its sound goes on. */
static bool step_on(MoTechVoiceCursor *c) {
    c->pos += c->step;
    const uint64_t end = (uint64_t)(c->loop ? c->loop_end : c->pcm->frames)
                         << MOTECH_VOICE_PLACE_BITS;
    while (c->loop && c->pos >= end) {
        c->pos -= (uint64_t)(c->loop_end - c->loop_start) << MOTECH_VOICE_PLACE_BITS;
    }
    return c->pos < end;
}

/* Runs where they are allowed and single reads between them give what single reads alone give. */
static void runs_match_reads(MoTechVoiceCursor cursor, size_t cut) {
    static float fast[FRAMES * 2], fast_send[FRAMES], slow[FRAMES * 2], slow_send[FRAMES];
    memset(fast, 0, sizeof fast);
    memset(fast_send, 0, sizeof fast_send);
    memset(slow, 0, sizeof slow);
    memset(slow_send, 0, sizeof slow_send);
    const MoTechVoiceWeights w = {0.25f, 0.5f, 0.125f};
    MoTechVoiceCursor plain = cursor;
    bool sounds = true;
    for (size_t f = 0; f < FRAMES && sounds; f++) {
        const int32_t sample = motech_voice_read(&plain, 0);
        const float heard = (float)sample;
        slow[f * 2] = heard * w.left;
        slow[f * 2 + 1] = heard * w.right;
        slow_send[f] = heard * w.send;
        sounds = step_on(&plain);
    }
    size_t run_total = 0;
    sounds = true;
    for (size_t f = 0; f < FRAMES && sounds;) {
        const size_t want = FRAMES - f < cut ? FRAMES - f : cut;
        const size_t run = motech_voice_run_frames(&cursor, want);
        CHECK(run <= want);
        if (run > 0) {
            const MoTechVoiceBus bus = {fast + f * 2, fast_send + f};
            const int32_t last = motech_voice_run(&cursor, &w, &bus, run);
            f += run;
            run_total += run;
            CHECK_EQ((float)last * w.left, slow[(f - 1) * 2]);
            cursor.pos -= cursor.step;
            sounds = step_on(&cursor);
            continue;
        }
        const int32_t sample = motech_voice_read(&cursor, 0);
        const float heard = (float)sample;
        fast[f * 2] = heard * w.left;
        fast[f * 2 + 1] = heard * w.right;
        fast_send[f] = heard * w.send;
        sounds = step_on(&cursor);
        f++;
    }
    CHECK(run_total > 0);
    CHECK(memcmp(fast, slow, sizeof fast) == 0);
    CHECK(memcmp(fast_send, slow_send, sizeof fast_send) == 0);
}

/* A whole place is the sample itself, and the curve stays inside 16 bit at a full jump. */
static void reads_the_samples(void) {
    MoTechVoiceCursor c = {.pcm = &g_pcm, .step = place(1.0)};
    for (size_t f = 0; f < SOUND; f++) {
        c.pos = place((double)f);
        CHECK_EQ(motech_voice_read(&c, 0), g_samples[f]);
    }
    int16_t jump[8] = {INT16_MIN, INT16_MIN, INT16_MAX, INT16_MAX, INT16_MAX, INT16_MIN, 0, 0};
    const MoTechPcm pcm = {jump, 8, 1, RATE};
    for (double at = 0.0; at < 8.0; at += 0.125) {
        const MoTechVoiceCursor edge = {.pcm = &pcm, .pos = place(at)};
        const int32_t s = motech_voice_read(&edge, 0);
        CHECK(s >= INT16_MIN && s <= INT16_MAX);
    }
}

static void counts_the_clear_frames(void) {
    MoTechVoiceCursor c = {.pcm = &g_pcm, .step = place(1.0)};
    CHECK_EQ(motech_voice_run_frames(&c, 10), 0); /* the curve reads a frame before the first */
    c.pos = place(1.0);
    CHECK_EQ(motech_voice_run_frames(&c, 10), 10);
    CHECK_EQ(motech_voice_run_frames(&c, 1000), SOUND - 3);
    c.pos = place((double)SOUND - 2.0);
    CHECK_EQ(motech_voice_run_frames(&c, 10), 0);
    c.pos = place(5.0);
    c.step = 0;
    CHECK_EQ(motech_voice_run_frames(&c, 1000), 1000);
    c.step = UINT64_MAX;
    CHECK_EQ(motech_voice_run_frames(&c, 1000), 1);
    MoTechPcm stereo = {g_samples, SOUND / 2, 2, RATE};
    c = (MoTechVoiceCursor){.pcm = &stereo, .pos = place(5.0), .step = place(1.0)};
    CHECK_EQ(motech_voice_run_frames(&c, 10), 0);
    CHECK_EQ(motech_voice_read(&c, 1), g_samples[11]);
}

int main(void) {
    test_begin();
    for (size_t i = 0; i < SOUND; i++) {
        g_samples[i] = (int16_t)((int)(i * 7919u % 60001u) - 30000);
    }
    reads_the_samples();
    counts_the_clear_frames();
    static const double steps[] = {0.03, 0.46, 1.0, 1.37, 2.0, 13.9};
    static const size_t cuts[] = {1, 5, 64, 1000};
    for (size_t s = 0; s < sizeof steps / sizeof steps[0]; s++) {
        for (size_t i = 0; i < sizeof cuts / sizeof cuts[0]; i++) {
            const uint64_t step = place(steps[s]);
            runs_match_reads((MoTechVoiceCursor){.pcm = &g_pcm, .step = step}, cuts[i]);
            runs_match_reads((MoTechVoiceCursor){&g_pcm, true, 0, SOUND, 0, step}, cuts[i]);
            runs_match_reads((MoTechVoiceCursor){&g_pcm, true, 20, 61, place(3.5), step}, cuts[i]);
        }
    }
    return test_finish();
}
