#include <float.h>

#include "check.h"
#include "motech/look.h"

static constexpr double HALF_TURN = 3.14159265358979323846;
static constexpr double LIMIT = 1.5;
static constexpr double PER_COUNT = 0x1p-12;

static const MoTechLookTune TUNE = {.yaw_per_count = PER_COUNT,
                                    .pitch_per_count = PER_COUNT,
                                    .yaw_per_second = 2.0,
                                    .pitch_per_second = 1.0,
                                    .pitch_min = -LIMIT,
                                    .pitch_max = LIMIT};

/* One second of one count per picture: the view moves on every picture, and the ticks together
 * get exactly what the pictures showed. */
static void run_slow_turn(int picture_hz, int tick_hz) {
    MoTechLook look = {0};
    MoTechLook last_tick = {0};
    double shown = 0.0;
    double ticked = 0.0;
    int ticks = 0;
    for (int frame = 0; frame < picture_hz; frame++) {
        const MoTechLook before = look;
        CHECK_EQ(motech_look_mouse(&look, &TUNE, 1.0, 0.0), MOTECH_OK);
        CHECK(look.turned > before.turned);
        CHECK_EQ(look.turned - before.turned, PER_COUNT);
        shown += look.turned - before.turned;
        while (ticks < (frame + 1) * tick_hz / picture_hz) {
            MoTechLookAngles moved;
            CHECK_EQ(motech_look_consume(&look, &last_tick, &moved), MOTECH_OK);
            ticked += moved.yaw;
            ticks++;
        }
    }
    CHECK_EQ(ticks, tick_hz);
    CHECK_EQ(shown, (double)picture_hz * PER_COUNT);
    CHECK_EQ(ticked, shown);
}

static void test_slow_turn(void) {
    static const int pictures[] = {60, 144, 240};
    static const int ticks[] = {30, 60, 120};
    for (size_t p = 0; p < sizeof pictures / sizeof pictures[0]; p++) {
        for (size_t t = 0; t < sizeof ticks / sizeof ticks[0]; t++) {
            run_slow_turn(pictures[p], ticks[t]);
        }
    }
}

/* The pitch is never shown past a limit, and the first count back moves it. */
static void test_pitch_limits(void) {
    static const double ends[] = {LIMIT, -LIMIT};
    for (size_t i = 0; i < 2; i++) {
        const double way = ends[i] > 0.0 ? 1.0 : -1.0;
        MoTechLook look = {0};
        for (int frame = 0; frame < 200; frame++) {
            CHECK_EQ(motech_look_mouse(&look, &TUNE, 0.0, way * 100.0), MOTECH_OK);
            CHECK(fabs(look.pitch) <= LIMIT);
        }
        CHECK_EQ(look.pitch, ends[i]);
        CHECK_EQ(motech_look_mouse(&look, &TUNE, 0.0, -way), MOTECH_OK);
        CHECK_EQ(look.pitch, ends[i] - way * PER_COUNT);
    }
}

static void test_stick_turn_reset(void) {
    MoTechLook look = {0};
    CHECK_EQ(motech_look_stick(&look, &TUNE, 0.5, -1.0, 0.25), MOTECH_OK);
    CHECK_EQ(look.yaw, 0.25);
    CHECK_EQ(look.pitch, -0.25);
    MoTechLookTune inverted = TUNE;
    inverted.invert_pitch = true;
    CHECK_EQ(motech_look_stick(&look, &inverted, 0.0, -1.0, 0.25), MOTECH_OK);
    CHECK_EQ(look.pitch, 0.0);
    CHECK_EQ(motech_look_mouse(&look, &inverted, 0.0, 1.0), MOTECH_OK);
    CHECK_EQ(look.pitch, -PER_COUNT);

    /* The yaw wraps and the turned yaw does not. */
    CHECK_EQ(motech_look_turn(&look, &TUNE, (MoTechLookAngles){3.0 * HALF_TURN, 9.0}), MOTECH_OK);
    CHECK(fabs(look.yaw) <= HALF_TURN);
    CHECK_NEAR(look.turned, 0.25 + 3.0 * HALF_TURN, 1e-12);
    CHECK_EQ(look.pitch, LIMIT);

    MoTechLook last_tick = look;
    CHECK_EQ(motech_look_reset(&look, &TUNE, (MoTechLookAngles){0.5, -9.0}), MOTECH_OK);
    CHECK_EQ(look.yaw, 0.5);
    CHECK_EQ(look.pitch, -LIMIT);
    CHECK_EQ(look.turned, 0.0);
    CHECK_EQ(look.generation, 1U);
    MoTechLookAngles moved = {1.0, 1.0};
    CHECK_EQ(motech_look_consume(&look, &last_tick, &moved), MOTECH_OK);
    CHECK_EQ(moved.yaw, 0.0);
    CHECK_EQ(moved.pitch, 0.0);
    CHECK_EQ(last_tick.generation, 1U);
}

static bool same(MoTechVec3 a, MoTechVec3 b) {
    const MoTechVec3 d = motech_vec3_sub(a, b);
    return motech_vec3_dot(d, d) < 1e-12f;
}

/* At every view the axes are a right handed orthonormal set, the right axis is level, and the
 * height of the forward axis depends on the pitch alone. */
