#include "fake_sdl.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_stdinc.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

FakeSdl g_fake;

void fake_reset(void) {
    memset(&g_fake, 0, sizeof g_fake);
    g_fake.gain = 1.0f;
}

/* The device of an instance or of its use, or nullptr. */
static FakeDevice *device_of(SDL_AudioDeviceID id) {
    const uint32_t place = id > FAKE_OPENED ? id - FAKE_OPENED : id;
    if (place == 0 || place > FAKE_DEVICES || g_fake.devices[place - 1].name == nullptr) {
        return nullptr;
    }
    return &g_fake.devices[place - 1];
}

/* The one stream there is. */
static SDL_AudioStream *the_stream(void) {
    return (SDL_AudioStream *)(void *)&g_fake;
}

static void check_stream(const SDL_AudioStream *stream) {
    g_fake.misuse += stream == the_stream() && g_fake.streams == 1 ? 0 : 1;
}

const char *SDL_GetError(void) {
    return "the fake refuses";
}

void SDL_free(void *memory) {
    g_fake.lists -= memory ? 1 : 0;
    free(memory);
}

char *SDL_strcasestr(const char *haystack, const char *needle) {
    const size_t length = strlen(needle);
    for (const char *at = haystack; *at != 0; at++) {
        size_t same = 0;
        while (same < length && tolower((unsigned char)at[same]) == needle[same]) {
            same++;
        }
        if (same == length) {
            return (char *)(uintptr_t)at;
        }
    }
    return nullptr;
}

bool SDL_InitSubSystem(SDL_InitFlags flags) {
    g_fake.misuse += flags == SDL_INIT_AUDIO ? 0 : 1;
    g_fake.running += g_fake.init_fails ? 0 : 1;
    return !g_fake.init_fails;
}

void SDL_QuitSubSystem(SDL_InitFlags flags) {
    g_fake.misuse += flags == SDL_INIT_AUDIO && g_fake.running > 0 ? 0 : 1;
    g_fake.running--;
}

SDL_AudioDeviceID *SDL_GetAudioPlaybackDevices(int *count) {
    *count = 0;
    if (g_fake.list_fails) {
        return nullptr;
    }
    uint32_t *list = (uint32_t *)calloc(FAKE_DEVICES + 1, sizeof(uint32_t));
    g_fake.lists += list ? 1 : 0;
    for (uint32_t i = 0; list && i < FAKE_DEVICES; i++) {
        if (g_fake.devices[i].name != nullptr) {
            list[(*count)++] = i + 1;
        }
    }
    return list;
}

const char *SDL_GetAudioDeviceName(SDL_AudioDeviceID id) {
    const FakeDevice *device = device_of(id);
    return device ? device->name : nullptr;
}

bool SDL_GetAudioDeviceFormat(SDL_AudioDeviceID id, SDL_AudioSpec *spec, int *frames) {
    (void)frames;
    const FakeDevice *device = device_of(id);
    if (device == nullptr) {
        return false;
    }
    *spec = (SDL_AudioSpec){.format = SDL_AUDIO_S16, .channels = device->channels, .freq = 48000};
    return true;
}

SDL_AudioDeviceID SDL_OpenAudioDevice(SDL_AudioDeviceID id, const SDL_AudioSpec *spec) {
    FakeDevice *device = device_of(id);
    if (device == nullptr || device->open_fails) {
        return 0;
    }
    g_fake.misuse += spec != nullptr && spec->channels == device->channels ? 0 : 1;
    device->opened++;
    return id + FAKE_OPENED;
}

/* A device that was pulled out is closed all the same. */
void SDL_CloseAudioDevice(SDL_AudioDeviceID id) {
    g_fake.misuse += id > FAKE_OPENED && g_fake.bound != id ? 0 : 1;
    g_fake.devices[id - FAKE_OPENED - 1].opened--;
}

SDL_AudioStream *SDL_CreateAudioStream(const SDL_AudioSpec *src, const SDL_AudioSpec *dst) {
    if (g_fake.stream_fails) {
        return nullptr;
    }
    g_fake.misuse += src->format == SDL_AUDIO_F32 && dst->freq == src->freq ? 0 : 1;
    g_fake.streams++;
    g_fake.channels = src->channels;
    return the_stream();
}

void SDL_DestroyAudioStream(SDL_AudioStream *stream) {
    check_stream(stream);
    g_fake.streams--;
}

bool SDL_BindAudioStream(SDL_AudioDeviceID id, SDL_AudioStream *stream) {
    check_stream(stream);
    /* The real one takes the lock of the device first, so a caller that holds the stream stops. */
    g_fake.misuse += g_fake.locks == 0 && g_fake.bound == 0 ? 0 : 1;
    g_fake.bound = id;
    return true;
}

void SDL_UnbindAudioStream(SDL_AudioStream *stream) {
    check_stream(stream);
    g_fake.misuse += g_fake.locks == 0 ? 0 : 1;
    g_fake.bound = 0;
}

bool SDL_SetAudioStreamFormat(SDL_AudioStream *stream, const SDL_AudioSpec *src,
                              const SDL_AudioSpec *dst) {
    check_stream(stream);
    g_fake.misuse += dst == nullptr && g_fake.locks == 1 ? 0 : 1;
    g_fake.channels = src->channels;
    return true;
}

bool SDL_SetAudioStreamGain(SDL_AudioStream *stream, float gain) {
    check_stream(stream);
    g_fake.gain = gain;
    return true;
}

bool SDL_ClearAudioStream(SDL_AudioStream *stream) {
    check_stream(stream);
    g_fake.queued = 0;
    return true;
}

int SDL_GetAudioStreamQueued(SDL_AudioStream *stream) {
    check_stream(stream);
    return (int)(g_fake.queued * sizeof(float));
}

bool SDL_PutAudioStreamData(SDL_AudioStream *stream, const void *data, int bytes) {
    check_stream(stream);
    const size_t count = (size_t)bytes / sizeof(float);
    const bool whole = count % (size_t)g_fake.channels == 0 && g_fake.locks == 1;
    if (g_fake.put_fails || !whole || g_fake.queued + count > FAKE_SAMPLES) {
        g_fake.misuse += whole ? 0 : 1;
        return false;
    }
    memcpy(&g_fake.samples[g_fake.queued], data, count * sizeof(float));
    g_fake.queued += count;
    return true;
}

bool SDL_LockAudioStream(SDL_AudioStream *stream) {
    check_stream(stream);
    g_fake.locks++;
    return true;
}

bool SDL_UnlockAudioStream(SDL_AudioStream *stream) {
    check_stream(stream);
    g_fake.misuse += g_fake.locks > 0 ? 0 : 1;
    g_fake.locks--;
    return true;
}
