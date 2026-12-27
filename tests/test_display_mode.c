#include "motech/display_mode.h"

#include "check.h"

/* The menu choices of fake monitors. */

constexpr size_t ROOM = 64;
constexpr uint32_t CONSOLE_HZ = 60;

/* Checks the whole Frame Limit list of a monitor against the caps between Auto and Unlimited. */
static void check_limits(const MoTechDisplayMode *modes, size_t mode_count, uint32_t current_mhz,
                         const uint32_t *caps, size_t cap_count) {
    MoTechFrameLimit choices[ROOM] = {0};
    size_t count = 0;
    CHECK_EQ(motech_display_mode_frame_limits(modes, mode_count, current_mhz, CONSOLE_HZ, choices,
                                              ROOM, &count),
             MOTECH_OK);
    CHECK_EQ(count, cap_count + 2);
    if (count != cap_count + 2) {
        return;
    }
    CHECK_EQ(choices[0].kind, MOTECH_FRAME_LIMIT_AUTO);
    CHECK_EQ(choices[count - 1].kind, MOTECH_FRAME_LIMIT_UNLIMITED);
    for (size_t i = 0; i < cap_count; i++) {
        CHECK_EQ(choices[i + 1].kind, MOTECH_FRAME_LIMIT_FIXED);
        CHECK_EQ(choices[i + 1].hz, caps[i]);
    }
}

static void check_60(void) {
    static const MoTechDisplayMode modes[] = {{1920, 1080, 60000}, {1280, 720, 59940}};
    static const uint32_t caps[] = {15, 20, 30, 60, 120, 180, 240};
    check_limits(modes, 2, 59940, caps, 7);
}

static void check_144(void) {
    static const MoTechDisplayMode modes[] = {
        {2560, 1440, 143998}, {2560, 1440, 60000}, {1920, 1080, 120000}};
    static const uint32_t caps[] = {36, 48, 60, 72, 120, 144, 288, 432, 576};
    check_limits(modes, 3, 143998, caps, 9);
}

static void check_240(void) {
    static const MoTechDisplayMode modes[] = {{1920, 1080, 240000}, {1920, 1080, 165000}};
    static const uint32_t caps[] = {60, 80, 120, 165, 240, 480, 720, 960};
    check_limits(modes, 2, 240000, caps, 8);
}

/* An ultrawide and a high density monitor give their own sizes once each, narrowest first. */
static void check_sizes(void) {
    static const MoTechDisplayMode modes[] = {
        {3440, 1440, 175000}, {5120, 2880, 60000}, {3440, 1440, 100000},
        {3840, 2160, 60000},  {3440, 1440, 60000}, {2560, 1080, 144000},
        {3840, 1600, 144000}, {5120, 2880, 50000}, {20000, 10984, 30000}};
    static const MoTechDisplaySize want[] = {{2560, 1080}, {3440, 1440}, {3840, 1600},
                                             {3840, 2160}, {5120, 2880}, {20000, 10984}};
    MoTechDisplaySize sizes[ROOM] = {0};
    size_t count = 0;
    CHECK_EQ(motech_display_mode_sizes(modes, 9, sizes, ROOM, &count), MOTECH_OK);
    CHECK_EQ(count, 6u);
    for (size_t i = 0; i < count && i < 6; i++) {
        CHECK_EQ(sizes[i].width, want[i].width);
        CHECK_EQ(sizes[i].height, want[i].height);
    }
}

/* A host that knows no rate offers the console rate alone between Auto and Unlimited. */
static void check_unknown_rate(void) {
    static const uint32_t caps[] = {60};
    check_limits(nullptr, 0, 0, caps, 1);
}

static void check_refusals(void) {
    static const MoTechDisplayMode good = {800, 600, 60000};
    static const MoTechDisplayMode flat = {800, 0, 60000};
    MoTechDisplaySize sizes[1] = {0};
    MoTechFrameLimit choices[ROOM] = {0};
    size_t count = 7;
    CHECK_EQ(motech_display_mode_sizes(nullptr, 0, sizes, 1, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_display_mode_sizes(&flat, 1, sizes, 1, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_display_mode_sizes(&good, 1, sizes, 0, &count), MOTECH_ERR_FULL);
    CHECK_EQ(motech_display_mode_frame_limits(nullptr, 1, 60000, 60, choices, ROOM, &count),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_display_mode_frame_limits(&good, 1, 60000, 0, choices, ROOM, &count),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_display_mode_frame_limits(&good, 1, 60000, 60, choices,
                                              MOTECH_DISPLAY_MODE_LIMITS_EXTRA, &count),
             MOTECH_ERR_FULL);
    CHECK_EQ(count, 7u);
}

int main(void) {
    test_begin();
    check_60();
    check_144();
    check_240();
    check_sizes();
    check_unknown_rate();
    check_refusals();
    return test_finish();
}
