#include "motech_sdl_gamepad_speaker.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_stdinc.h>
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>

#include "motech/audio.h"
#include "motech/text.h"

/*
 * The writer runs on the audio thread of the game, which keeps the time of another device. So the
 * stream lives as long as the backend and only the device under it changes, and every pause in the
 * sound brings the two clocks together again. The lock of the stream guards channels, sounding and
 * the limiter.
 */

constexpr size_t BLOCK_FRAMES = 256;
/* The first two channels are the front pair on every layout. The speaker plays one of them, and the
 * others of a pad drive its motors. */
constexpr int FRONT_CHANNELS = 2;
/* The silence before a sound. It covers the jitter between the two devices. */
constexpr uint32_t LEAD_MS = 20;
/* The most that waits. It is above the longest buffer of a game, so only a stalled device gets
 * here. */
constexpr uint32_t WAITING_MOST_MS = 300;
constexpr uint32_t MS_PER_SECOND = 1000;

/** The backend and its one stream. */
struct MoTechSdlGamepadSpeaker {
    MoTechGamepadSpeakerApi api;
    SDL_AudioStream *stream;
    SDL_AudioDeviceID physical; /* the device of the system, 0 for none */
    SDL_AudioDeviceID opened;   /* our use of it */
    _Atomic int channels;       /* of the open device, 0 for none */
    uint32_t sample_rate;
    bool sounding; /* the last block was queued */
    MoTechAudioLimiter limiter;
    MoTechAudioStats stats;
};

/* Names. */

bool motech_sdl_gamepad_speaker_named(const char *device_name) {
    /* Every pad with a speaker that shows it over USB ends its product name like this. */
    static const char SPEAKER_PAD[] = "wireless controller";
    /* This one has the same ending and a jack for a headset alone. */
    static const char JACK_PAD[] = "xbox";
    if (device_name == nullptr || SDL_strcasestr(device_name, SPEAKER_PAD) == nullptr) {
        return false;
    }
    return SDL_strcasestr(device_name, JACK_PAD) == nullptr;
}

/* The device. */

/** Gives the stream the layout of a device, with nothing waiting. Zero channels close it. */
static bool set_layout(MoTechSdlGamepadSpeaker *s, int channels) {
    const SDL_AudioSpec source = {
        .format = SDL_AUDIO_F32, .channels = channels, .freq = (int)s->sample_rate};
    if (!SDL_LockAudioStream(s->stream)) {
        return false;
    }
    bool set = SDL_ClearAudioStream(s->stream);
    if (set && channels > 0) {
        set = SDL_SetAudioStreamFormat(s->stream, &source, nullptr);
    }
    atomic_store(&s->channels, set ? channels : 0);
    s->sounding = false;
    return SDL_UnlockAudioStream(s->stream) && set;
}

/** Lets go of the device, if any. */
static void close_device(MoTechSdlGamepadSpeaker *s) {
    if (s->opened != 0) {
        (void)set_layout(s, 0);
        SDL_UnbindAudioStream(s->stream);
        SDL_CloseAudioDevice(s->opened);
    }
    s->opened = 0;
    s->physical = 0;
}

/** Opens a device in its own layout and plays the stream on it. */
static int open_device(MoTechSdlGamepadSpeaker *s, SDL_AudioDeviceID physical) {
    SDL_AudioSpec spec = {0};
    if (!SDL_GetAudioDeviceFormat(physical, &spec, nullptr)) {
        return MOTECH_ERR_IO;
    }
    s->opened = SDL_OpenAudioDevice(physical, &spec);
    if (s->opened == 0) {
        return MOTECH_ERR_IO;
    }
    int status = SDL_GetAudioDeviceFormat(s->opened, &spec, nullptr) ? MOTECH_OK : MOTECH_ERR_IO;
    const bool fits = spec.channels >= 1 && spec.channels <= (int)MOTECH_AUDIO_MAX_CHANNELS;
    if (status == MOTECH_OK && !fits) {
        status = MOTECH_ERR_UNSUPPORTED;
    }
    if (status == MOTECH_OK && !SDL_BindAudioStream(s->opened, s->stream)) {
        status = MOTECH_ERR_IO;
    }
    if (status == MOTECH_OK && !set_layout(s, spec.channels)) {
        status = MOTECH_ERR_IO;
    }
    if (status != MOTECH_OK) {
        close_device(s);
        return status;
    }
    s->physical = physical;
    return MOTECH_OK;
}

