#include <float.h>

#include "check.h"
#include "motech/gyro.h"
#include "motech/look_mailbox.h"

static constexpr double QUARTER = 1.57079632679489661923;
static constexpr float GRAVITY = 9.80665f;
static constexpr uint64_t START_NS = 1000;
static constexpr uint64_t STEP_NS = 4000000; /* 250 readings in a second */
static constexpr int SECOND = 250;
static constexpr double NEAR = 1e-5;

static const MoTechGyroTune TUNE = {
    .mode = MOTECH_GYRO_ALWAYS_ON, .sensitivity = 1.0, .vertical_ratio = 1.0};
static const MoTechGyroHold NOTHING = {0};
static const MoTechLookTune LOOK = {
    .yaw_per_second = 2.0, .pitch_per_second = 1.0, .pitch_min = -1.5, .pitch_max = 1.5};

/* One seat with a fake sensor: its readings come every STEP_NS. */
typedef struct Seat {
    MoTechGyro gyro;
    MoTechGyroTune tune;
    MoTechGyroHold hold;
    uint64_t now;
    MoTechLookAngles sum;
} Seat;

static Seat seat(void) {
    return (Seat){.tune = TUNE, .now = START_NS};
}

static MoTechLookAngles feed(Seat *s, uint32_t type, MoTechVec3 value) {
    const MoTechSensorEvent event = {.timestamp_ns = s->now, .type = type, .value = value};
    MoTechLookAngles turned = {7.0, 7.0};
    CHECK_EQ(motech_gyro_integrate(&s->gyro, &s->tune, &event, s->hold, &turned), MOTECH_OK);
    s->sum.yaw += turned.yaw;
    s->sum.pitch += turned.pitch;
    return turned;
}

/* Turns at a steady rate. The first reading of a stream starts the clock and adds nothing. */
static void turn(Seat *s, MoTechVec3 rate, int readings) {
    for (int i = 0; i < readings; i++) {
        s->now += STEP_NS;
        (void)feed(s, MOTECH_INPUT_GYRO, rate);
    }
}

static void lean(Seat *s, MoTechVec3 up) {
    const MoTechLookAngles none = feed(s, MOTECH_INPUT_ACCEL, motech_vec3_scale(up, GRAVITY));
    CHECK_EQ(none.yaw, 0.0);
    CHECK_EQ(none.pitch, 0.0);
}

static Seat started(void) {
    Seat s = seat();
    (void)feed(&s, MOTECH_INPUT_GYRO, motech_vec3(0.0f, 0.0f, 0.0f));
    return s;
}

/* A quarter turn of the device is a quarter turn of the view, in the signs of the look. */
static void test_real_world_turn(void) {
    Seat s = started();
    turn(&s, motech_vec3(0.0f, (float)QUARTER, 0.0f), SECOND);
    CHECK_NEAR(s.sum.yaw, QUARTER, NEAR);
    CHECK_EQ(s.sum.pitch, 0.0);
    s = started();
    turn(&s, motech_vec3((float)QUARTER / 2.0f, 0.0f, 0.0f), SECOND);
    CHECK_EQ(s.sum.yaw, 0.0);
    CHECK_NEAR(s.sum.pitch, QUARTER / 2.0, NEAR);
}

static void test_sensitivity_ratio_invert(void) {
    static const double ends[] = {MOTECH_GYRO_SENSITIVITY_MIN, 3.0, MOTECH_GYRO_SENSITIVITY_MAX};
    static const double ratios[] = {MOTECH_GYRO_VERTICAL_MIN, 1.0, MOTECH_GYRO_VERTICAL_MAX};
    for (int i = 0; i < 36; i++) {
        Seat s = started();
        s.tune.sensitivity = ends[i % 3];
        s.tune.vertical_ratio = ratios[i / 3 % 3];
        s.tune.invert_x = i / 9 % 2 != 0;
        s.tune.invert_y = i / 18 != 0;
        turn(&s, motech_vec3(0.25f, 0.5f, 0.0f), 50);
        const double yaw = 0.5 * 0.2 * s.tune.sensitivity;
        const double pitch = 0.25 * 0.2 * s.tune.sensitivity * s.tune.vertical_ratio;
        CHECK_NEAR(s.sum.yaw, s.tune.invert_x ? -yaw : yaw, NEAR);
        CHECK_NEAR(s.sum.pitch, s.tune.invert_y ? -pitch : pitch, NEAR);
    }
}

