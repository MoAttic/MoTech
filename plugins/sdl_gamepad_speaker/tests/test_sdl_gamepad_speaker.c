#include <math.h>
#include <stdio.h>

#include "fake_sdl.h"
#include "motech_sdl_gamepad_speaker.h"

/* The backend on a fake SDL that counts what the real one forbids. */

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

enum { RATE = 48000, LEAD = 960, FRAMES = 300 };

static int failures;
static float tone[FRAMES];
static const float silence[FRAMES];

/* One backend and its table. */
typedef struct Rig {
    MoTechSdlGamepadSpeaker *speaker;
    const MoTechGamepadSpeakerApi *api;
} Rig;

static Rig rig_open(void) {
    Rig r = {0};
    char error[128] = {0};
    CHECK(motech_sdl_gamepad_speaker_create(RATE, &r.speaker, error, sizeof error) == MOTECH_OK);
    CHECK(error[0] == 0);
    r.api = motech_sdl_gamepad_speaker_api(r.speaker);
    CHECK(motech_gamepad_speaker_complete(r.api));
    return r;
}

/* Everything that was opened is closed, and SDL was used as it allows. */
static void rig_close(const Rig *r) {
    motech_sdl_gamepad_speaker_destroy(r->speaker);
    for (int i = 0; i < FAKE_DEVICES; i++) {
        CHECK(g_fake.devices[i].opened == 0);
    }
    CHECK(g_fake.running == 0 && g_fake.streams == 0);
    CHECK(g_fake.lists == 0 && g_fake.locks == 0);
    CHECK(g_fake.misuse == 0);
}

static void write_ok(const Rig *r, const float *mono, size_t frames) {
    CHECK(r->api->write(r->api->self, mono, frames) == MOTECH_OK);
}

static void refresh_ok(const Rig *r) {
    CHECK(r->api->refresh(r->api->self) == MOTECH_OK);
}

static void names(void) {
    CHECK(motech_sdl_gamepad_speaker_named("Wireless Controller"));
    CHECK(motech_sdl_gamepad_speaker_named("Speakers (2- Wireless Controller)"));
    CHECK(motech_sdl_gamepad_speaker_named("DualSense wireless controller (PS5) Analog Stereo"));
    CHECK(motech_sdl_gamepad_speaker_named("DualSense Edge Wireless Controller"));
    CHECK(!motech_sdl_gamepad_speaker_named("Headset (Xbox Wireless Controller)"));
    CHECK(!motech_sdl_gamepad_speaker_named("Built-in Audio Analog Stereo"));
    CHECK(!motech_sdl_gamepad_speaker_named(""));
    CHECK(!motech_sdl_gamepad_speaker_named(nullptr));
}

/* Without a speaker nothing is opened and nothing is queued. */
static void inactive(void) {
    fake_reset();
    g_fake.devices[0] = (FakeDevice){.name = "Built-in Audio", .channels = 2};
    const Rig r = rig_open();
    CHECK(!r.api->present(r.api->self));
    write_ok(&r, tone, FRAMES);
    refresh_ok(&r);
    CHECK(g_fake.queued == 0 && g_fake.devices[0].opened == 0);
    rig_close(&r);
}

/* A pad that comes, goes and comes back is followed, and the main output is never touched. */
static void hotplug(void) {
    fake_reset();
    g_fake.devices[0] = (FakeDevice){.name = "Built-in Audio", .channels = 2};
    const Rig r = rig_open();
    g_fake.devices[2] = (FakeDevice){.name = "Wireless Controller", .channels = 2};
    refresh_ok(&r);
    CHECK(r.api->present(r.api->self) && g_fake.devices[2].opened == 1);
    g_fake.devices[1] = (FakeDevice){.name = "Wireless Controller", .channels = 2};
    refresh_ok(&r);
    CHECK(g_fake.devices[2].opened == 1 && g_fake.devices[1].opened == 0);
    write_ok(&r, tone, FRAMES);
    CHECK(g_fake.queued > 0);
    g_fake.devices[2].name = nullptr;
    refresh_ok(&r);
    CHECK(g_fake.devices[2].opened == 0 && g_fake.devices[1].opened == 1);
    CHECK(g_fake.queued == 0);
    g_fake.devices[1].name = nullptr;
    refresh_ok(&r);
    CHECK(!r.api->present(r.api->self) && g_fake.bound == 0);
    CHECK(g_fake.devices[0].opened == 0);
    rig_close(&r);
}

