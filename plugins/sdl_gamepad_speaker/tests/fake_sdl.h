#ifndef MOTECH_SDL_GAMEPAD_SPEAKER_FAKE_SDL_H
#define MOTECH_SDL_GAMEPAD_SPEAKER_FAKE_SDL_H

#include <SDL3/SDL_audio.h>
#include <stddef.h>

/*
 * An SDL3 audio without a machine. A test says which playback devices exist, and the fake keeps
 * what is queued and counts every use that the real SDL forbids.
 */

enum { FAKE_DEVICES = 4, FAKE_SAMPLES = 1 << 16, FAKE_OPENED = 100 };

/* One playback device. Its instance is its place plus 1, and that of its use FAKE_OPENED more. */
typedef struct FakeDevice {
    const char *name; /* nullptr for a place with no device */
    int channels;
    bool open_fails;
    int opened; /* opens minus closes */
} FakeDevice;

/* The state of the fake. */
typedef struct FakeSdl {
    bool init_fails, stream_fails, list_fails, put_fails;
    int running; /* starts minus quits */
    FakeDevice devices[FAKE_DEVICES];
    int streams, lists, locks;
    SDL_AudioDeviceID bound; /* the use the stream plays on, 0 for none */
    int channels;            /* of the source of the stream */
    float gain;
    size_t queued; /* samples */
    float samples[FAKE_SAMPLES];
    int misuse;
} FakeSdl;

extern FakeSdl g_fake;

/* Starts over with an SDL that works and a machine without devices. */
void fake_reset(void);

#endif