/* Each reading counts alone and in full, and the smallest turn is not cut. */
static void test_no_smoothing(void) {
    Seat s = started();
    static const float rates[] = {5.0f, 0.0f, -3.0f, 0x1p-20f, 0.0f, 30.0f};
    for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
        s.now += STEP_NS;
        const MoTechLookAngles t = feed(&s, MOTECH_INPUT_GYRO, motech_vec3(0.0f, rates[i], 0.0f));
        CHECK_NEAR(t.yaw, (double)rates[i] * 0.004, 1e-12);
    }
}

/* Player space: a turn around the vertical of the room is a yaw at every lean of the device. */
static void test_player_space(void) {
    for (int i = -8; i <= 8; i++) {
        const float angle = (float)i * (float)QUARTER / 8.0f;
        const MoTechVec3 up = motech_vec3(0.0f, cosf(angle), sinf(angle));
        Seat s = started();
        lean(&s, up);
        turn(&s, motech_vec3_scale(up, 0.5f), 50);
        CHECK_NEAR(s.sum.yaw, 0.1, NEAR);
        CHECK_EQ(s.sum.pitch, 0.0);
    }
    /* local space counts the up axis of the device alone */
    Seat flat = started();
    flat.tune.space = MOTECH_GYRO_SPACE_LOCAL;
    lean(&flat, motech_vec3(0.0f, 0.0f, 1.0f));
    turn(&flat, motech_vec3(0.0f, 0.0f, 0.5f), 50);
    CHECK_EQ(flat.sum.yaw, 0.0);
    turn(&flat, motech_vec3(0.0f, 0.5f, 0.0f), 50);
    CHECK_NEAR(flat.sum.yaw, 0.1, NEAR);
    /* a roll of an upright pad is no yaw, and player space without gravity is local space */
    Seat upright = started();
    lean(&upright, motech_vec3(0.0f, 1.0f, 0.0f));
    turn(&upright, motech_vec3(0.0f, 0.0f, 0.5f), 1);
    CHECK_NEAR(upright.sum.yaw, 0.0, 1e-9);
    Seat blind = started();
    turn(&blind, motech_vec3(0.0f, 0.5f, 0.5f), 50);
    CHECK_NEAR(blind.sum.yaw, 0.1, NEAR);
}

/* A yaw that leans up to 45 degrees from the vertical counts in full, and never more than that. */
static void test_player_lean(void) {
    Seat s = started();
    lean(&s, motech_vec3(0.0f, 1.0f, 0.0f));
    s.now += STEP_NS;
    const MoTechLookAngles full = feed(&s, MOTECH_INPUT_GYRO, motech_vec3(0.0f, 1.0f, 0.5f));
    CHECK_NEAR(full.yaw, sqrt(1.25) * 0.004, 1e-6);
    Seat far = started();
    lean(&far, motech_vec3(0.0f, 1.0f, 0.0f));
    far.now += STEP_NS;
    const MoTechLookAngles less = feed(&far, MOTECH_INPUT_GYRO, motech_vec3(0.0f, 0.1f, 1.0f));
    CHECK(less.yaw > 0.0 && less.yaw < 0.2 * 0.004);
}

/* Up stays fixed in the room: the gyro carries it at once and a shake does not move it. */
static void test_gravity(void) {
    Seat s = started();
    lean(&s, motech_vec3(0.0f, 1.0f, 0.0f));
    turn(&s, motech_vec3((float)QUARTER, 0.0f, 0.0f), SECOND); /* the pad ends face down */
    CHECK_NEAR(s.gyro.up.y, 0.0, 1e-3);
    CHECK_NEAR(s.gyro.up.z, -1.0, 1e-3);
    const MoTechVec3 before = s.gyro.up;
    s.now += STEP_NS;
    lean(&s, before);
    s.now += STEP_NS;
    lean(&s, motech_vec3(3.0f, 0.0f, 0.0f)); /* three times gravity is a shake */
    CHECK_NEAR(motech_vec3_dot(s.gyro.up, before), 1.0, 1e-6);
    s.now += STEP_NS;
    lean(&s, motech_vec3(0.05f, 0.0f, 0.0f)); /* free fall */
    CHECK_NEAR(motech_vec3_dot(s.gyro.up, before), 1.0, 1e-6);
    for (int i = 0; i < 3 * SECOND; i++) { /* a wrong direction settles */
        s.now += STEP_NS;
        lean(&s, motech_vec3(0.0f, 0.6f, -0.8f));
    }
    CHECK_NEAR(s.gyro.up.y, 0.6, 1e-2);
}