/** Picks the device that is open while it is still listed, else the first speaker, else 0. */
static SDL_AudioDeviceID pick_device(const MoTechSdlGamepadSpeaker *s,
                                     const SDL_AudioDeviceID *devices, int count) {
    SDL_AudioDeviceID first = 0;
    for (int i = 0; i < count; i++) {
        if (!motech_sdl_gamepad_speaker_named(SDL_GetAudioDeviceName(devices[i]))) {
            continue;
        }
        if (devices[i] == s->physical) {
            return devices[i];
        }
        first = first != 0 ? first : devices[i];
    }
    return first;
}

/* The table. */

/** Tells whether a speaker is open. */
static bool sdl_present(void *self) {
    const MoTechSdlGamepadSpeaker *s = (const MoTechSdlGamepadSpeaker *)self;
    return atomic_load(&s->channels) > 0;
}

/** Follows the devices that came and went. */
static int sdl_refresh(void *self) {
    MoTechSdlGamepadSpeaker *s = (MoTechSdlGamepadSpeaker *)self;
    int count = 0;
    SDL_AudioDeviceID *devices = SDL_GetAudioPlaybackDevices(&count);
    if (devices == nullptr) {
        return MOTECH_ERR_IO;
    }
    const SDL_AudioDeviceID wanted = pick_device(s, devices, count);
    SDL_free(devices);
    if (wanted == s->physical) {
        return MOTECH_OK;
    }
    close_device(s);
    return wanted != 0 ? open_device(s, wanted) : MOTECH_OK;
}

/** Sets the volume of the stream, which stays over every change of the device. */
static int sdl_set_gain(void *self, float gain) {
    const MoTechSdlGamepadSpeaker *s = (const MoTechSdlGamepadSpeaker *)self;
    if (!(gain >= 0.0f && gain <= 1.0f)) {
        return MOTECH_ERR_INVALID;
    }
    return SDL_SetAudioStreamGain(s->stream, gain) ? MOTECH_OK : MOTECH_ERR_IO;
}

/** Tells whether a block holds no sound. */
static bool is_silent(const float *mono, size_t frames) {
    for (size_t i = 0; i < frames; i++) {
        if (mono[i] != 0.0f) {
            return false;
        }
    }
    return true;
}

/** Queues mono frames on the front pair of the layout, and silence on the rest. Null is silence. */
static int queue_frames(MoTechSdlGamepadSpeaker *s, int channels, const float *mono,
                        size_t frames) {
    float out[BLOCK_FRAMES * MOTECH_AUDIO_MAX_CHANNELS] = {0};
    const size_t width = (size_t)channels;
    for (size_t f = 0; mono != nullptr && f < frames; f++) {
        for (int c = 0; c < channels && c < FRONT_CHANNELS; c++) {
            out[f * width + (size_t)c] = mono[f];
        }
    }
    const int bytes = (int)(frames * width * sizeof out[0]);
    return SDL_PutAudioStreamData(s->stream, out, bytes) ? MOTECH_OK : MOTECH_ERR_IO;
}

/** Fills the queue up to the lead with silence. */
static int queue_lead(MoTechSdlGamepadSpeaker *s, int channels, size_t waiting) {
    const size_t lead = (size_t)s->sample_rate * LEAD_MS / MS_PER_SECOND;
    int status = MOTECH_OK;
    while (status == MOTECH_OK && waiting < lead) {
        const size_t missing = lead - waiting;
        const size_t frames = missing < BLOCK_FRAMES ? missing : BLOCK_FRAMES;
        status = queue_frames(s, channels, nullptr, frames);
        waiting += frames;
    }
    return status;
}