static void test_basis(void) {
    for (int y = -8; y <= 8; y++) {
        for (int p = -3; p <= 3; p++) {
            const MoTechLook look = {.yaw = y * HALF_TURN / 8.0, .pitch = p * 0.5};
            MoTechLookBasis b;
            CHECK_EQ(motech_look_basis(&look, &b), MOTECH_OK);
            CHECK_NEAR(motech_vec3_dot(b.right, b.right), 1.0, 1e-6);
            CHECK_NEAR(motech_vec3_dot(b.up, b.up), 1.0, 1e-6);
            CHECK_NEAR(motech_vec3_dot(b.forward, b.forward), 1.0, 1e-6);
            CHECK(same(motech_vec3_cross(b.right, b.up), motech_vec3_scale(b.forward, -1.0f)));
            CHECK_EQ(b.right.y, 0.0f);
            CHECK_NEAR(b.forward.y, sin(look.pitch), 1e-6);
            CHECK(b.up.y > 0.0f);
        }
    }
    const MoTechLook left = {.yaw = HALF_TURN / 2.0};
    MoTechLookBasis b;
    CHECK_EQ(motech_look_basis(&left, &b), MOTECH_OK);
    CHECK(same(b.forward, motech_vec3(-1.0f, 0.0f, 0.0f)));
}

/* A world direction seen by the tick camera and turned by the rotation is what the camera of now
 * sees. */
static void test_rotation(void) {
    const MoTechLook from = {.yaw = 0.7, .pitch = -0.4};
    const MoTechLook to = {.yaw = -2.1, .pitch = 1.1};
    MoTechLookBasis a;
    MoTechLookBasis b;
    MoTechLookRotation d;
    CHECK_EQ(motech_look_basis(&from, &a), MOTECH_OK);
    CHECK_EQ(motech_look_basis(&to, &b), MOTECH_OK);
    CHECK_EQ(motech_look_rotation(&from, &to, &d), MOTECH_OK);
    const MoTechVec3 world = motech_vec3(0.3f, -0.5f, 0.8f);
    const float old[] = {motech_vec3_dot(world, a.right), motech_vec3_dot(world, a.up),
                         -motech_vec3_dot(world, a.forward)};
    const float want[] = {motech_vec3_dot(world, b.right), motech_vec3_dot(world, b.up),
                          -motech_vec3_dot(world, b.forward)};
    for (int row = 0; row < 3; row++) {
        const float got = d.m[row] * old[0] + d.m[3 + row] * old[1] + d.m[6 + row] * old[2];
        CHECK_NEAR(got, want[row], 1e-6);
    }
    CHECK_EQ(motech_look_rotation(&from, &from, &d), MOTECH_OK);
    for (int cell = 0; cell < 9; cell++) {
        CHECK_NEAR(d.m[cell], cell % 4 == 0 ? 1.0 : 0.0, 1e-6);
    }
}

static void test_refusals(void) {
    MoTechLook look = {0};
    MoTechLook other = {0};
    MoTechLookAngles moved;
    MoTechLookBasis basis;
    MoTechLookRotation rotation;
    MoTechLookTune bad = TUNE;
    bad.pitch_min = 2.0;
    CHECK_EQ(motech_look_mouse(&look, &bad, 1.0, 1.0), MOTECH_ERR_INVALID);
    bad = TUNE;
    bad.pitch_min = 0.0;
    bad.pitch_max = 0.0;
    CHECK_EQ(motech_look_mouse(&look, &bad, 1.0, 1.0), MOTECH_ERR_INVALID);
    bad = TUNE;
    bad.yaw_per_second = (double)NAN;
    CHECK_EQ(motech_look_mouse(&look, &bad, 1.0, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_reset(&look, &bad, (MoTechLookAngles){0}), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_mouse(nullptr, &TUNE, 1.0, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_mouse(&look, nullptr, 1.0, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_mouse(&look, &TUNE, (double)INFINITY, 0.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_mouse(&look, &TUNE, 0.0, (double)NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_stick(&look, &TUNE, 1.5, 0.0, 0.1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_stick(&look, &TUNE, 0.0, 0.0, -0.1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_reset(&look, &TUNE, (MoTechLookAngles){(double)NAN, 0.0}),
             MOTECH_ERR_INVALID);
    CHECK_EQ(look.yaw, 0.0);
    CHECK_EQ(look.pitch, 0.0);
    CHECK_EQ(look.generation, 0U);
    CHECK_EQ(motech_look_consume(&look, nullptr, &moved), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_basis(nullptr, &basis), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_rotation(&look, nullptr, &rotation), MOTECH_ERR_INVALID);
    other.yaw = (double)INFINITY;
    CHECK_EQ(motech_look_rotation(&other, &look, &rotation), MOTECH_ERR_INVALID);
}

static void test_capture(void) {
    /* Every combination of the six facts is decided by the rule, never by a stored answer. */
    for (unsigned bits = 0; bits < 64U; bits++) {
        const MoTechCaptureInput in = {
            .has_mouse = (bits & 1U) != 0,
            .focused = (bits & 2U) != 0,
            .menu_open = (bits & 4U) != 0,
            .console_open = (bits & 8U) != 0,
            .paused = (bits & 16U) != 0,
            .touch_mode = (bits & 32U) != 0,
        };
        const MoTechCaptureDecision d = motech_look_capture_decide(&in);
        const bool want = in.has_mouse && in.focused &&
                          !(in.menu_open || in.console_open || in.paused || in.touch_mode);
        CHECK_EQ(d.capture_relative, want);
        CHECK(!(d.capture_relative && d.show_system_cursor));
        CHECK_EQ(d.show_system_cursor, in.has_mouse && !want);
    }
    const MoTechCaptureDecision none = motech_look_capture_decide(nullptr);
    CHECK(!none.capture_relative);
    CHECK(!none.show_system_cursor);
}

int main(void) {
    test_begin();
    test_slow_turn();
    test_pitch_limits();
    test_stick_turn_reset();
    test_basis();
    test_rotation();
    test_refusals();
    test_capture();
    return test_finish();
}
