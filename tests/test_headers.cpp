/*
 * C++ includes the participant and the controller table headers in one unit. Two enums of one name
 * stop this file from compiling. The calls link only when the headers sit in the extern "C" block.
 */
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "check.h"
#include "motech/controller_types.h"
#include "motech/light_scene.h"
#include "motech/music.h"
#include "motech/participant.h"
#include "pixels.h"
#include "tiny.h"
#include "tiny_clock.h"
}

int main() {
    test_begin();
    CHECK_EQ(motech_controller_table()->type_count, static_cast<size_t>(MOTECH_PAD_KIND_COUNT));
    MoTechParticipants *set = motech_participants_create();
    CHECK(set != nullptr);
    motech_participants_destroy(set);
    const MoTechTinyClock clock{};
    CHECK(motech_tiny_clock_host(&clock).cpu_ns != nullptr);
    CHECK_EQ(motech_pixel_channel(MOTECH_PIXEL_RED, 0), static_cast<uint32_t>(255));
    return test_finish();
}