/** Queues one block. Silence is not queued, so the device catches up in every pause. */
static int write_block(MoTechSdlGamepadSpeaker *s, int channels, const float *mono, size_t frames) {
    if (is_silent(mono, frames)) {
        s->sounding = false;
        return MOTECH_OK;
    }
    const int bytes = SDL_GetAudioStreamQueued(s->stream);
    if (bytes < 0) {
        return MOTECH_ERR_IO;
    }
    const size_t waiting = (size_t)bytes / ((size_t)channels * sizeof(float));
    if (waiting > (size_t)s->sample_rate * WAITING_MOST_MS / MS_PER_SECOND) {
        return MOTECH_OK;
    }
    if (!s->sounding || waiting == 0) {
        const int led = queue_lead(s, channels, waiting);
        if (led != MOTECH_OK) {
            return led;
        }
    }
    float limited[BLOCK_FRAMES];
    const MoTechAudioMix mix = {.buses = &mono, .bus_count = 1, .out = limited, .frames = frames};
    const int status = motech_audio_limit(&s->limiter, &mix, &s->stats);
    if (status < 0) {
        return status;
    }
    s->sounding = true;
    return queue_frames(s, channels, limited, frames);
}

/** Queues frames for the speaker, or drops them while there is none. */
static int sdl_write(void *self, const float *mono, size_t frames) {
    MoTechSdlGamepadSpeaker *s = (MoTechSdlGamepadSpeaker *)self;
    if (mono == nullptr && frames > 0) {
        return MOTECH_ERR_INVALID;
    }
    if (!sdl_present(self)) {
        return MOTECH_OK;
    }
    if (!SDL_LockAudioStream(s->stream)) {
        return MOTECH_ERR_IO;
    }
    /* Read again under the lock, which a change of the device holds. */
    const int channels = atomic_load(&s->channels);
    int status = MOTECH_OK;
    for (size_t done = 0; channels > 0 && status == MOTECH_OK && done < frames;) {
        const size_t left = frames - done;
        const size_t block = left < BLOCK_FRAMES ? left : BLOCK_FRAMES;
        status = write_block(s, channels, mono + done, block);
        done += block;
    }
    return SDL_UnlockAudioStream(s->stream) ? status : MOTECH_ERR_IO;
}

/* The life of the backend. */

/** Writes the reason of SDL and frees what a failed create made. */
static int refuse(MoTechSdlGamepadSpeaker *s, bool started, char *error, size_t error_bytes) {
    motech_text_message(error, error_bytes, "SDL has no audio: %s", SDL_GetError());
    if (started) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
    free(s);
    return MOTECH_ERR_IO;
}

int motech_sdl_gamepad_speaker_create(uint32_t sample_rate, MoTechSdlGamepadSpeaker **out,
                                      char *error, size_t error_bytes) {
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    *out = nullptr;
    const MoTechAudioLimiterDesc limit = {.channels = 1,
                                          .sample_rate = sample_rate,
                                          .ceiling = MOTECH_AUDIO_CEILING,
                                          .bus_gain = 1.0f};
    MoTechAudioLimiter limiter;
    if (motech_audio_limiter_init(&limiter, &limit) != MOTECH_OK) {
        motech_text_message(error, error_bytes, "the sample rate is out of range");
        return MOTECH_ERR_INVALID;
    }
    MoTechSdlGamepadSpeaker *s = (MoTechSdlGamepadSpeaker *)calloc(1, sizeof *s);
    if (s == nullptr) {
        motech_text_message(error, error_bytes, "no memory for the gamepad speaker");
        return MOTECH_ERR_NOMEM;
    }
    s->api = (MoTechGamepadSpeakerApi){s, sdl_present, sdl_refresh, sdl_set_gain, sdl_write};
    s->sample_rate = sample_rate;
    s->limiter = limiter;
    atomic_init(&s->channels, 0);
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        return refuse(s, false, error, error_bytes);
    }
    const SDL_AudioSpec mono = {
        .format = SDL_AUDIO_F32, .channels = 1, .freq = (int)sample_rate};
    s->stream = SDL_CreateAudioStream(&mono, &mono);
    if (s->stream == nullptr) {
        return refuse(s, true, error, error_bytes);
    }
    /* A speaker that does not open is tried again at the next refresh. */
    (void)sdl_refresh(s);
    *out = s;
    return MOTECH_OK;
}

void motech_sdl_gamepad_speaker_destroy(MoTechSdlGamepadSpeaker *speaker) {
    if (speaker == nullptr) {
        return;
    }
    close_device(speaker);
    SDL_DestroyAudioStream(speaker->stream);
    free(speaker);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

const MoTechGamepadSpeakerApi *
motech_sdl_gamepad_speaker_api(const MoTechSdlGamepadSpeaker *speaker) {
    return speaker != nullptr ? &speaker->api : nullptr;
}
