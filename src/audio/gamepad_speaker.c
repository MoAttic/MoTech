#include "motech/gamepad_speaker.h"

bool motech_gamepad_speaker_complete(const MoTechGamepadSpeakerApi *api) {
    if (api == nullptr) {
        return false;
    }
    const bool found = api->present != nullptr && api->refresh != nullptr;
    const bool played = api->set_gain != nullptr && api->write != nullptr;
    return found && played;
}
