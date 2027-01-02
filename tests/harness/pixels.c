#include "pixels.h"

uint32_t motech_pixel_channel(uint32_t pixel, uint32_t channel) {
    return pixel >> (8u * (channel & 3u)) & 0xFFu;
}

bool motech_pixel_near(uint32_t pixel, uint32_t other, uint32_t tolerance) {
    for (uint32_t channel = 0; channel < 4u; channel++) {
        const uint32_t left = motech_pixel_channel(pixel, channel);
        const uint32_t right = motech_pixel_channel(other, channel);
        if ((left > right ? left - right : right - left) > tolerance) {
            return false;
        }
    }
    return true;
}

uint64_t motech_pixels_hash(uint64_t hash, const uint32_t *pixels, size_t count) {
    constexpr uint64_t PRIME = 1099511628211ull;
    for (size_t i = 0; i < count; i++) {
        hash = (hash ^ pixels[i]) * PRIME;
    }
    return hash;
}

size_t motech_pixels_count(const uint32_t *pixels, size_t count, uint32_t color) {
    size_t found = 0;
    for (size_t i = 0; i < count; i++) {
        found += pixels[i] == color;
    }
    return found;
}
