#ifndef MOTECH_GAMEPAD_SPEAKER_H
#define MOTECH_GAMEPAD_SPEAKER_H

#include <stddef.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The speaker that some gamepads have in themselves, as a second output beside that of the
 * game. A game mixes one mono bus for it and never learns which pad it is or how the sound gets
 * there. A backend MUST stay inactive while no pad has a speaker.
 */

/* The archived cvar of the volume of the speaker, from 0 to 1, default 1. */
#define MOTECH_CVAR_S_GAMEPADVOLUME "s_gamepadvolume"

/**
 * The backend of the speaker. Every callback is mandatory.
 * @behavior present tells whether a speaker is open now. refresh looks for one again after devices
 * came or went: it keeps the open one while that is there, else opens another or none. set_gain
 * scales what is written, from 0 to 1. write queues mono frames where 1.0 is full scale, at the
 * rate that the backend was made for, and limits what is louder.
 * @invariant present and write may run on an audio thread beside refresh and set_gain, which belong
 * to one other thread. write never waits for the speaker. It returns MOTECH_OK and drops the frames
 * while none is open. No speaker is no failure of refresh.
 */
typedef struct MoTechGamepadSpeakerApi {
    void *self;
    bool (*present)(void *self);
    int (*refresh)(void *self);
    int (*set_gain)(void *self, float gain);
    int (*write)(void *self, const float *mono, size_t frames);
} MoTechGamepadSpeakerApi;

/**
 * Checks a backend.
 * @behavior Returns true when every callback of the table is set.
 * @invariant A null table gives false. The table is not changed.
 */
[[nodiscard]] bool motech_gamepad_speaker_complete(const MoTechGamepadSpeakerApi *api);

#endif