/* A device on the table shows its drift within a second, in every mode. */
static void test_drift(void) {
    const MoTechVec3 drift = {0.02f, -0.03f, 0.01f};
    Seat s = started();
    s.tune.mode = MOTECH_GYRO_OFF;
    for (int i = 0; i < SECOND + 10; i++) {
        s.now += STEP_NS;
        const float noise = i % 2 == 0 ? 0.005f : -0.005f;
        lean(&s, motech_vec3(0.0f, 1.0f, 0.0f));
        const MoTechVec3 rate = motech_vec3_add(drift, motech_vec3(noise, noise, noise));
        (void)feed(&s, MOTECH_INPUT_GYRO, rate);
    }
    CHECK(s.gyro.calibrated);
    CHECK_NEAR(s.gyro.drift.x, drift.x, 1e-3);
    CHECK_NEAR(s.gyro.drift.y, drift.y, 1e-3);
    CHECK_NEAR(s.gyro.drift.z, drift.z, 1e-3);
    s.tune.mode = MOTECH_GYRO_ALWAYS_ON;
    s.gyro.drift = drift;
    turn(&s, drift, SECOND / 2);
    CHECK_NEAR(s.sum.yaw, 0.0, 1e-9);
    CHECK_NEAR(s.sum.pitch, 0.0, 1e-9);
    turn(&s, motech_vec3_add(drift, motech_vec3(0.0f, 0.5f, 0.0f)), 1);
    CHECK_NEAR(s.sum.yaw, 0.002, 1e-8);
}

/* A slow steady aim, a shaking hand, a carried pad and a broken stream are no rest. */
static void test_no_false_drift(void) {
    Seat fast = started();
    turn(&fast, motech_vec3(0.0f, 0.15f, 0.0f), 2 * SECOND);
    CHECK(!fast.gyro.calibrated);
    CHECK_NEAR(fast.sum.yaw, 0.3, NEAR);
    Seat hand = started();
    Seat carried = started();
    Seat broken = started();
    for (int i = 0; i < 2 * SECOND; i++) {
        turn(&hand, motech_vec3(0.0f, i % 20 < 10 ? 0.03f : -0.03f, 0.0f), 1);
        lean(&carried, motech_vec3(0.0f, i % 20 < 10 ? 1.0f : 1.1f, 0.0f));
        turn(&carried, motech_vec3(0.0f, 0.01f, 0.0f), 1);
        broken.now += i % 100 == 0 ? 2 * (uint64_t)MOTECH_NS_PER_SECOND : 0;
        turn(&broken, motech_vec3(0.0f, 0.01f, 0.0f), 1);
    }
    CHECK(!hand.gyro.calibrated);
    CHECK(!carried.gyro.calibrated);
    CHECK(!broken.gyro.calibrated);
}

static void test_modes(void) {
    static const bool active[MOTECH_GYRO_MODE_COUNT][4] = {
        [MOTECH_GYRO_OFF] = {false, false, false, false},
        [MOTECH_GYRO_ALWAYS_ON] = {true, true, true, true},
        [MOTECH_GYRO_WHILE_AIMING] = {false, true, false, true},
        [MOTECH_GYRO_HOLD_TO_ENABLE] = {false, false, true, true},
        [MOTECH_GYRO_HOLD_TO_PAUSE] = {true, true, false, false}};
    for (int mode = 0; mode < MOTECH_GYRO_MODE_COUNT; mode++) {
        for (int i = 0; i < 4; i++) {
            Seat s = started();
            s.tune.mode = (MoTechGyroMode)mode;
            s.hold = (MoTechGyroHold){.aiming = i % 2 != 0, .button = i / 2 != 0};
            CHECK_EQ(motech_gyro_active(s.tune.mode, s.hold), active[mode][i]);
            turn(&s, motech_vec3(0.0f, 1.0f, 0.0f), 2);
            CHECK_NEAR(s.sum.yaw, active[mode][i] ? 0.008 : 0.0, 1e-9);
        }
    }
    CHECK(!motech_gyro_active(MOTECH_GYRO_MODE_COUNT, NOTHING));
}

