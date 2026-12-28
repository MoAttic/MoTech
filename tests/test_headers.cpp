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
}

int main() {
    test_begin();
    CHECK_EQ(motech_controller_table()->type_count, static_cast<size_t>(MOTECH_PAD_KIND_COUNT));
    MoTechParticipants *set = motech_participants_create();
    CHECK(set != nullptr);
    motech_participants_destroy(set);
    return test_finish();
}
