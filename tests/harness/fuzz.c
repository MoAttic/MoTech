#include "fuzz.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

/* The high bit of the button byte turns a button. The low bits name it. */
constexpr unsigned TURN_BUTTON = 0x80;
constexpr unsigned BUTTON_BITS = 0x7f;
constexpr unsigned BITS_PER_BYTE = 8;
constexpr float UNIT_MOST = 65535.0F;
constexpr float AXIS_MOST = 127.0F;
constexpr int AXIS_CENTER = 128;
/* One byte of time spans a quarter of a second. */
constexpr double SECONDS_PER_COUNT = 0.25 / 255.0;

uint8_t motech_fuzz_byte(MoTechFuzzBytes *bytes) {
    if (bytes->size == 0) {
        return 0;
    }
    uint8_t value = *bytes->data;
    bytes->data++;
    bytes->size--;
    return value;
}

float motech_fuzz_unit(MoTechFuzzBytes *bytes) {
    unsigned low = motech_fuzz_byte(bytes);
    unsigned high = motech_fuzz_byte(bytes);
    return (float)(low | (high << BITS_PER_BYTE)) / UNIT_MOST;
}

/* A byte as -1 to 1 with 128 at rest. The bytes 0 and 1 both read as -1. */
static float axis(MoTechFuzzBytes *bytes) {
    float value = (float)((int)motech_fuzz_byte(bytes) - AXIS_CENTER) / AXIS_MOST;
    return value < -1.0F ? -1.0F : value;
}

/* Moves the step on by one record of MOTECH_FUZZ_STEP_BYTES bytes. */
static void read_step(const MoTechFuzzDriver *driver, MoTechFuzzBytes *bytes,
                      MoTechFuzzStep *step) {
    step->action = motech_fuzz_byte(bytes) % driver->actions;
    unsigned button = motech_fuzz_byte(bytes);
    uint64_t before = step->held;
    if ((button & TURN_BUTTON) != 0) {
        step->held ^= UINT64_C(1) << ((button & BUTTON_BITS) % driver->buttons);
    }
    step->pressed = step->held & ~before;
    step->released = before & ~step->held;
    for (size_t i = 0; i < MOTECH_FUZZ_AXES; i++) {
        step->axes[i] = axis(bytes);
    }
    step->pointer_x = motech_fuzz_unit(bytes);
    step->pointer_y = motech_fuzz_unit(bytes);
    step->seconds = motech_fuzz_byte(bytes) * SECONDS_PER_COUNT;
}

static bool driver_whole(const MoTechFuzzDriver *driver) {
    bool counts = driver->actions > 0 && driver->actions <= MOTECH_FUZZ_ACTIONS_MAX &&
                  driver->buttons > 0 && driver->buttons <= MOTECH_FUZZ_BUTTONS_MAX;
    return counts && driver->open != nullptr && driver->step != nullptr &&
           driver->broken != nullptr && driver->close != nullptr;
}

static bool target_whole(const MoTechFuzzTarget *target) {
    if (target == nullptr || (target->parser == nullptr) == (target->driver == nullptr)) {
        return false;
    }
    if (target->parser != nullptr) {
        return target->parser->parse != nullptr;
    }
    return driver_whole(target->driver);
}

static MoTechFuzzResult judge(const char *broken, uint64_t steps) {
    return (MoTechFuzzResult){.outcome = broken == nullptr ? MOTECH_FUZZ_HELD : MOTECH_FUZZ_BROKEN,
                              .broken = broken,
                              .steps = steps};
}

static MoTechFuzzResult drive(const MoTechFuzzDriver *driver, MoTechFuzzBytes bytes) {
    void *world = driver->open(&bytes);
    if (world == nullptr) {
        return (MoTechFuzzResult){.outcome = MOTECH_FUZZ_REFUSED};
    }
    const char *broken = driver->broken(world);
    MoTechFuzzStep step = {0};
    uint64_t steps = 0;
    while (broken == nullptr && bytes.size >= MOTECH_FUZZ_STEP_BYTES) {
        read_step(driver, &bytes, &step);
        step.index = steps++;
        driver->step(world, &step);
        broken = driver->broken(world);
    }
    driver->close(world);
    return judge(broken, steps);
}

MoTechFuzzResult motech_fuzz_run(const MoTechFuzzTarget *target, const uint8_t *data, size_t size) {
    if (!target_whole(target)) {
        return (MoTechFuzzResult){.outcome = MOTECH_FUZZ_BAD_TARGET};
    }
    if (target->parser != nullptr) {
        return judge(target->parser->parse(data, size), 0);
    }
    return drive(target->driver, (MoTechFuzzBytes){.data = data, .size = size});
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    MoTechFuzzResult result = motech_fuzz_run(&motech_fuzz_target, data, size);
    if (result.outcome == MOTECH_FUZZ_BAD_TARGET) {
        (void)fputs("fuzz: motech_fuzz_target is not one whole parser or driver\n", stderr);
        abort();
    }
    if (result.outcome == MOTECH_FUZZ_BROKEN) {
        (void)fprintf(stderr, "fuzz: broken after %" PRIu64 " steps: %s\n", result.steps,
                      result.broken);
        abort();
    }
    return result.outcome == MOTECH_FUZZ_REFUSED ? -1 : 0;
}
