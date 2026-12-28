#include "motech/death_handoff.h"

#include <math.h>

#include "motech/physics.h"
#include "motech/ragdoll_profile.h"
#include "motech/status.h"

#include "check.h"

/* A cartridge title: ten clips in use. Two wait for a look and four have no cause, so none of the
 * six has a mark. */
static const MoTechDeathMark CARTRIDGE_MARKS[] = {
    {7000, 0.4}, {7004, 0.0}, {7005, 0.2}, {7010, 0.0},
    {7020, 0.0}, {7200, 0.4}, {7500, 0.4}, {7505, 0.4},
};
static const MoTechDeathProfile CARTRIDGE = {CARTRIDGE_MARKS, 8};

/* A second title with its own clip numbers and one mark past the shared time. */
static const MoTechDeathMark SECOND_MARKS[] = {{0, 1.0}, {1, 0.0}, {3, 0.2}};
static const MoTechDeathProfile SECOND = {SECOND_MARKS, 3};

/* A game without any mark. */
static const MoTechDeathProfile BARE = {nullptr, 0};

static const MoTechTickRate RATE_60 = {60, MOTECH_NS_PER_SECOND};

static double seconds_of(const MoTechDeathProfile *profile, uint32_t clip) {
    double seconds = -1.0;
    CHECK_EQ(motech_death_release_seconds(profile, clip, &seconds), MOTECH_OK);
    return seconds;
}

static uint32_t ticks_of(const MoTechDeathProfile *profile, uint32_t clip, MoTechTickRate rate) {
    uint32_t ticks = UINT32_MAX;
    CHECK_EQ(motech_death_release_ticks(profile, clip, rate, &ticks), MOTECH_OK);
    return ticks;
}

static void test_mark_hit(void) {
    static const uint32_t shared[] = {7000, 7200, 7500, 7505};
    for (size_t i = 0; i < sizeof shared / sizeof shared[0]; i++) {
        CHECK(seconds_of(&CARTRIDGE, shared[i]) == 0.4);
    }
    CHECK(seconds_of(&CARTRIDGE, 7005) == 0.2);
    CHECK(seconds_of(&SECOND, 0) == 1.0);
    CHECK(seconds_of(&SECOND, 3) == 0.2);
    CHECK_EQ(ticks_of(&CARTRIDGE, 7005, RATE_60), 12u);
    CHECK_EQ(ticks_of(&SECOND, 0, RATE_60), 60u);
}

static void test_instant_release(void) {
    static const uint32_t instant[] = {7004, 7010, 7020};
    for (size_t i = 0; i < sizeof instant / sizeof instant[0]; i++) {
        CHECK(seconds_of(&CARTRIDGE, instant[i]) == 0.0);
        CHECK_EQ(ticks_of(&CARTRIDGE, instant[i], RATE_60), 0u);
    }
    CHECK_EQ(ticks_of(&SECOND, 1, RATE_60), 0u);
}

static void test_fallback(void) {
    static const uint32_t unmarked[] = {0, 7043, 7044, 7100, 7101, 7201, 7400, UINT32_MAX};
    for (size_t i = 0; i < sizeof unmarked / sizeof unmarked[0]; i++) {
        CHECK(seconds_of(&CARTRIDGE, unmarked[i]) == 0.4);
    }
    CHECK(seconds_of(&SECOND, 2) == 0.4);
    CHECK(seconds_of(&BARE, 7000) == 0.4);
    CHECK_EQ(ticks_of(&BARE, 0, RATE_60), 24u);
    CHECK_EQ(ticks_of(&BARE, 0, (MoTechTickRate){30, MOTECH_NS_PER_SECOND}), 12u);
}

/* A mark above 0 but under half a tick still takes one tick, unlike a mark of 0. */
static void test_short_mark(void) {
    static const MoTechDeathMark marks[] = {{5, 0.001}};
    static const MoTechDeathProfile profile = {marks, 1};
    CHECK_EQ(ticks_of(&profile, 5, RATE_60), 1u);
}

static void check_refused(const MoTechDeathProfile *profile) {
    double seconds = 7.0;
    uint32_t ticks = 7;
    CHECK_EQ(motech_death_profile_check(profile), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_death_release_seconds(profile, 1, &seconds), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_death_release_ticks(profile, 1, RATE_60, &ticks), MOTECH_ERR_INVALID);
    CHECK(seconds == 7.0);
    CHECK_EQ(ticks, 7u);
}

