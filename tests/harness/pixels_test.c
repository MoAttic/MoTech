#include "check.h"
#include "pixels.h"

static void check_channels(void) {
    const uint32_t pixel = 0x04030201u;
    for (uint32_t channel = 0; channel < 4u; channel++) {
        CHECK_EQ(motech_pixel_channel(pixel, channel), channel + 1u);
    }
    CHECK_EQ(motech_pixel_channel(MOTECH_PIXEL_RED, 0), 255u);
    CHECK_EQ(motech_pixel_channel(MOTECH_PIXEL_GREEN, 1), 255u);
    CHECK_EQ(motech_pixel_channel(MOTECH_PIXEL_BLUE, 2), 255u);
    CHECK_EQ(motech_pixel_channel(MOTECH_PIXEL_BLACK, 3), 255u);
}

static void check_near(void) {
    CHECK(motech_pixel_near(0x80808080u, 0x82807E80u, 2));
    CHECK(!motech_pixel_near(0x80808080u, 0x83808080u, 2));
    CHECK(!motech_pixel_near(0x80808080u, 0x8080807Du, 2));
    CHECK(motech_pixel_near(MOTECH_PIXEL_WHITE, MOTECH_PIXEL_WHITE, 0));
}

static void check_pictures(void) {
    const uint32_t pixels[3] = {MOTECH_PIXEL_RED, MOTECH_PIXEL_GREEN, MOTECH_PIXEL_RED};
    const uint32_t other[3] = {MOTECH_PIXEL_GREEN, MOTECH_PIXEL_RED, MOTECH_PIXEL_RED};
    CHECK_EQ(motech_pixels_count(pixels, 3, MOTECH_PIXEL_RED), 2u);
    CHECK_EQ(motech_pixels_count(pixels, 3, MOTECH_PIXEL_BLACK), 0u);
    CHECK_EQ(motech_pixels_hash(MOTECH_PIXELS_HASH, pixels, 0), MOTECH_PIXELS_HASH);
    const uint64_t hash = motech_pixels_hash(MOTECH_PIXELS_HASH, pixels, 3);
    CHECK_EQ(hash, motech_pixels_hash(MOTECH_PIXELS_HASH, pixels, 3));
    CHECK(hash != motech_pixels_hash(MOTECH_PIXELS_HASH, other, 3));
}

int main(void) {
    test_begin();
    check_channels();
    check_near();
    check_pictures();
    return test_finish();
}
