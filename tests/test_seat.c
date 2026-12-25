#include <float.h>

#include "check.h"
#include "motech/seat.h"
#include "weird.h"

/* Every expected value below is derived by formula from the tuning, never read from a table. */

constexpr double EPS = 1e-5;
constexpr int SEATS = 4;

static double dbl(float v) {
    return (double)v;
}

static double dead_of(int percent) {
    const int raw = percent * 8000 / 24;
    return (double)raw / 32767.0;
}

static double len(MoTechSeatVec v) {
    return sqrt(dbl(v.x) * dbl(v.x) + dbl(v.y) * dbl(v.y));
}

static void test_defaults_and_validate(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    CHECK_EQ(motech_seat_validate(&t), MOTECH_OK);
    CHECK_EQ(motech_seat_validate(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(t.look_dead_zone, MOTECH_SEAT_FACTORY_DEAD_ZONE);
    CHECK_EQ(t.trigger_threshold, MOTECH_SEAT_FACTORY_TRIGGER);

    int *fields[] = {&t.move_dead_zone,
                     &t.look_dead_zone,
                     &t.outer_dead_zone,
                     &t.shape,
                     &t.curve,
                     &t.trigger_threshold,
                     &t.move_sensitivity,
                     &t.look_sensitivity,
                     &t.look_vertical_ratio,
                     &t.stick_invert_x,
                     &t.stick_invert_y,
                     &t.move_invert_x,
                     &t.move_invert_y,
                     &t.stick_layout,
                     &t.vibration,
                     &t.vibration_strength};
    for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        const int saved = *fields[i];
        *fields[i] = 1000;
        CHECK_EQ(motech_seat_validate(&t), MOTECH_ERR_INVALID);
        *fields[i] = -1;
        CHECK_EQ(motech_seat_validate(&t), MOTECH_ERR_INVALID);
        *fields[i] = saved;
        CHECK_EQ(motech_seat_validate(&t), MOTECH_OK);
    }
}

static void test_radial_dead_zone(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    for (int pct = 0; pct <= MOTECH_SEAT_MAX_DEAD_ZONE; pct += 7) {
        t.move_dead_zone = pct;
        t.look_dead_zone = pct;
        const double d = dead_of(pct);
        for (int step = 1; step <= 9; step++) {
            const double angle = (double)step * 0.7;
            const double m = (double)step / 10.0;
            const float x = (float)(m * cos(angle));
            const float y = (float)(m * sin(angle));
            MoTechSeatVec v = motech_seat_move(&t, x, y);
            if (m <= d) {
                CHECK_EQ(v.x, 0.0f);
                CHECK_EQ(v.y, 0.0f);
            } else {
                const double want = (m - d) / (1.0 - d);
                CHECK_NEAR(len(v), want, EPS);
                CHECK_NEAR(dbl(v.x) * m, want * (double)x, EPS);
                CHECK_NEAR(dbl(v.y) * m, want * (double)y, EPS);
            }
            MoTechSeatVec s = motech_seat_look_shape(&t, x, y);
            CHECK_NEAR(len(s), m <= d ? 0.0 : (m - d) / (1.0 - d), EPS);
        }
    }
    MoTechSeatVec zero = motech_seat_move(&t, 0.0f, 0.0f);
    CHECK_EQ(zero.x, 0.0f);
    CHECK_EQ(zero.y, 0.0f);
}

static void test_axial_dead_zone(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    t.shape = MOTECH_SEAT_SHAPE_AXIAL;
    const double d = dead_of(t.move_dead_zone);
    const float inside = (float)(d * 0.9);
    const float outside = (float)(d + (1.0 - d) / 2.0);
    MoTechSeatVec v = motech_seat_move(&t, inside, -outside);
    CHECK_EQ(v.x, 0.0f);
    CHECK_NEAR(v.y, -0.5, EPS);

    /* The same point is alive on the radial shape, because its length is past the dead zone. */
    t.shape = MOTECH_SEAT_SHAPE_RADIAL;
    MoTechSeatVec r = motech_seat_move(&t, inside, inside);
    t.shape = MOTECH_SEAT_SHAPE_AXIAL;
    MoTechSeatVec a = motech_seat_move(&t, inside, inside);
    CHECK(len(r) > 0.0);
    CHECK_EQ(a.x, 0.0f);
    CHECK_EQ(a.y, 0.0f);
}

static void test_outer_dead_zone(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    for (int outer = 0; outer <= MOTECH_SEAT_MAX_OUTER_DEAD_ZONE; outer += 5) {
        t.outer_dead_zone = outer;
        const double top = 1.0 - (double)outer / 100.0;
        MoTechSeatVec full = motech_seat_move(&t, (float)top, 0.0f);
        CHECK_NEAR(full.x, 1.0, EPS);
        MoTechSeatVec over = motech_seat_move(&t, 0.0f, 3.0f);
        CHECK_NEAR(over.y, 1.0, EPS);
        const double d = dead_of(t.move_dead_zone);
        const double mid = d + (top - d) / 4.0;
        MoTechSeatVec q = motech_seat_move(&t, (float)mid, 0.0f);
        CHECK_NEAR(q.x, 0.25, EPS);
    }
}

static void test_curves(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    t.look_dead_zone = 0;
    double last_precise = 0.0;
    double last_dynamic = 0.0;
    for (int i = 1; i < 100; i++) {
        const double m = (double)i / 100.0;
        t.curve = MOTECH_SEAT_CURVE_LINEAR;
        CHECK_NEAR(motech_seat_look_shape(&t, (float)m, 0.0f).x, m, EPS);
        t.curve = MOTECH_SEAT_CURVE_PRECISE;
        const double p = (double)motech_seat_look_shape(&t, (float)m, 0.0f).x;
        CHECK_NEAR(p, pow(m, 1.5), EPS);
        CHECK(p >= last_precise);
        last_precise = p;
        t.curve = MOTECH_SEAT_CURVE_DYNAMIC;
        const double dyn = (double)motech_seat_look_shape(&t, (float)m, 0.0f).x;
        const double want = m <= 0.6 ? m * m : 0.6 * 0.6 + (m - 0.6) * 1.6;
        CHECK_NEAR(dyn, want, EPS);
        CHECK(dyn >= last_dynamic);
        last_dynamic = dyn;
    }
    /* Both ends are fixed by every curve and the dynamic curve is continuous at its knee. */
    for (int c = MOTECH_SEAT_CURVE_LINEAR; c <= MOTECH_SEAT_CURVE_DYNAMIC; c++) {
        t.curve = c;
        CHECK_EQ(motech_seat_look_shape(&t, 0.0f, 0.0f).x, 0.0f);
        CHECK_NEAR(motech_seat_look_shape(&t, 0.0f, -1.0f).y, -1.0, EPS);
    }
    t.curve = MOTECH_SEAT_CURVE_DYNAMIC;
    CHECK_NEAR(motech_seat_look_shape(&t, 0.6f, 0.0f).x, 0.36, EPS);
    CHECK_NEAR(motech_seat_look_shape(&t, 0.6001f, 0.0f).x, 0.36, 1e-3);
    /* The move stick ignores the look curve. */
    t.move_dead_zone = 0;
    CHECK_NEAR(motech_seat_move(&t, 0.5f, 0.0f).x, 0.5, EPS);
}

static void test_move_gain_and_invert(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    t.move_dead_zone = 0;
    for (int sens = MOTECH_SEAT_MIN_SENSITIVITY; sens <= MOTECH_SEAT_MAX_SENSITIVITY; sens += 3) {
        t.move_sensitivity = sens;
        const double gain = (double)sens / 16.0;
        const double in = 0.3;
        MoTechSeatVec v = motech_seat_move(&t, (float)in, 0.0f);
        CHECK_NEAR(v.x, fmin(in * gain, 1.0), EPS);
        MoTechSeatVec diag = motech_seat_move(&t, 0.6f, 0.6f);
        CHECK(len(diag) <= 1.0 + EPS);
    }
    t.move_sensitivity = MOTECH_SEAT_FACTORY_SENSITIVITY;
    t.move_invert_x = 1;
    MoTechSeatVec v = motech_seat_move(&t, 0.5f, 0.25f);
    CHECK_NEAR(v.x, -0.5, EPS);
    CHECK_NEAR(v.y, 0.25, EPS);
    t.move_invert_y = 1;
    t.move_invert_x = 0;
    v = motech_seat_move(&t, 0.5f, 0.25f);
    CHECK_NEAR(v.x, 0.5, EPS);
    CHECK_NEAR(v.y, -0.25, EPS);
}

static void test_look_scale(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    for (int ratio = MOTECH_SEAT_MIN_VERTICAL_RATIO; ratio <= MOTECH_SEAT_MAX_VERTICAL_RATIO;
         ratio += 25) {
        t.look_vertical_ratio = ratio;
        MoTechSeatVec v = motech_seat_look_scale(&t, (MoTechSeatVec){0.4f, 0.5f});
        CHECK_NEAR(v.x, 0.4, EPS);
        CHECK_NEAR(v.y, 0.5 * (double)ratio / 100.0, EPS);
    }
    t.look_vertical_ratio = 100;
    t.stick_invert_x = 1;
    MoTechSeatVec v = motech_seat_look_scale(&t, (MoTechSeatVec){0.4f, 0.5f});
    CHECK_NEAR(v.x, -0.4, EPS);
    CHECK_NEAR(v.y, 0.5, EPS);
    t.stick_invert_x = 0;
    t.stick_invert_y = 1;
    v = motech_seat_look_scale(&t, (MoTechSeatVec){0.4f, 0.5f});
    CHECK_NEAR(v.x, 0.4, EPS);
    CHECK_NEAR(v.y, -0.5, EPS);
}

static void test_trigger_hysteresis(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    for (int pct = MOTECH_SEAT_MIN_TRIGGER; pct <= MOTECH_SEAT_MAX_TRIGGER; pct += 10) {
        t.trigger_threshold = pct;
        const float press = (float)pct / 100.0f;
        const float release = press - 0.1f;
        CHECK(!motech_seat_trigger_down(&t, press - 0.01f, false));
        CHECK(motech_seat_trigger_down(&t, press, false));
        CHECK(motech_seat_trigger_down(&t, 1.0f, false));
        /* The band between release and press keeps whatever state the trigger had. */
        const float mid = press - 0.05f;
        CHECK(!motech_seat_trigger_down(&t, mid, false));
        CHECK_EQ(motech_seat_trigger_down(&t, mid, true), mid > 0.0f);
        if (release > 0.0f) {
            CHECK(motech_seat_trigger_down(&t, release + 0.005f, true));
            CHECK(!motech_seat_trigger_down(&t, release - 0.01f, true));
        }
        CHECK(!motech_seat_trigger_down(&t, 0.0f, true));
        CHECK(!motech_seat_trigger_down(&t, 0.0f, false));
    }
    /* A press and release walk down a ramp flips exactly once each way. */
    t.trigger_threshold = 50;
    bool down = false;
    int flips = 0;
    for (int i = 0; i <= 100; i++) {
        const bool next = motech_seat_trigger_down(&t, (float)i / 100.0f, down);
        flips += next != down;
        down = next;
    }
    for (int i = 100; i >= 0; i--) {
        const bool next = motech_seat_trigger_down(&t, (float)i / 100.0f, down);
        flips += next != down;
        down = next;
    }
    CHECK_EQ(flips, 2);
}

static void test_semantic_layouts(void) {
    for (int l = MOTECH_SEAT_SOUTH_CONFIRM; l <= MOTECH_SEAT_EAST_CONFIRM; l++) {
        unsigned seen = 0;
        for (int f = MOTECH_SEAT_FACE_SOUTH; f <= MOTECH_SEAT_FACE_NORTH; f++) {
            MoTechSeatSemantic s = MOTECH_SEAT_CONFIRM;
            CHECK_EQ(motech_seat_semantic((MoTechSeatLayout)l, (MoTechSeatFace)f, &s), MOTECH_OK);
            seen |= 1u << (unsigned)s;
        }
        CHECK_EQ(seen, 0xFu);
    }
    MoTechSeatSemantic s = MOTECH_SEAT_ACTION;
    CHECK_EQ(motech_seat_semantic(MOTECH_SEAT_SOUTH_CONFIRM, MOTECH_SEAT_FACE_SOUTH, &s),
             MOTECH_OK);
    CHECK_EQ(s, MOTECH_SEAT_CONFIRM);
    CHECK_EQ(motech_seat_semantic(MOTECH_SEAT_EAST_CONFIRM, MOTECH_SEAT_FACE_SOUTH, &s), MOTECH_OK);
    CHECK_EQ(s, MOTECH_SEAT_CANCEL);
    CHECK_EQ(motech_seat_semantic(MOTECH_SEAT_EAST_CONFIRM, MOTECH_SEAT_FACE_EAST, &s), MOTECH_OK);
    CHECK_EQ(s, MOTECH_SEAT_CONFIRM);
    CHECK_EQ(motech_seat_semantic(MOTECH_SEAT_SOUTH_CONFIRM, MOTECH_SEAT_FACE_EAST, &s), MOTECH_OK);
    CHECK_EQ(s, MOTECH_SEAT_CANCEL);
    CHECK_EQ(motech_seat_semantic(MOTECH_SEAT_SOUTH_CONFIRM, MOTECH_SEAT_FACE_WEST, &s), MOTECH_OK);
    CHECK_EQ(s, MOTECH_SEAT_ACTION);
    CHECK_EQ(motech_seat_semantic(MOTECH_SEAT_EAST_CONFIRM, MOTECH_SEAT_FACE_NORTH, &s), MOTECH_OK);
    CHECK_EQ(s, MOTECH_SEAT_OPTION);

    s = MOTECH_SEAT_OPTION;
    CHECK_EQ(motech_seat_semantic((MoTechSeatLayout)7, MOTECH_SEAT_FACE_SOUTH, &s),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_seat_semantic(MOTECH_SEAT_SOUTH_CONFIRM, (MoTechSeatFace)9, &s),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_seat_semantic(MOTECH_SEAT_SOUTH_CONFIRM, MOTECH_SEAT_FACE_SOUTH, nullptr),
             MOTECH_ERR_INVALID);
    CHECK_EQ(s, MOTECH_SEAT_OPTION);
}

static void test_rumble(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    CHECK_NEAR(motech_seat_rumble(&t), 1.0, EPS);
    for (int pct = 0; pct <= MOTECH_SEAT_MAX_VIBRATION; pct += 20) {
        t.vibration_strength = pct;
        t.vibration = 1;
        CHECK_NEAR(motech_seat_rumble(&t), (double)pct / 100.0, EPS);
        t.vibration = 0;
        CHECK_EQ(motech_seat_rumble(&t), 0.0f);
    }
}

static void test_seat_independence(void) {
    MoTechSeatTuning seats[SEATS];
    for (int i = 0; i < SEATS; i++) {
        seats[i] = motech_seat_defaults();
        seats[i].vibration_strength = 10 + 20 * i;
        seats[i].vibration = i % 2 == 0;
        seats[i].trigger_threshold = MOTECH_SEAT_MIN_TRIGGER + 20 * i;
        seats[i].move_invert_x = i % 2;
        seats[i].look_vertical_ratio = 50 + 25 * i;
        seats[i].move_dead_zone = 5 * i;
        CHECK_EQ(motech_seat_validate(&seats[i]), MOTECH_OK);
    }
    for (int i = 0; i < SEATS; i++) {
        const double strength = (double)(10 + 20 * i) / 100.0;
        CHECK_NEAR(motech_seat_rumble(&seats[i]), i % 2 == 0 ? strength : 0.0, EPS);
        const double d = dead_of(5 * i);
        const double m = 0.5;
        MoTechSeatVec v = motech_seat_move(&seats[i], (float)m, 0.0f);
        const double want = m <= d ? 0.0 : (m - d) / (1.0 - d);
        CHECK_NEAR(v.x, i % 2 ? -want : want, EPS);
        MoTechSeatVec l = motech_seat_look_scale(&seats[i], (MoTechSeatVec){0.0f, 1.0f});
        CHECK_NEAR(l.y, (double)(50 + 25 * i) / 100.0, EPS);
        const float press = (float)(MOTECH_SEAT_MIN_TRIGGER + 20 * i) / 100.0f;
        CHECK(motech_seat_trigger_down(&seats[i], press, false));
        for (int j = 0; j < SEATS; j++) {
            if (j > i) {
                CHECK(!motech_seat_trigger_down(&seats[j], press - 0.01f, false));
            }
        }
    }
    /* Changing one seat leaves every other seat as it was. */
    const MoTechSeatTuning before = seats[2];
    seats[1].vibration_strength = 0;
    seats[1].curve = MOTECH_SEAT_CURVE_DYNAMIC;
    CHECK_EQ(memcmp(&before, &seats[2], sizeof(before)), 0);
    CHECK_NEAR(motech_seat_rumble(&seats[2]), 0.5, EPS);
    CHECK_NEAR(motech_seat_rumble(&seats[3]), 0.0, EPS);
}

/* Broken and far out axis values still give a vector inside the unit circle. */
static void test_hostile_axes(void) {
    static const float values[] = {0.0f, 1.0f, -1.0f, 3e38f, -3e38f, INFINITY, -INFINITY, NAN};
    constexpr unsigned count = sizeof(values) / sizeof(values[0]);
    MoTechSeatTuning t = motech_seat_defaults();
    for (int shape = MOTECH_SEAT_SHAPE_RADIAL; shape <= MOTECH_SEAT_SHAPE_AXIAL; shape++) {
        t.shape = shape;
        /* The axial shape judges each axis alone, so its corner reaches the square root of 2. */
        const double most = shape == MOTECH_SEAT_SHAPE_RADIAL ? 1.0 : sqrt(2.0);
        for (unsigned i = 0; i < count; i++) {
            for (unsigned j = 0; j < count; j++) {
                MoTechSeatVec v = motech_seat_look_shape(&t, values[i], values[j]);
                CHECK(isfinite(v.x) && isfinite(v.y) && len(v) <= most + EPS);
                MoTechSeatVec m = motech_seat_move(&t, values[i], values[j]);
                CHECK(isfinite(m.x) && isfinite(m.y) && len(m) <= 1.0 + EPS);
            }
        }
    }
    t.shape = MOTECH_SEAT_SHAPE_RADIAL;
    MoTechSeatVec far = motech_seat_move(&t, 3e38f, -3e38f);
    CHECK_NEAR(far.x, sqrt(0.5), EPS);
    CHECK_NEAR(far.y, -sqrt(0.5), EPS);
    MoTechSeatVec lost = motech_seat_move(&t, NAN, 1.0f);
    CHECK_EQ(lost.x, 0.0f);
    CHECK_NEAR(lost.y, 1.0, EPS);
    CHECK(!motech_seat_trigger_down(&t, NAN, false));
    CHECK(!motech_seat_trigger_down(&t, NAN, true));
}

/* An axial corner stays on the unit circle at every sensitivity, the factory one included. */
static void test_axial_corner(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    t.shape = MOTECH_SEAT_SHAPE_AXIAL;
    for (int sens = MOTECH_SEAT_MIN_SENSITIVITY; sens <= MOTECH_SEAT_MAX_SENSITIVITY; sens++) {
        t.move_sensitivity = sens;
        const double want = fmin(sqrt(2.0) * (double)sens / 16.0, 1.0);
        const MoTechSeatVec v = motech_seat_move(&t, 1.0f, -1.0f);
        CHECK_NEAR(len(v), want, EPS);
        CHECK_NEAR(v.x, -dbl(v.y), EPS);
    }
}

/* A broken or overflowing look vector never reaches the camera as a non finite number. */
static void test_hostile_look_scale(void) {
    MoTechSeatTuning t = motech_seat_defaults();
    t.look_vertical_ratio = MOTECH_SEAT_MAX_VERTICAL_RATIO;
    MoTechSeatVec v = motech_seat_look_scale(&t, (MoTechSeatVec){NAN, NAN});
    CHECK_EQ(v.x, 0.0f);
    CHECK_EQ(v.y, 0.0f);
    v = motech_seat_look_scale(&t, (MoTechSeatVec){INFINITY, FLT_MAX});
    CHECK_EQ(v.x, FLT_MAX);
    CHECK_EQ(v.y, FLT_MAX);
    t.stick_invert_x = 1;
    t.stick_invert_y = 1;
    v = motech_seat_look_scale(&t, (MoTechSeatVec){INFINITY, -INFINITY});
    CHECK_EQ(v.x, -FLT_MAX);
    CHECK_EQ(v.y, FLT_MAX);
}

/* One second of frames at a rate: a circling stick with a lost sample and a trigger squeeze. */
static void check_second_at(double hz) {
    MoTechSeatTuning t = motech_seat_defaults();
    t.shape = MOTECH_SEAT_SHAPE_AXIAL;
    const unsigned frames = (unsigned)hz;
    bool down = false;
    int flips = 0;
    double yaw = 0.0;
    for (unsigned f = 0; f <= frames; f++) {
        const double phase = (double)f / hz;
        const double turn = 2.0 * 3.14159265358979323846 * phase;
        const float x = f == frames / 2 ? NAN : (float)cos(turn);
        const float y = (float)sin(turn);
        CHECK(len(motech_seat_move(&t, x, y)) <= 1.0 + EPS);
        const MoTechSeatVec look = motech_seat_look_scale(&t, motech_seat_look_shape(&t, x, y));
        yaw += dbl(look.x) / hz;
        const float travel = (float)(1.0 - fabs(2.0 * phase - 1.0));
        const bool next = motech_seat_trigger_down(&t, travel, down);
        flips += next != down;
        down = next;
    }
    CHECK(fabs(yaw) <= DBL_MAX); /* MinGW-w64 warns on a double given to isfinite */
    CHECK_EQ(flips, 2);
    CHECK(!down);
}

int main(void) {
    test_begin();
    test_hostile_axes();
    test_axial_corner();
    test_hostile_look_scale();
    check_second_at(WEIRD_HZ_LOW);
    check_second_at(WEIRD_HZ_HIGH);
    test_defaults_and_validate();
    test_radial_dead_zone();
    test_axial_dead_zone();
    test_outer_dead_zone();
    test_curves();
    test_move_gain_and_invert();
    test_look_scale();
    test_trigger_hysteresis();
    test_semantic_layouts();
    test_rumble();
    test_seat_independence();
    return test_finish();
}
