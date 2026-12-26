#include <float.h>

#include "check.h"
#include "motech/interp.h"
#include "matrix.h"

constexpr double PI = 3.14159265358979323846;
constexpr unsigned RENDER_FRAMES = 1200;
constexpr double CADENCE_SECONDS = 2.0;

static void test_alpha(void) {
    CHECK(motech_interp_alpha_valid(0.0));
    CHECK(motech_interp_alpha_valid(1.0));
    CHECK(motech_interp_alpha_valid(0.5));
    CHECK(!motech_interp_alpha_valid(-0.001));
    CHECK(!motech_interp_alpha_valid(1.001));
    CHECK(!motech_interp_alpha_valid((double)NAN));
    CHECK(!motech_interp_alpha_valid((double)INFINITY));
}

static void test_scalar(void) {
    float out = 99.0f;
    CHECK_EQ(motech_interp_scalar(2.0f, 10.0f, 0.0, &out), MOTECH_OK);
    CHECK_EQ(out, 2.0f);
    CHECK_EQ(motech_interp_scalar(2.0f, 10.0f, 1.0, &out), MOTECH_OK);
    CHECK_EQ(out, 10.0f);
    CHECK_EQ(motech_interp_scalar(2.0f, 10.0f, 0.25, &out), MOTECH_OK);
    CHECK_NEAR(out, 4.0, 1e-6);
    out = 99.0f;
    CHECK_EQ(motech_interp_scalar(2.0f, 10.0f, 1.5, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_scalar(2.0f, 10.0f, -0.1, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_scalar((float)NAN, 10.0f, 0.5, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_scalar(2.0f, 10.0f, 0.5, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(out, 99.0f);
}

static void test_vec(void) {
    MoTechVec3 out = motech_vec3(9, 9, 9);
    CHECK_EQ(motech_interp_vec3(motech_vec3(0, 10, -4), motech_vec3(10, 20, 4), 0.5, &out),
             MOTECH_OK);
    CHECK_NEAR(out.x, 5.0, 1e-6);
    CHECK_NEAR(out.y, 15.0, 1e-6);
    CHECK_NEAR(out.z, 0.0, 1e-6);
    CHECK_EQ(motech_interp_vec3(motech_vec3(0, 0, (float)NAN), motech_vec3(0, 0, 0), 0.5, &out),
             MOTECH_ERR_INVALID);
    CHECK_NEAR(out.x, 5.0, 1e-6);

    MoTechInterpVec2 v2 = {9, 9};
    CHECK_EQ(motech_interp_vec2((MoTechInterpVec2){0, 4}, (MoTechInterpVec2){8, 0}, 0.5, &v2),
             MOTECH_OK);
    CHECK_NEAR(v2.x, 4.0, 1e-6);
    CHECK_NEAR(v2.y, 2.0, 1e-6);
    CHECK_EQ(motech_interp_vec2(v2, v2, 2.0, &v2), MOTECH_ERR_INVALID);
}

static void test_angle(void) {
    float out = 0.0f;
    CHECK_EQ(motech_interp_wrap_angle((float)(3.0 * PI), &out), MOTECH_OK);
    CHECK_NEAR(fabs((double)out), PI, 1e-5);
    CHECK_EQ(motech_interp_wrap_angle(0.5f, &out), MOTECH_OK);
    CHECK_NEAR(out, 0.5, 1e-6);
    CHECK_EQ(motech_interp_wrap_angle((float)INFINITY, &out), MOTECH_ERR_INVALID);

    /* the shortest arc crosses the wrap point instead of spinning the long way */
    float prev = (float)(PI - 0.1);
    float curr = (float)(-PI + 0.1);
    CHECK_EQ(motech_interp_angle(prev, curr, 0.5, &out), MOTECH_OK);
    CHECK_NEAR(fabs((double)out), PI, 1e-4);
    CHECK_EQ(motech_interp_angle(prev, curr, 0.0, &out), MOTECH_OK);
    CHECK_NEAR(out, prev, 1e-5);
    CHECK_EQ(motech_interp_angle(prev, curr, 1.0, &out), MOTECH_OK);
    CHECK_NEAR(out, curr, 1e-5);
    CHECK_EQ(motech_interp_angle(0.0f, 1.0f, 0.5, &out), MOTECH_OK);
    CHECK_NEAR(out, 0.5, 1e-6);
    CHECK_EQ(motech_interp_angle(0.0f, 1.0f, 1.5, &out), MOTECH_ERR_INVALID);
}

static void test_transform(void) {
    MoTechInterpTransform a = {motech_vec3(0, 0, 0), (float)(PI - 0.2), motech_vec3(1, 1, 1)};
    MoTechInterpTransform b = {motech_vec3(10, 0, 0), (float)(-PI + 0.2), motech_vec3(3, 1, 1)};
    MoTechInterpTransform out;
    CHECK_EQ(motech_interp_transform(&a, &b, 0.5, &out), MOTECH_OK);
    CHECK_NEAR(out.position.x, 5.0, 1e-5);
    CHECK_NEAR(out.scale.x, 2.0, 1e-5);
    CHECK_NEAR(fabs((double)out.yaw), PI, 1e-4);
    CHECK_EQ(motech_interp_transform(&a, &b, 2.0, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_transform(nullptr, &b, 0.5, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_transform(&a, &b, 0.5, nullptr), MOTECH_ERR_INVALID);
    /* a refused call leaves the output untouched */
    MoTechInterpTransform keep = a;
    CHECK_EQ(motech_interp_transform(&a, &b, -1.0, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(keep.position.x, a.position.x);
}

static void test_progress(void) {
    float out = 0.0f;
    CHECK_EQ(motech_interp_progress(10.0f, 20.0f, 15.0f, &out), MOTECH_OK);
    CHECK_NEAR(out, 0.5, 1e-6);
    CHECK_EQ(motech_interp_progress(20.0f, 10.0f, 15.0f, &out), MOTECH_OK);
    CHECK_NEAR(out, 0.5, 1e-6);
    CHECK_EQ(motech_interp_progress(10.0f, 10.0f, 10.0f, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_progress(10.0f, 20.0f, 25.0f, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_progress(10.0f, 20.0f, 5.0f, &out), MOTECH_ERR_INVALID);
    MoTechInterpVec2 p = {0, 0};
    CHECK_EQ(motech_interp_progress2((MoTechInterpVec2){0, 0}, (MoTechInterpVec2){4, 8},
                                     (MoTechInterpVec2){1, 4}, &p),
             MOTECH_OK);
    CHECK_NEAR(p.x, 0.25, 1e-6);
    CHECK_NEAR(p.y, 0.5, 1e-6);
    CHECK_EQ(motech_interp_progress2((MoTechInterpVec2){0, 0}, (MoTechInterpVec2){4, 8},
                                     (MoTechInterpVec2){5, 4}, &p),
             MOTECH_ERR_INVALID);
}

/* The alpha a render frame at render_hz sees inside a fixed step of fixed_hz, by pure division. */
static double frame_alpha(double fixed_hz, double render_hz, unsigned frame) {
    double ticks = (double)frame * fixed_hz / render_hz;
    return ticks - floor(ticks);
}

static void test_weird_rates(void) {
    /* 37 Hz steps under a 984 Hz render and 984 Hz steps under a 37 Hz render */
    for (int pair = 0; pair < 2; pair++) {
        double fixed_hz = pair == 0 ? WEIRD_HZ_LOW : WEIRD_HZ_HIGH;
        double render_hz = pair == 0 ? WEIRD_HZ_HIGH : WEIRD_HZ_LOW;
        double span = wd(WEIRD_MAX_W);
        for (unsigned frame = 0; frame < RENDER_FRAMES; frame++) {
            double alpha = frame_alpha(fixed_hz, render_hz, frame);
            CHECK(motech_interp_alpha_valid(alpha));
            float out = 0.0f;
            CHECK_EQ(motech_interp_scalar(0.0f, (float)span, alpha, &out), MOTECH_OK);
            CHECK_REL(out, alpha * span, 2e-6);
            MoTechVec3 v = motech_vec3(0, 0, 0);
            CHECK_EQ(motech_interp_vec3(motech_vec3(-WEIRD_MAX_H, 0, WEIRD_TALL_W),
                                        motech_vec3(WEIRD_MAX_H, WEIRD_MID_W, WEIRD_TALL_H), alpha,
                                        &v),
                     MOTECH_OK);
            CHECK_REL(v.x, -wd(WEIRD_MAX_H) + 2.0 * wd(WEIRD_MAX_H) * alpha, 1e-5);
            CHECK_REL(v.y, wd(WEIRD_MID_W) * alpha, 2e-6);
            CHECK_REL(v.z, wd(WEIRD_TALL_W) + wd(WEIRD_TALL_H - WEIRD_TALL_W) * alpha, 2e-6);
        }
    }
}

static void test_weird_extremes(void) {
    /* positions at the edge of a 20000 by 10984 surface blend without overflow */
    for (unsigned n = 0; n < 24; n++) {
        double alpha = weird_fraction(n);
        MoTechInterpVec2 out = {0, 0};
        CHECK_EQ(motech_interp_vec2((MoTechInterpVec2){0, 0},
                                    (MoTechInterpVec2){WEIRD_MAX_W, WEIRD_MAX_H}, alpha, &out),
                 MOTECH_OK);
        CHECK_REL(out.x, wd(WEIRD_MAX_W) * alpha, 2e-6);
        CHECK_REL(out.y, wd(WEIRD_MAX_H) * alpha, 2e-6);
        /* progress is the exact inverse of the blend over any span */
        MoTechInterpVec2 p = {0, 0};
        CHECK_EQ(motech_interp_progress2((MoTechInterpVec2){0, 0},
                                         (MoTechInterpVec2){WEIRD_MAX_W, WEIRD_MAX_H}, out, &p),
                 MOTECH_OK);
        CHECK_NEAR(p.x, alpha, 1e-5);
        CHECK_NEAR(p.y, alpha, 1e-5);
    }
    /* huge angles wrap by modulo, whatever the turn count */
    for (unsigned n = 0; n < 16; n++) {
        double turns = (double)(weird_mix(n) % (unsigned)WEIRD_MAX_W) - 0.5 * wd(WEIRD_MAX_W);
        double frac = weird_fraction(n + 50) * 2.0 - 1.0;
        float angle = (float)(turns * 2.0 * PI + frac * PI * 0.9);
        float out = 0.0f;
        CHECK_EQ(motech_interp_wrap_angle(angle, &out), MOTECH_OK);
        CHECK(out >= -(float)PI && out < (float)PI);
        double rewrapped = (double)angle - (double)out;
        double k = rewrapped / (2.0 * PI);
        CHECK_NEAR(k, round(k), 1e-3);
    }
    /* the shortest arc between two far apart yaws is never longer than half a turn */
    for (unsigned n = 0; n < 16; n++) {
        float a = (float)((weird_fraction(n) - 0.5) * wd(WEIRD_MAX_W));
        float b = (float)((weird_fraction(n + 77) - 0.5) * wd(WEIRD_MAX_W));
        float mid = 0.0f;
        float lo = 0.0f;
        float hi = 0.0f;
        CHECK_EQ(motech_interp_angle(a, b, 0.5, &mid), MOTECH_OK);
        CHECK_EQ(motech_interp_angle(a, b, 0.0, &lo), MOTECH_OK);
        CHECK_EQ(motech_interp_angle(a, b, 1.0, &hi), MOTECH_OK);
        float half = 0.0f;
        float whole = 0.0f;
        CHECK_EQ(motech_interp_wrap_angle(mid - lo, &half), MOTECH_OK);
        CHECK_EQ(motech_interp_wrap_angle(hi - lo, &whole), MOTECH_OK);
        CHECK_NEAR(half, 0.5 * (double)whole, 2e-3);
    }
    float p = 0.0f;
    CHECK_EQ(motech_interp_progress(-WEIRD_MAX_W, WEIRD_MAX_W, 0.0f, &p), MOTECH_OK);
    CHECK_NEAR(p, 0.5, 1e-7);
    CHECK_EQ(motech_interp_progress(0.0f, WEIRD_MAX_H, WEIRD_MAX_H, &p), MOTECH_OK);
    CHECK_EQ(p, 1.0f);
}

/* Over whole seconds the authored count is exact and each tick delivers a bounded share. */
static void check_cadence(double fixed_hz, double authored_hz) {
    uint64_t ticks = (uint64_t)(CADENCE_SECONDS * fixed_hz);
    uint64_t last = 0;
    double most = ceil(authored_hz / fixed_hz);
    for (uint64_t t = 1; t <= ticks; t++) {
        uint64_t due = 0;
        CHECK_EQ(motech_interp_cadence_due(fixed_hz, authored_hz, t, last, &due), MOTECH_OK);
        CHECK((double)due <= most);
        last += due;
        double exact = (double)t * authored_hz / fixed_hz;
        CHECK((double)last <= exact * (1.0 + 1e-12) && exact - (double)last < 1.0 + 1e-9);
    }
    CHECK_EQ((double)last, CADENCE_SECONDS * authored_hz);
}

static void test_cadence(void) {
    for (size_t f = 0; f < MATRIX_RATE_COUNT; f++) {
        for (size_t a = 0; a < MATRIX_RATE_COUNT; a++) {
            check_cadence((double)MATRIX_RATES[f], (double)MATRIX_RATES[a]);
        }
    }
    uint64_t due = 77;
    CHECK_EQ(motech_interp_cadence_due(WEIRD_HZ_LOW, WEIRD_HZ_HIGH, 0, 0, &due), MOTECH_OK);
    CHECK_EQ(due, 0U);
    /* a refused call leaves the output untouched */
    due = 77;
    CHECK_EQ(motech_interp_cadence_due(0.0, WEIRD_HZ_HIGH, 1, 0, &due), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_cadence_due(-WEIRD_HZ_LOW, WEIRD_HZ_HIGH, 1, 0, &due),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_cadence_due(WEIRD_HZ_LOW, 0.0, 1, 0, &due), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_cadence_due(WEIRD_HZ_LOW, -1.0, 1, 0, &due), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_cadence_due((double)NAN, WEIRD_HZ_HIGH, 1, 0, &due), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_cadence_due(WEIRD_HZ_LOW, (double)INFINITY, 1, 0, &due),
             MOTECH_ERR_INVALID);
    /* a caller that claims more frames than are due is refused, never clamped */
    CHECK_EQ(motech_interp_cadence_due(WEIRD_HZ_HIGH, WEIRD_HZ_LOW, 1, 5, &due),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_cadence_due(WEIRD_HZ_LOW, WEIRD_HZ_HIGH, UINT64_MAX, 0, &due),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_cadence_due(WEIRD_HZ_LOW, WEIRD_HZ_HIGH, 1, 0, nullptr),
             MOTECH_ERR_INVALID);
    CHECK_EQ(due, 77U);
}

static void test_picture_window(void) {
    for (size_t r = 0; r < MATRIX_RATE_COUNT; r++) {
        double fixed_dt = 1.0 / (double)MATRIX_RATES[r];
        for (unsigned n = 0; n < RENDER_FRAMES / 100; n++) {
            double fraction = weird_fraction(n);
            double previous = wd(WEIRD_MAX_W) * fraction;
            double now = previous + wd(WEIRD_MID_W) * fixed_dt * weird_fraction(n + 9);
            MoTechInterpPictureWindow w = {0.0, 0.0};
            CHECK_EQ(motech_interp_picture_window(previous, now, fraction * fixed_dt, fixed_dt, &w),
                     MOTECH_OK);
            CHECK_REL(w.dt, now - previous, 1e-12);
            CHECK_REL(w.alpha, fraction, 1e-12);
        }
    }
    MoTechInterpPictureWindow keep = {7.0, 0.5};
    CHECK_EQ(motech_interp_picture_window(2.0, 1.0, 0.0, 1.0, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_picture_window(0.0, 1.0, 2.0, 1.0, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_picture_window(0.0, 1.0, -0.5, 1.0, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_picture_window(0.0, 1.0, 0.5, 0.0, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_picture_window((double)NAN, 1.0, 0.5, 1.0, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_picture_window(0.0, (double)INFINITY, 0.5, 1.0, &keep),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_picture_window(0.0, 1.0, 0.5, 1.0, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(keep.dt, 7.0);
    CHECK_EQ(keep.alpha, 0.5);
}

/* Values at the two ends of their range give no infinite result. */
static void test_range_ends(void) {
    MoTechInterpPictureWindow keep = {7.0, 0.5};
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    for (size_t i = 0; i < 2; i++) {
        double step = 1.0 / rates[i];
        CHECK_EQ(motech_interp_picture_window(-DBL_MAX, DBL_MAX, 0.5 * step, step, &keep),
                 MOTECH_ERR_INVALID);
        CHECK_EQ(motech_interp_picture_window(0.0, 1.0, DBL_MAX, step, &keep), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(keep.dt, 7.0);
    float out = 1.0f;
    CHECK_EQ(motech_interp_scalar(-FLT_MAX, FLT_MAX, 0.5, &out), MOTECH_OK);
    CHECK_EQ(out, 0.0f);
    CHECK_EQ(motech_interp_progress(-FLT_MAX, FLT_MAX, 0.0f, &out), MOTECH_OK);
    CHECK_EQ(out, 0.5f);
}

/* Every surface of the shared matrix blends corner to corner and back through progress. */
static void test_matrix_surfaces(void) {
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        MoTechInterpVec2 far = {(float)MATRIX_SIZES[i].width, (float)MATRIX_SIZES[i].height};
        for (unsigned n = 0; n < 8; n++) {
            double alpha = weird_fraction(n);
            MoTechInterpVec2 mid = {0, 0};
            MoTechInterpVec2 p = {0, 0};
            CHECK_EQ(motech_interp_vec2((MoTechInterpVec2){0, 0}, far, alpha, &mid), MOTECH_OK);
            CHECK_REL(mid.x, wd(far.x) * alpha, 2e-6);
            CHECK_REL(mid.y, wd(far.y) * alpha, 2e-6);
            CHECK_EQ(motech_interp_progress2((MoTechInterpVec2){0, 0}, far, mid, &p), MOTECH_OK);
            CHECK_NEAR(p.x, alpha, 1e-5);
            CHECK_NEAR(p.y, alpha, 1e-5);
        }
    }
}

static void test_pose(void) {
    const float half = 0.70710678f;
    MoTechQuat none = motech_quat_identity();
    MoTechQuat quarter = motech_quat(0, half, 0, half);
    MoTechQuat other = motech_quat(0, -half, 0, -half); /* the same turn on the other side */
    MoTechQuat mid;
    CHECK_EQ(motech_interp_quat(none, quarter, 0.5, &mid), MOTECH_OK);
    CHECK_NEAR(mid.y, 0.38268343, 1e-6); /* an eighth of a turn */
    CHECK_NEAR(mid.w, 0.92387953, 1e-6);
    MoTechQuat same;
    CHECK_EQ(motech_interp_quat(none, other, 0.5, &same), MOTECH_OK);
    CHECK(same.y == mid.y && same.w == mid.w);
    CHECK_EQ(motech_interp_quat(none, quarter, 0.0, &mid), MOTECH_OK);
    CHECK_NEAR(mid.w, 1.0, 1e-6);
    CHECK_EQ(motech_interp_quat(none, quarter, 1.0, &mid), MOTECH_OK);
    CHECK_NEAR(mid.y, half, 1e-6);

    MoTechQuat keep = none;
    CHECK_EQ(motech_interp_quat(none, quarter, 1.5, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_quat(motech_quat(0, 0, 0, 0), quarter, 0.5, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_quat(none, motech_quat(NAN, 0, 0, 1), 0.5, &keep), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_quat(none, quarter, 0.5, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(keep.w, 1.0f);

    MoTechPose a = {{0, 0, 0}, none};
    MoTechPose b = {{4, 0, -8}, quarter};
    MoTechPose p = a;
    CHECK_EQ(motech_interp_pose(&a, &b, 0.25, &p), MOTECH_OK);
    CHECK_NEAR(p.position.x, 1.0, 1e-6);
    CHECK_NEAR(p.position.z, -2.0, 1e-6);
    CHECK_NEAR(motech_quat_dot(p.rotation, p.rotation), 1.0, 1e-6);
    CHECK_EQ(motech_interp_pose(&b, &b, 0.25, &p), MOTECH_OK); /* a teleport does not slide */
    CHECK_NEAR(p.position.x, 4.0, 1e-6);
    CHECK_EQ(motech_interp_pose(nullptr, &b, 0.25, &p), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_pose(&a, &b, -0.25, &p), MOTECH_ERR_INVALID);
}

/* The turn from one wrapped angle to another, along the short way. */
static double turn_between(float from, float to) {
    float out = 0.0f;
    CHECK_EQ(motech_interp_wrap_angle(to - from, &out), MOTECH_OK);
    return (double)out;
}

/* A huge yaw at either end still lands on both ends and moves evenly between them. */
static void check_huge_yaw(float prev, float curr) {
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    float first = 0.0f;
    float last = 0.0f;
    CHECK_EQ(motech_interp_wrap_angle(prev, &first), MOTECH_OK);
    CHECK_EQ(motech_interp_wrap_angle(curr, &last), MOTECH_OK);
    const double whole = turn_between(first, last);
    for (size_t r = 0; r < 2; r++) {
        for (unsigned frame = 0; frame <= (unsigned)WEIRD_HZ_LOW; frame++) {
            const double alpha = frame_alpha(rates[r], rates[1 - r], frame);
            float out = 0.0f;
            CHECK_EQ(motech_interp_angle(prev, curr, alpha, &out), MOTECH_OK);
            CHECK_NEAR(turn_between(first, out), alpha * whole, 2e-6);
        }
    }
    float end = 0.0f;
    CHECK_EQ(motech_interp_angle(prev, curr, 1.0, &end), MOTECH_OK);
    CHECK_NEAR(turn_between(last, end), 0.0, 2e-6);
}

static void test_huge_yaw(void) {
    static const float huge[] = {FLT_MAX, -FLT_MAX, 1.0e30f, -3.0e17f};
    for (size_t i = 0; i < sizeof(huge) / sizeof(huge[0]); i++) {
        check_huge_yaw(huge[i], 1.0f);
        check_huge_yaw(1.0f, huge[i]);
    }
}

/* The last tick count a double holds exactly, and one step past a full accumulator. */
static void test_rate_limits(void) {
    constexpr uint64_t exact = 1ULL << 53;
    uint64_t due = 0;
    CHECK_EQ(motech_interp_cadence_due(WEIRD_HZ_HIGH, WEIRD_HZ_LOW, exact, 0, &due), MOTECH_OK);
    CHECK_REL(due, (double)exact * WEIRD_HZ_LOW / WEIRD_HZ_HIGH, 1e-12);
    CHECK_EQ(motech_interp_cadence_due(WEIRD_HZ_LOW, WEIRD_HZ_HIGH, exact, 0, &due),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_cadence_due(WEIRD_HZ_HIGH, WEIRD_HZ_LOW, exact + 1, 0, &due),
             MOTECH_ERR_INVALID);
    /* two equal huge rates owe one frame a tick, though ticks times the rate is past the range */
    CHECK_EQ(motech_interp_cadence_due(1e308, 1e308, 37, 0, &due), MOTECH_OK);
    CHECK_EQ(due, 37u);
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    for (size_t i = 0; i < 2; i++) {
        const double step = 1.0 / rates[i];
        MoTechInterpPictureWindow w = {0.0, 0.0};
        CHECK_EQ(motech_interp_picture_window(0.0, step, step, step, &w), MOTECH_OK);
        CHECK_EQ(w.alpha, 1.0);
        CHECK_EQ(motech_interp_picture_window(0.0, step, nextafter(step, 1.0), step, &w),
                 MOTECH_ERR_INVALID);
    }
}

/* A vector of this length, along a mix of axes, must measure and normalize at any magnitude. */
static void check_magnitude(float s) {
    const MoTechVec3 v = motech_vec3(3.0f * s, -4.0f * s, 0.0f);
    const float length = motech_vec3_length(v);
    CHECK(fabsf(length / s - 5.0f) <= 1e-5f);
    const MoTechVec3 n = motech_vec3_normalize(v);
    CHECK_NEAR(n.x, 0.6, 1e-6);
    CHECK_NEAR(n.y, -0.8, 1e-6);
    CHECK_EQ(n.z, 0.0f);
    const MoTechQuat q = motech_quat_normalize(motech_quat(0.0f, 3.0f * s, 0.0f, -4.0f * s));
    CHECK_NEAR(q.y, 0.6, 1e-6);
    CHECK_NEAR(q.w, -0.8, 1e-6);
    CHECK(q.x == 0.0f && q.z == 0.0f);
}

/* The square of a length underflows long before the length does, and overflows before it too. */
static void test_vector_magnitudes(void) {
    static const float SCALES[] = {0x1p-140f, 1e-30f, 1e-22f, 0x1p-52f,
                                   0x1p-49f,  1.0f,   1e10f,  3e18f};
    for (size_t i = 0; i < sizeof SCALES / sizeof SCALES[0]; i++) {
        check_magnitude(SCALES[i]);
    }
    const MoTechVec3 smallest = motech_vec3_normalize(motech_vec3(0.0f, 0.0f, -FLT_TRUE_MIN));
    CHECK(smallest.x == 0.0f && smallest.y == 0.0f && smallest.z == -1.0f);
    CHECK(isinf(motech_vec3_length(motech_vec3((float)INFINITY, 1e-30f, 0.0f))));
    CHECK(isnan(motech_vec3_length(motech_vec3((float)NAN, 1e-30f, 0.0f))));
    CHECK(isnan(motech_vec3_length(motech_vec3(0.0f, (float)NAN, 0.0f))));
    /* past the range of the squares the length is infinite and nothing is left to normalize */
    static const float LOST[] = {(float)NAN, (float)INFINITY, 1e30f, FLT_MAX};
    CHECK(isinf(motech_vec3_length(motech_vec3(0.0f, FLT_MAX, 0.0f))));
    for (size_t i = 0; i < sizeof LOST / sizeof LOST[0]; i++) {
        const MoTechVec3 v = motech_vec3_normalize(motech_vec3(1e-30f, LOST[i], 0.0f));
        CHECK(v.x == 0.0f && v.y == 0.0f && v.z == 0.0f);
        const MoTechQuat q = motech_quat_normalize(motech_quat(1e-30f, 0.0f, LOST[i], 0.0f));
        CHECK(q.x == 0.0f && q.y == 0.0f && q.z == 0.0f && q.w == 0.0f);
    }
}

/* How far two angles are apart, the short way around. */
static double apart(double a, double b) {
    return remainder(a - b, 2.0 * PI);
}

static MoTechInterpSpinPose spin_at(const MoTechInterpSpin *spin, double seconds) {
    MoTechInterpSpinPose pose = {0};
    CHECK_EQ(motech_interp_spin(spin, seconds, &pose), MOTECH_OK);
    return pose;
}

/* Every display rate shows one turn: the same angle at the same time and even steps, also where the
 * angle wraps, right after the start and after a third of a year. */
static void test_spin_rates(void) {
    static const double starts[] = {0.0, 1.0e7};
    const MoTechInterpSpin spin = {
        .axis = {0, 1, 0}, .radians_per_second = 1.7, .start_radians = 3};
    for (size_t s = 0; s < sizeof starts / sizeof starts[0]; s++) {
        for (size_t r = 0; r < MATRIX_RATE_COUNT; r++) {
            const double hz = (double)MATRIX_RATES[r];
            const double first = (double)spin_at(&spin, starts[s]).angle;
            double last = first;
            uint32_t wraps = 0;
            for (uint32_t frame = 1; frame <= 4u * (uint32_t)MATRIX_RATES[r]; frame++) {
                const double seconds = (double)frame / hz;
                const MoTechInterpSpinPose pose = spin_at(&spin, starts[s] + seconds);
                const double angle = (double)pose.angle;
                CHECK(angle >= -PI - 1e-6 && angle < PI);
                CHECK_NEAR(apart(angle, last), spin.radians_per_second / hz, 2e-6);
                CHECK_NEAR(apart(angle, first + spin.radians_per_second * seconds), 0.0, 2e-6);
                wraps += angle < last ? 1u : 0u;
                last = angle;
            }
            CHECK(wraps == 1 || wraps == 2); /* 6.8 radians cross the end once or twice */
        }
    }
}

/* The rotation turns by the angle around the axis, stays a unit and never jumps at the wrap. */
static void test_spin_rotation(void) {
    const MoTechInterpSpin spin = {.axis = {0, 0.6f, 0.8f}, .radians_per_second = -2.0 * PI};
    MoTechVec3 last = motech_quat_rotate(spin_at(&spin, 0.0).rotation, motech_vec3(1, 0, 0));
    CHECK_NEAR(last.x, 1.0, 1e-6);
    for (uint32_t i = 1; i <= 200; i++) {
        const MoTechInterpSpinPose pose = spin_at(&spin, (double)i / 100.0);
        CHECK_NEAR(motech_quat_dot(pose.rotation, pose.rotation), 1.0, 1e-6);
        const MoTechVec3 at = motech_quat_rotate(pose.rotation, motech_vec3(1, 0, 0));
        CHECK_NEAR(at.x, cos((double)pose.angle), 1e-6);
        CHECK(motech_vec3_length(motech_vec3_sub(at, last)) < 0.07f);
        const MoTechVec3 axis = motech_quat_rotate(pose.rotation, spin.axis);
        CHECK_NEAR(motech_vec3_dot(axis, spin.axis), 1.0, 1e-6);
        last = at;
    }
    /* a quarter turn around up is right handed: x goes to minus z */
    const MoTechInterpSpin up = {.axis = {0, 1, 0}, .radians_per_second = PI / 2.0};
    last = motech_quat_rotate(spin_at(&up, 1.0).rotation, motech_vec3(1, 0, 0));
    CHECK_NEAR(last.z, -1.0, 1e-6);
}

/* A thing of the world turns between two ticks, evenly at any pair of rates. */
static void test_spin_ticks(void) {
    const MoTechInterpSpin spin = {.axis = {0, 1, 0}, .radians_per_second = 3.0};
    double seconds = -1.0;
    for (size_t t = 0; t < MATRIX_RATE_COUNT; t++) {
        const double dt = 1.0 / (double)MATRIX_RATES[t];
        double end = 0.0;
        CHECK_EQ(motech_interp_tick_seconds(41, 1.0, dt, &end), MOTECH_OK);
        CHECK_EQ(motech_interp_tick_seconds(42, 0.0, dt, &seconds), MOTECH_OK);
        CHECK_EQ(end, seconds);
        for (size_t r = 0; r < MATRIX_RATE_COUNT; r++) {
            const double picture = 1.0 / (double)MATRIX_RATES[r];
            double last = (double)spin_at(&spin, 0.0).angle;
            for (uint32_t frame = 1; frame <= 100; frame++) {
                const double steps = (double)frame * picture / dt;
                const uint64_t tick = (uint64_t)steps;
                CHECK_EQ(motech_interp_tick_seconds(tick, steps - (double)tick, dt, &seconds),
                         MOTECH_OK);
                const double angle = (double)spin_at(&spin, seconds).angle;
                CHECK_NEAR(apart(angle, last), 3.0 * picture, 2e-6);
                last = angle;
            }
        }
    }
    seconds = 7.0;
    CHECK_EQ(motech_interp_tick_seconds(1, 1.1, 0.1, &seconds), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_tick_seconds(1, 0.5, 0.0, &seconds), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_tick_seconds(1, 0.5, (double)NAN, &seconds), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_tick_seconds(2, 0.5, DBL_MAX, &seconds), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_tick_seconds(UINT64_MAX, 0.5, 0.1, &seconds), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_tick_seconds(1, 0.5, 0.1, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(seconds, 7.0);
}

static void test_spin_refusals(void) {
    const MoTechInterpSpin good = {.axis = {0, 1, 0}, .radians_per_second = 1.0};
    MoTechInterpSpinPose out = {.angle = 7.0f};
    MoTechInterpSpin bad[5];
    for (size_t i = 0; i < 5; i++) {
        bad[i] = good;
    }
    bad[0].axis = motech_vec3(0, 0, 0);
    bad[1].axis = motech_vec3(0, 1.1f, 0);
    bad[2].axis = motech_vec3(0, (float)NAN, 0);
    bad[3].radians_per_second = (double)INFINITY;
    bad[4].start_radians = (double)NAN;
    for (size_t i = 0; i < 5; i++) {
        CHECK_EQ(motech_interp_spin(&bad[i], 1.0, &out), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_interp_spin(&good, (double)NAN, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_spin(&good, nextafter(0x1p32, 0x1p33), &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_spin(nullptr, 1.0, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_interp_spin(&good, 1.0, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(out.angle, 7.0f);
    CHECK_EQ(motech_interp_spin(&good, 0x1p32, &out), MOTECH_OK);
    CHECK_EQ(motech_interp_spin(&good, -5.0, &out), MOTECH_OK); /* before the start */
    CHECK_NEAR(out.angle, 2.0 * PI - 5.0, 1e-6);
}

int main(void) {
    test_begin();
    test_spin_rates();
    test_spin_rotation();
    test_spin_ticks();
    test_spin_refusals();
    test_vector_magnitudes();
    test_huge_yaw();
    test_rate_limits();
    test_pose();
    test_weird_rates();
    test_weird_extremes();
    test_cadence();
    test_picture_window();
    test_range_ends();
    test_matrix_surfaces();
    test_alpha();
    test_scalar();
    test_vec();
    test_angle();
    test_transform();
    test_progress();
    return test_finish();
}
