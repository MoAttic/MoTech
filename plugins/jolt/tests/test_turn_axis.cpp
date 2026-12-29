#include <cstdio>

#include "../src/world.h"

/*
 * The engine makes a turn only around an axis of unit length, and says so in a debug build alone.
 * The frame of a joint is a product of turns, so the axis that it carries into the world drifts.
 * Here many frames carry many axes, and each one must come out with the length the engine asks for.
 */

int main() {
    constexpr int FRAMES = 200;
    constexpr int AXES = 50;
    int drifted = 0;
    int refused = 0;
    for (int f = 0; f < FRAMES; f++) {
        const auto a = static_cast<float>(f);
        const JPH::Quat frame =
            JPH::Quat::sEulerAngles(JPH::Vec3(0.31f * a, 0.17f * a, 0.05f * a)) *
            JPH::Quat::sEulerAngles(JPH::Vec3(0.07f * a, 0.23f * a, 0.11f * a));
        for (int i = 0; i < AXES; i++) {
            const auto b = static_cast<float>(i);
            const JPH::Vec3 axis =
                JPH::Vec3(1.0f + 0.37f * b, 2.0f - 0.29f * b, 0.5f + 0.13f * b).Normalized();
            drifted += (frame * axis).IsNormalized() ? 0 : 1;
            refused += motech_jolt::axis_in_world(frame, axis).IsNormalized() ? 0 : 1;
        }
    }
    (void)std::printf("turn axis: the plain product drifts in %d of %d cases, the axis in %d\n",
                      drifted, FRAMES * AXES, refused);
    /* without a case that drifts this test would show nothing */
    return drifted > 0 && refused == 0 ? 0 : 1;
}