/* The front pair has the sound. The channels behind it drive motors and stay silent. */
static void layout(void) {
    fake_reset();
    g_fake.devices[0] = (FakeDevice){.name = "DualSense Wireless Controller", .channels = 4};
    const Rig r = rig_open();
    write_ok(&r, tone, FRAMES);
    CHECK(g_fake.channels == 4 && g_fake.queued == (size_t)(LEAD + FRAMES) * 4);
    for (size_t f = 0; f < LEAD; f++) {
        CHECK(g_fake.samples[f * 4] == 0.0f);
    }
    for (size_t f = 0; f < FRAMES; f++) {
        const float *frame = &g_fake.samples[(LEAD + f) * 4];
        CHECK(frame[0] == tone[f] && frame[1] == tone[f]);
        CHECK(frame[2] == 0.0f && frame[3] == 0.0f);
    }
    rig_close(&r);
}

/* Silence queues nothing, a sound after it gets its lead again, and a stalled device no backlog. */
static void clocks(void) {
    fake_reset();
    g_fake.devices[0] = (FakeDevice){.name = "Wireless Controller", .channels = 1};
    const Rig r = rig_open();
    write_ok(&r, silence, FRAMES);
    CHECK(g_fake.queued == 0);
    write_ok(&r, tone, FRAMES);
    write_ok(&r, tone, FRAMES);
    CHECK(g_fake.queued == LEAD + 2 * FRAMES);
    g_fake.queued = 100;
    write_ok(&r, silence, FRAMES);
    write_ok(&r, tone, FRAMES);
    CHECK(g_fake.queued == LEAD + FRAMES);
    for (int i = 0; i < 100; i++) {
        write_ok(&r, tone, FRAMES);
    }
    CHECK(g_fake.queued <= (size_t)RATE * 3 / 10 + FRAMES);
    rig_close(&r);
}

/* A loud sum is turned down and not cut, and the volume stays over a change of the device. */
static void levels(void) {
    fake_reset();
    g_fake.devices[0] = (FakeDevice){.name = "Wireless Controller", .channels = 1};
    const Rig r = rig_open();
    const float loud[2] = {4.0f, -2.0f};
    write_ok(&r, loud, 2);
    CHECK(fabsf(g_fake.samples[LEAD]) < 1.0f);
    CHECK(fabsf(g_fake.samples[LEAD] + 2.0f * g_fake.samples[LEAD + 1]) < 1e-5f);
    CHECK(r.api->set_gain(r.api->self, 0.25f) == MOTECH_OK);
    CHECK(r.api->set_gain(r.api->self, 1.5f) == MOTECH_ERR_INVALID);
    CHECK(r.api->set_gain(r.api->self, NAN) == MOTECH_ERR_INVALID);
    g_fake.devices[0].name = nullptr;
    refresh_ok(&r);
    CHECK(g_fake.gain == 0.25f);
    rig_close(&r);
}

static void refusals(void) {
    MoTechSdlGamepadSpeaker *speaker = nullptr;
    char error[128] = {0};
    fake_reset();
    CHECK(motech_sdl_gamepad_speaker_create(RATE, nullptr, error, sizeof error) ==
          MOTECH_ERR_INVALID);
    CHECK(motech_sdl_gamepad_speaker_create(10, &speaker, error, sizeof error) ==
          MOTECH_ERR_INVALID);
    g_fake.init_fails = true;
    CHECK(motech_sdl_gamepad_speaker_create(RATE, &speaker, error, sizeof error) == MOTECH_ERR_IO);
    g_fake.init_fails = false;
    g_fake.stream_fails = true;
    CHECK(motech_sdl_gamepad_speaker_create(RATE, &speaker, error, sizeof error) == MOTECH_ERR_IO);
    CHECK(speaker == nullptr && error[0] != 0 && g_fake.running == 0);
    CHECK(motech_sdl_gamepad_speaker_api(nullptr) == nullptr);
    motech_sdl_gamepad_speaker_destroy(nullptr);

    /* A speaker that does not open is left out and tried again. */
    fake_reset();
    g_fake.devices[0] =
        (FakeDevice){.name = "Wireless Controller", .channels = 2, .open_fails = true};
    const Rig r = rig_open();
    CHECK(!r.api->present(r.api->self));
    CHECK(r.api->refresh(r.api->self) == MOTECH_ERR_IO);
    g_fake.devices[0].open_fails = false;
    refresh_ok(&r);
    CHECK(r.api->present(r.api->self));
    CHECK(r.api->write(r.api->self, nullptr, 1) == MOTECH_ERR_INVALID);
    g_fake.put_fails = true;
    CHECK(r.api->write(r.api->self, tone, FRAMES) == MOTECH_ERR_IO);
    g_fake.list_fails = true;
    CHECK(r.api->refresh(r.api->self) == MOTECH_ERR_IO);
    CHECK(r.api->present(r.api->self));
    rig_close(&r);
}

int main(void) {
    for (int i = 0; i < FRAMES; i++) {
        tone[i] = 0.25f + (float)i / 1024.0f;
    }
    names();
    inactive();
    hotplug();
    layout();
    clocks();
    levels();
    refusals();
    if (failures) {
        (void)fprintf(stderr, "%d check(s) failed\n", failures);
    }
    return failures ? 1 : 0;
}
