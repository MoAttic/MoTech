#ifndef MOTECH_PLUGIN_SDL_GAMEPAD_SPEAKER_H
#define MOTECH_PLUGIN_SDL_GAMEPAD_SPEAKER_H

#include <stddef.h>
#include <stdint.h>

#include "motech/gamepad_speaker.h"
#include "motech/safety.h"

/**
 * @module The speaker of a gamepad over SDL3. A pad on a cable shows its speaker to the system as
 * an audio device, and SDL plays to it like to any other. A pad without a cable shows none, so this
 * backend stays inactive for it.
 */

/**
 * The backend.
 * @behavior Holds the audio stream of the speaker and the device it plays on, if any.
 */
typedef struct MoTechSdlGamepadSpeaker MoTechSdlGamepadSpeaker;

/**
 * Creates the backend.
 * @behavior Starts the audio of SDL, looks for a speaker and plays to it at once when there is one.
 * sample_rate is that of the frames a game writes.
 * @invariant Returns MOTECH_ERR_INVALID for a null out or a rate outside 8000 through 192000,
 * MOTECH_ERR_NOMEM without memory and MOTECH_ERR_IO when SDL fails. A refusal writes no backend and
 * writes the reason. A speaker that is there and does not open is no refusal: it is left out and
 * tried again at the next refresh.
 */
[[nodiscard]] int motech_sdl_gamepad_speaker_create(uint32_t sample_rate,
                                                    MoTechSdlGamepadSpeaker **out, char *error,
                                                    size_t error_bytes);
/**
 * Destroys the backend.
 * @behavior Closes the device and the stream and gives the audio of SDL back.
 * @invariant No thread writes any more. Null is allowed.
 */
void motech_sdl_gamepad_speaker_destroy(MoTechSdlGamepadSpeaker *speaker);
/**
 * The table of the backend.
 * @behavior Returns the table a game plays through, or nullptr for a null backend. A game calls its
 * refresh after SDL_EVENT_AUDIO_DEVICE_ADDED and SDL_EVENT_AUDIO_DEVICE_REMOVED.
 * @invariant It lives as long as the backend.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechGamepadSpeakerApi *)
    motech_sdl_gamepad_speaker_api(const MoTechSdlGamepadSpeaker *speaker MOTECH_BORROWED);

/**
 * Tells whether the name of a playback device is that of the speaker of a gamepad.
 * @behavior Looks for the product names that pads with a speaker report, in any case, since each
 * system puts words of its own around them.
 * @invariant A null name and a pad that only has a jack for a headset give false.
 */
[[nodiscard]] bool motech_sdl_gamepad_speaker_named(const char *device_name);

#endif
