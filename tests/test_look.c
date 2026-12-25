#include <float.h>

#include "check.h"
#include "matrix.h"
#include "motech/look.h"
#include "weird.h"

constexpr int FRAMES_PER_TICK = 5;

/* Counts for one frame, derived from the tick and frame numbers by formula. */
static double frame_dx(int tick, int frame) {
    return (double)((tick * 7 + frame * 3) % 11 - 5);
}

static double frame_dy(int tick, int frame) {
    return (double)((tick * 5 + frame * 2) % 9 - 4);
}

/* One second of ticks at the rate: every count added comes out of the latch exactly once, and the
 * view never steps at a tick. */
static void run_rate(int rate, bool invert) {
    const double dt = 1.0 / (double)rate;
    const MoTechLookTune tune = {dt * 0.5, dt * 0.25, invert};
    const double sign = invert ? -1.0 : 1.0;
    MoTechLook look = {0};
    double want_yaw = 0.0;
    double want_pitch = 0.0;
    double got_yaw = 0.0;
    double got_pitch = 0.0;

    for (int tick = 0; tick < rate; tick++) {
        MoTechLookOffset last = {0};
        for (int frame = 0; frame < FRAMES_PER_TICK; frame++) {
            const double dx = frame_dx(tick, frame);
            const double dy = frame_dy(tick, frame);
            CHECK_EQ(motech_look_add(&look, &tune, dx, dy), MOTECH_OK);
            want_yaw += dx * tune.yaw_per_count;
            want_pitch += dy * tune.pitch_per_count * sign;
            const double alpha = (double)frame / (double)FRAMES_PER_TICK;
            MoTechLookOffset moved;
            CHECK_EQ(motech_look_take(&look, &moved), dx != 0.0 || dy != 0.0);
            got_yaw += moved.yaw;
            got_pitch += moved.pitch;
            CHECK_EQ(motech_look_picture(&look, alpha, &last), MOTECH_OK);
        }
        MoTechLookOffset end;
        CHECK_EQ(motech_look_picture(&look, 1.0, &end), MOTECH_OK);
        motech_look_tick(&look);
        MoTechLookOffset start;
        CHECK_EQ(motech_look_picture(&look, 0.0, &start), MOTECH_OK);
        CHECK_NEAR(start.yaw, end.yaw, 1e-12);
        CHECK_NEAR(start.pitch, end.pitch, 1e-12);
        CHECK_EQ(look.pending.yaw, 0.0);
    }
    CHECK_NEAR(got_yaw, want_yaw, 1e-9);
    CHECK_NEAR(got_pitch, want_pitch, 1e-9);
}

static void test_rates(void) {
    for (size_t i = 0; i < MATRIX_RATE_COUNT; i++) {
        run_rate(MATRIX_RATES[i], false);
        run_rate(MATRIX_RATES[i], true);
    }
}

static void test_weird_rates(void) {
    bool low = false;
    bool high = false;
    for (size_t i = 0; i < MATRIX_RATE_COUNT; i++) {
        low = low || (double)MATRIX_RATES[i] == WEIRD_HZ_LOW;
        high = high || (double)MATRIX_RATES[i] == WEIRD_HZ_HIGH;
    }
    CHECK(low);
    CHECK(high);
}