/* The time under a closed gate is not owed: the gyro goes on from now, like a lifted mouse. */
static void test_ratchet(void) {
    Seat s = started();
    s.tune.mode = MOTECH_GYRO_HOLD_TO_PAUSE;
    turn(&s, motech_vec3(0.0f, 1.0f, 0.0f), 10);
    s.hold.button = true;
    turn(&s, motech_vec3(0.0f, -1.0f, 0.0f), 10);
    s.hold.button = false;
    turn(&s, motech_vec3(0.0f, 1.0f, 0.0f), 10);
    CHECK_NEAR(s.sum.yaw, 0.08, 1e-6);
}

/* The hardware clock alone gives the time: uneven readings add up and a hole adds nothing. */
static void test_time(void) {
    Seat s = seat();
    static const uint64_t steps[] = {0, 1000000, 9000000, 250000, 100000000};
    const MoTechVec3 rate = motech_vec3(0.0f, 1.0f, 0.0f);
    for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        s.now += steps[i];
        (void)feed(&s, MOTECH_INPUT_GYRO, rate);
    }
    CHECK_NEAR(s.sum.yaw, 0.11025, 1e-9);
    const double before = s.sum.yaw;
    (void)feed(&s, MOTECH_INPUT_GYRO, rate); /* the same reading again */
    s.now += 100000001;
    (void)feed(&s, MOTECH_INPUT_GYRO, rate);
    s.now = START_NS; /* the clock of another device */
    (void)feed(&s, MOTECH_INPUT_GYRO, rate);
    CHECK_EQ(s.sum.yaw, before);
    turn(&s, rate, 1);
    CHECK_NEAR(s.sum.yaw - before, 0.004, 1e-9);
}

static void refuse(const MoTechGyroTune *tune, const MoTechSensorEvent *event) {
    Seat s = started();
    const MoTechGyro before = s.gyro;
    MoTechLookAngles turned = {7.0, 7.0};
    CHECK_EQ(motech_gyro_integrate(&s.gyro, tune, event, NOTHING, &turned), MOTECH_ERR_INVALID);
    CHECK_EQ(s.gyro.gyro_ns, before.gyro_ns);
    CHECK_EQ(s.gyro.accel_ns, before.accel_ns);
    CHECK_EQ(turned.yaw, 7.0);
}

static void test_refusals(void) {
    const MoTechSensorEvent good = {.timestamp_ns = 2000, .type = MOTECH_INPUT_GYRO};
    refuse(nullptr, &good);
    refuse(&TUNE, nullptr);
    refuse(&(MoTechGyroTune){0}, &good);
    static const double scales[] = {0.0, 0.2, 10.5, -1.0, (double)NAN, (double)INFINITY};
    for (size_t i = 0; i < sizeof scales / sizeof scales[0]; i++) {
        MoTechGyroTune tune = TUNE;
        tune.sensitivity = scales[i];
        refuse(&tune, &good);
        tune = TUNE;
        tune.vertical_ratio = scales[i];
        refuse(&tune, &good);
    }
    MoTechGyroTune tune = TUNE;
    tune.mode = MOTECH_GYRO_MODE_COUNT;
    refuse(&tune, &good);
    tune = TUNE;
    tune.space = MOTECH_GYRO_SPACE_COUNT;
    refuse(&tune, &good);
    MoTechSensorEvent bad = good;
    bad.type = MOTECH_INPUT_MOTION;
    refuse(&TUNE, &bad);
    for (int i = 0; i < 3; i++) {
        bad = good;
        bad.type = i == 1 ? MOTECH_INPUT_ACCEL : MOTECH_INPUT_GYRO;
        bad.value = motech_vec3(i == 0 ? NAN : 0.0f, i == 1 ? INFINITY : 0.0f, i == 2 ? NAN : 0.0f);
        refuse(&TUNE, &bad);
    }
    MoTechGyro gyro = {0};
    MoTechLookAngles turned;
    CHECK_EQ(motech_gyro_integrate(nullptr, &TUNE, &good, NOTHING, &turned), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gyro_integrate(&gyro, &TUNE, &good, NOTHING, nullptr), MOTECH_ERR_INVALID);
}

