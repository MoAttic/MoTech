# SDL3 gamepad speaker

An optional backend of `motech/gamepad_speaker.h` over SDL3. A pad with a speaker that hangs on a USB cable shows an audio device of its own, and SDL plays to it beside the main output of the game.

## Use

```c
MoTechSdlGamepadSpeaker *speaker = nullptr;
char error[256];
int rc = motech_sdl_gamepad_speaker_create(48000, &speaker, error, sizeof error);
const MoTechGamepadSpeakerApi *api = motech_sdl_gamepad_speaker_api(speaker);

/* After SDL_EVENT_AUDIO_DEVICE_ADDED and SDL_EVENT_AUDIO_DEVICE_REMOVED. */
rc = api->refresh(api->self);

/* A menu shows the volume only while there is a speaker. */
if (api->present(api->self)) {
    rc = api->set_gain(api->self, volume);
}

/* On the audio thread of the game, for each block of the mix. */
rc = api->write(api->self, mono, frames);
```

## Rules

- With no speaker the backend is inactive: `present` is false and `write` drops its frames.
- The sound goes to the front pair of the device alone. The other channels of a pad may drive its motors.
- The pad and the main output run on two clocks. Silence is never queued, so every pause brings them together. A sound after a pause waits 20 ms.
- The first speaker is used. SDL does not tell which pad an audio device belongs to.
- A device counts as a speaker by the product name that the pad reports.

## Limits

- A pad over Bluetooth shows no audio device. Its speaker takes frames in reports of the pad itself, which would be another backend of the same table.
- Some pads send their sound to the jack until the system tells them to use the speaker. The DualSense does, and a patch series of 2025 teaches the Linux driver to switch it. This backend sends no reports.

## Build

```sh
cmake -S plugins/sdl_gamepad_speaker -B build-sdl-gamepad-speaker -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-sdl-gamepad-speaker
ctest --test-dir build-sdl-gamepad-speaker --output-on-failure
```

The library links no SDL. A game that builds SDL3 in its own tree has the target `SDL3::Headers`, and the plugin takes the headers from there. A build alone uses the headers of SDL 3.2.28 in `vendor/SDL3`. The test runs on a fake SDL.