static void test_add_and_take(void) {
    const MoTechLookTune tune = {0.002, 0.003, false};
    const MoTechLookTune flipped = {0.002, 0.003, true};
    MoTechLook look = {0};
    MoTechLookOffset out = {1.0, 1.0};
    CHECK(!motech_look_take(&look, &out));
    CHECK_EQ(out.yaw, 0.0);
    CHECK_EQ(out.pitch, 0.0);

    CHECK_EQ(motech_look_add(&look, &tune, 10.0, 4.0), MOTECH_OK);
    CHECK_EQ(motech_look_add(&look, &flipped, 0.0, 4.0), MOTECH_OK);
    CHECK(motech_look_take(&look, &out));
    CHECK_NEAR(out.yaw, 10.0 * 0.002, 1e-15);
    CHECK_NEAR(out.pitch, 4.0 * 0.003 - 4.0 * 0.003, 1e-15);
    CHECK(!motech_look_take(&look, &out));

    /* Bad input is refused and changes nothing. */
    MoTechLook before = look;
    CHECK_EQ(motech_look_add(nullptr, &tune, 1.0, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_add(&look, nullptr, 1.0, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_add(&look, &tune, (double)NAN, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_add(&look, &tune, 1.0, (double)INFINITY), MOTECH_ERR_INVALID);
    const MoTechLookTune bad = {(double)NAN, 1.0, false};
    CHECK_EQ(motech_look_add(&look, &bad, 1.0, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(look.pending.yaw, before.pending.yaw);
    CHECK_EQ(look.shown.yaw, before.shown.yaw);
    CHECK(!motech_look_take(nullptr, &out));
    CHECK(!motech_look_take(&look, nullptr));
    CHECK_EQ(motech_look_picture(nullptr, 0.5, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_picture(&look, 0.5, nullptr), MOTECH_ERR_INVALID);
    motech_look_tick(nullptr);
}

static void test_picture_alpha(void) {
    const MoTechLookTune tune = {1.0, 1.0, false};
    MoTechLook look = {0};
    MoTechLookOffset out;
    CHECK_EQ(motech_look_add(&look, &tune, 8.0, -2.0), MOTECH_OK);
    CHECK_EQ(motech_look_picture(&look, 0.25, &out), MOTECH_OK);
    CHECK_EQ(out.yaw, 8.0);
    CHECK_EQ(out.pitch, -2.0);
    motech_look_tick(&look);
    CHECK_EQ(look.carry.yaw, out.yaw);
    CHECK_EQ(look.carry.pitch, out.pitch);
    CHECK_EQ(look.shown.yaw, 0.0);

    /* The carry falls away linearly as alpha rises and a bad alpha clamps. */
    for (int i = 0; i <= 10; i++) {
        const double a = (double)i / 10.0;
        CHECK_EQ(motech_look_picture(&look, a, &out), MOTECH_OK);
        CHECK_NEAR(out.yaw, look.carry.yaw * (1.0 - a), 1e-12);
    }
    CHECK_EQ(motech_look_picture(&look, 7.0, &out), MOTECH_OK);
    CHECK_EQ(out.yaw, 0.0);
    CHECK_EQ(motech_look_picture(&look, (double)NAN, &out), MOTECH_OK);
    CHECK_EQ(out.yaw, 0.0);
    CHECK_EQ(motech_look_picture(&look, -3.0, &out), MOTECH_OK);
    CHECK_EQ(out.yaw, look.carry.yaw);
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

/* Counts as large as the weird surface are kept exactly. */
static void test_large_counts(void) {
    const MoTechLookTune tune = {1.0, 1.0, false};
    MoTechLook look = {0};
    MoTechLookOffset out;
    for (unsigned i = 0; i < WEIRD_SURFACES; i++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(i, &w, &h);
        CHECK_EQ(motech_look_add(&look, &tune, wd(w), wd(h)), MOTECH_OK);
        CHECK(motech_look_take(&look, &out));
        CHECK_EQ(out.yaw, wd(w));
        CHECK_EQ(out.pitch, wd(h));
    }
}

/* MinGW-w64 warns on a double given to isfinite, so the range is tested in its place. */
static bool finite_value(double v) {
    return fabs(v) <= DBL_MAX;
}

static bool latch_finite(const MoTechLook *look) {
    return finite_value(look->pending.yaw) && finite_value(look->pending.pitch) &&
           finite_value(look->shown.yaw) && finite_value(look->shown.pitch) &&
           finite_value(look->carry.yaw) && finite_value(look->carry.pitch);
}

/* No run of finite counts takes the latch to infinity, at the slow and at the fast rate. */
static void test_overflow(void) {
    const MoTechLookTune tune = {1.0, 1.0, false};
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        MoTechLook look = {0};
        MoTechLookOffset out;
        CHECK_EQ(motech_look_add(&look, &tune, DBL_MAX, 0.0), MOTECH_OK);
        CHECK_EQ(motech_look_add(&look, &tune, DBL_MAX, 0.0), MOTECH_ERR_INVALID);
        CHECK_EQ(look.pending.yaw, DBL_MAX);
        CHECK_EQ(motech_look_picture(&look, 1.0 / rates[r], &out), MOTECH_OK);
        CHECK_EQ(motech_look_add(&look, &tune, DBL_MAX, 0.0), MOTECH_ERR_INVALID);
        motech_look_tick(&look);
        CHECK_EQ(motech_look_add(&look, &tune, DBL_MAX, 0.0), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_look_add(&look, &tune, 0.0, -DBL_MAX), MOTECH_OK);
        CHECK_EQ(motech_look_add(&look, &tune, 0.0, -DBL_MAX), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_look_picture(&look, (double)INFINITY, &out), MOTECH_OK);
        CHECK(finite_value(out.yaw) && finite_value(out.pitch));
        motech_look_tick(&look);
        CHECK(latch_finite(&look));
    }
    MoTechLook look = {0};
    const MoTechLookTune huge = {DBL_MAX, (double)INFINITY, false};
    CHECK_EQ(motech_look_add(&look, &huge, 1.0, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_add(&look, &tune, -(double)INFINITY, 0.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_add(&look, &tune, 0.0, (double)NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(look.pending.yaw, 0.0);
    CHECK_EQ(look.pending.pitch, 0.0);
}

/* A picture rate below the tick rate runs several ticks between two pictures. The carry of the
 * older picture is already in the pose of those ticks and must not come back. */
static void test_ticks_without_picture(void) {
    const int ticks_per_slow_picture = (int)(WEIRD_HZ_HIGH / WEIRD_HZ_LOW);
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        const double dt = 1.0 / rates[r];
        const MoTechLookTune tune = {dt, dt, false};
        MoTechLook look = {0};
        MoTechLookOffset out;
        CHECK_EQ(motech_look_add(&look, &tune, 1.0, -1.0), MOTECH_OK);
        CHECK_EQ(motech_look_picture(&look, 0.5, &out), MOTECH_OK);
        for (int tick = 0; tick < ticks_per_slow_picture; tick++) {
            CHECK_EQ(motech_look_add(&look, &tune, 1.0, -1.0), MOTECH_OK);
            motech_look_tick(&look);
        }
        CHECK_EQ(motech_look_picture(&look, 0.0, &out), MOTECH_OK);
        CHECK_EQ(out.yaw, 0.0);
        CHECK_EQ(out.pitch, 0.0);

        /* what a caller took and showed since the last tick is still carried */
        motech_look_tick(&look);
        CHECK_EQ(motech_look_add(&look, &tune, 1.0, -1.0), MOTECH_OK);
        CHECK(motech_look_take(&look, &out));
        motech_look_tick(&look);
        CHECK_EQ(motech_look_picture(&look, 0.0, &out), MOTECH_OK);
        CHECK_EQ(out.yaw, dt);
        CHECK_EQ(out.pitch, -dt);
    }
}

/* Three angles whose sizes add up to a finite double in one order and to infinity in another. */
static void test_rounding_overflow(void) {
    constexpr double CARRIED = 0x1p1023;
    constexpr double SHOWN = 0x1p1022 + 0x1p970;
    constexpr double PENDING = 0x1p1022 - 0x1p971;
    const MoTechLookTune tune = {1.0, 1.0, false};
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    static const double signs[] = {1.0, -1.0};
    for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        for (size_t s = 0; s < sizeof signs / sizeof signs[0]; s++) {
            const double sign = signs[s];
            MoTechLook look = {0};
            MoTechLookOffset out;
            CHECK_EQ(motech_look_add(&look, &tune, sign * CARRIED, 0.0), MOTECH_OK);
            CHECK_EQ(motech_look_picture(&look, 0.0, &out), MOTECH_OK);
            motech_look_tick(&look);
            CHECK_EQ(motech_look_add(&look, &tune, sign * SHOWN, 0.0), MOTECH_OK);
            CHECK(motech_look_take(&look, &out));
            CHECK_EQ(motech_look_add(&look, &tune, sign * PENDING, 0.0), MOTECH_OK);
            CHECK_EQ(motech_look_picture(&look, 0.0, &out), MOTECH_OK);
            CHECK_EQ(out.yaw, sign * DBL_MAX);
            CHECK_EQ(motech_look_picture(&look, 1.0 / rates[r], &out), MOTECH_OK);
            CHECK(finite_value(out.yaw));
            motech_look_tick(&look);
            CHECK(latch_finite(&look));
        }
    }
}

int main(void) {
    test_begin();
    test_large_counts();
    test_overflow();
    test_rounding_overflow();
    test_ticks_without_picture();
    test_rates();
    test_weird_rates();
    test_add_and_take();
    test_picture_alpha();
    test_capture();
    return test_finish();
}