static void test_refusals(void) {
    CHECK_EQ(motech_death_profile_check(&CARTRIDGE), MOTECH_OK);
    CHECK_EQ(motech_death_profile_check(&SECOND), MOTECH_OK);
    CHECK_EQ(motech_death_profile_check(&BARE), MOTECH_OK);
    check_refused(nullptr);
    check_refused(&(MoTechDeathProfile){nullptr, 1});
    const double wrong[] = {-0.1, (double)NAN, (double)INFINITY, 2.0 * MOTECH_PHYSICS_SECONDS_MOST};
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        const MoTechDeathMark mark = {1, wrong[i]};
        check_refused(&(MoTechDeathProfile){&mark, 1});
    }
    const MoTechDeathMark twice[] = {{1, 0.1}, {1, 0.2}};
    check_refused(&(MoTechDeathProfile){twice, 2});
    const MoTechDeathMark falling[] = {{2, 0.1}, {1, 0.2}};
    check_refused(&(MoTechDeathProfile){falling, 2});

    uint32_t ticks = 7;
    CHECK_EQ(motech_death_release_seconds(&BARE, 1, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_death_release_ticks(&BARE, 1, RATE_60, nullptr), MOTECH_ERR_INVALID);
    /* a bad rate is refused for an instant release too */
    CHECK_EQ(motech_death_release_ticks(&CARTRIDGE, 7004, (MoTechTickRate){0, 1}, &ticks),
             MOTECH_ERR_INVALID);
    CHECK_EQ(ticks, 7u);
}

/* A made up clip that leaps: 2 m/s along x, 4.9 m/s up and gravity, one root joint. It leaves the
 * ground in tick 0 and lands after a second. */
static MoTechPose leap(uint32_t tick) {
    const float seconds = (float)tick / 60.0f;
    const float height = 1.0f + 4.9f * seconds - 4.9f * seconds * seconds;
    return (MoTechPose){{2.0f * seconds, height, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}};
}

/* Runs one death as a game does and returns the tick of the release. The ragdoll is made once. */
static uint32_t die_leaping(const MoTechDeathProfile *profile, uint32_t clip,
                            MoTechRagdollJoint *joint) {
    uint32_t released = UINT32_MAX;
    uint32_t releases = 0;
    for (uint32_t tick = 0; tick < 60; tick++) {
        MoTechDeathStage stage = MOTECH_DEATH_CLIP;
        CHECK_EQ(motech_death_stage(profile, clip, RATE_60, tick, &stage), MOTECH_OK);
        if (stage == MOTECH_DEATH_CLIP) {
            CHECK_EQ(releases, 0u);
        } else if (stage == MOTECH_DEATH_RELEASE) {
            const MoTechPose before = leap(tick > 0 ? tick - 1 : 0);
            const MoTechPose now = leap(tick);
            const MoTechRagdollEntry entry = {&before, &now, 1, RATE_60, 30.0f};
            CHECK_EQ(motech_ragdoll_enter(&entry, joint, 1), MOTECH_OK);
            released = tick;
            releases++;
        } else {
            CHECK_EQ(stage, MOTECH_DEATH_RAGDOLL);
            CHECK_EQ(releases, 1u);
        }
    }
    CHECK_EQ(releases, 1u);
    return released;
}

/* A body in the air follows its clip to the mark and keeps the speed of the clip from there. */
static void test_airborne_follows_to_mark(void) {
    static const MoTechDeathMark marks[] = {{7, 0.8}};
    static const MoTechDeathProfile profile = {marks, 1};
    MoTechRagdollJoint joint = {0};
    CHECK_EQ(die_leaping(&profile, 7, &joint), 48u);
    CHECK(leap(48).position.y > 1.5f); /* still in the air */
    CHECK_NEAR(joint.body.position.x, 1.6, 1e-5);
    CHECK_NEAR(joint.body.position.y, leap(48).position.y, 1e-5);
    CHECK_NEAR(joint.body.velocity.x, 2.0, 1e-3);
    CHECK_NEAR(joint.body.velocity.y, (leap(48).position.y - leap(47).position.y) * 60.0f, 1e-3);
    CHECK(joint.body.velocity.y < -2.0f); /* past the top, on the way down */

    CHECK_EQ(die_leaping(&BARE, 7, &joint), 24u); /* no mark: 0.4 s */
    CHECK_NEAR(joint.body.position.y, leap(24).position.y, 1e-5);
    CHECK(joint.body.velocity.y > 0.0f);
    CHECK_EQ(die_leaping(&CARTRIDGE, 7004, &joint), 0u); /* a mark of 0 */
}

static void test_stage_refusals(void) {
    MoTechDeathStage stage = MOTECH_DEATH_RAGDOLL;
    CHECK_EQ(motech_death_stage(nullptr, 1, RATE_60, 0, &stage), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_death_stage(&BARE, 1, (MoTechTickRate){0, 1}, 0, &stage), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_death_stage(&BARE, 1, RATE_60, 0, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(stage, MOTECH_DEATH_RAGDOLL);
    CHECK_EQ(motech_death_stage(&BARE, 1, RATE_60, UINT32_MAX, &stage), MOTECH_OK);
    CHECK_EQ(stage, MOTECH_DEATH_RAGDOLL);
}

int main(void) {
    test_begin();
    test_mark_hit();
    test_instant_release();
    test_fallback();
    test_short_mark();
    test_refusals();
    test_airborne_follows_to_mark();
    test_stage_refusals();
    return test_finish();
}