/* The largest finite readings never put a value into the gyro that is not finite. */
static void test_extremes(void) {
    Seat s = started();
    lean(&s, motech_vec3(0.0f, 1.0f, 0.0f));
    turn(&s, motech_vec3(FLT_MAX, -FLT_MAX, FLT_MAX), 2);
    s.now += STEP_NS;
    (void)feed(&s, MOTECH_INPUT_ACCEL, motech_vec3(FLT_MAX, FLT_MAX, 0.0f));
    CHECK(isfinite(s.sum.yaw) && isfinite(s.sum.pitch));
    CHECK(isfinite(s.gyro.up.x) && isfinite(s.gyro.up.y));
    s.now += STEP_NS;
    lean(&s, motech_vec3(0.0f, 1.0f, 0.0f));
    for (int i = 0; i < SECOND; i++) {
        s.now += STEP_NS;
        lean(&s, motech_vec3(0.0f, 1.0f, 0.0f));
    }
    CHECK(s.gyro.up.y > 0.5f);
}

/* Stick and gyro turn one look together, the invert of the look leaves the gyro alone, the ticks
 * get the sum and a reset of the simulation drops it. */
static void test_stick_and_gyro(void) {
    MoTechLookMailbox *box = motech_look_mailbox_create();
    CHECK(box != nullptr);
    MoTechLookTune tune = LOOK;
    tune.invert_pitch = true;
    Seat s = started();
    MoTechLook look = {0};
    MoTechLook last_tick = {0};
    MoTechLook seen;
    MoTechLookAngles moved;
    MoTechLookAngles ticked = {0};
    bool reset = true;
    for (int i = 1; i <= 100; i++) {
        CHECK_EQ(motech_look_mailbox_accept(box, &look, &reset), MOTECH_OK);
        CHECK(!reset);
        CHECK_EQ(motech_look_stick(&look, &tune, -0.5, 0.25, 0.004), MOTECH_OK);
        s.now += STEP_NS;
        const MoTechLookAngles turned = feed(&s, MOTECH_INPUT_GYRO, motech_vec3(0.5f, 2.0f, 0.0f));
        CHECK_EQ(motech_look_turn(&look, &tune, turned), MOTECH_OK);
        CHECK_EQ(motech_look_mailbox_publish(box, &look), MOTECH_OK);
        if (i % 4 == 0) { /* the tick runs at a quarter of the rate of the sensor */
            CHECK_EQ(motech_look_mailbox_read(box, &seen), MOTECH_OK);
            CHECK_EQ(motech_look_consume(&seen, &last_tick, &moved), MOTECH_OK);
            ticked.yaw += moved.yaw;
            ticked.pitch += moved.pitch;
        }
    }
    CHECK_NEAR(look.yaw, -0.4 + 0.8, NEAR);
    CHECK_NEAR(look.pitch, -0.1 + 0.2, NEAR);
    CHECK_NEAR(ticked.yaw, look.yaw, 1e-12);
    CHECK_NEAR(ticked.pitch, look.pitch, 1e-12);
    CHECK_EQ(motech_look_mailbox_reset(box, &tune, (MoTechLookAngles){1.0, 0.5}), MOTECH_OK);
    CHECK_EQ(motech_look_mailbox_accept(box, &look, &reset), MOTECH_OK);
    CHECK(reset);
    CHECK_EQ(look.yaw, 1.0);
    motech_look_mailbox_destroy(box);
}

/* Two seats with a gyro each share nothing. */
static void test_seats(void) {
    Seat a = started();
    Seat b = started();
    b.tune.invert_x = true;
    for (int i = 0; i < 50; i++) {
        turn(&a, motech_vec3(0.0f, 1.0f, 0.0f), 1);
        turn(&b, motech_vec3(0.0f, 0.5f, 0.0f), 1);
    }
    CHECK_NEAR(a.sum.yaw, 0.2, NEAR);
    CHECK_NEAR(b.sum.yaw, -0.1, NEAR);
}

int main(void) {
    test_begin();
    test_real_world_turn();
    test_sensitivity_ratio_invert();
    test_no_smoothing();
    test_player_space();
    test_player_lean();
    test_gravity();
    test_drift();
    test_no_false_drift();
    test_modes();
    test_ratchet();
    test_time();
    test_refusals();
    test_extremes();
    test_stick_and_gyro();
    test_seats();
    return test_finish();
}
