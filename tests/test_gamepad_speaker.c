/* A backend is usable only with every callback. */
#include "check.h"
#include "motech/gamepad_speaker.h"

static bool present(void *self) {
    return self != nullptr;
}

static int refresh(void *self) {
    return self != nullptr ? MOTECH_OK : MOTECH_ERR_INVALID;
}

static int set_gain(void *self, float gain) {
    return self != nullptr && gain >= 0.0f ? MOTECH_OK : MOTECH_ERR_INVALID;
}

static int write_mono(void *self, const float *mono, size_t frames) {
    return self != nullptr && mono != nullptr && frames > 0 ? MOTECH_OK : MOTECH_ERR_INVALID;
}

int main(void) {
    test_begin();
    const MoTechGamepadSpeakerApi whole = {nullptr, present, refresh, set_gain, write_mono};
    CHECK(motech_gamepad_speaker_complete(&whole));
    CHECK(!motech_gamepad_speaker_complete(nullptr));
    MoTechGamepadSpeakerApi part = whole;
    part.present = nullptr;
    CHECK(!motech_gamepad_speaker_complete(&part));
    part = whole;
    part.refresh = nullptr;
    CHECK(!motech_gamepad_speaker_complete(&part));
    part = whole;
    part.set_gain = nullptr;
    CHECK(!motech_gamepad_speaker_complete(&part));
    part = whole;
    part.write = nullptr;
    CHECK(!motech_gamepad_speaker_complete(&part));
    return test_finish();
}
