#include "motech/frame_limit.h"

#include "check.h"

/* The shared Sync and Frame Limit options on a fake clock and fake displays. */

constexpr uint64_t SECOND_NS = 1000000000u;
/* The picture loop spins much faster than any display under test. */
constexpr uint64_t SPIN_NS = 100000u;

static MoTechFrameLimit fixed(uint32_t hz) {
    return (MoTechFrameLimit){MOTECH_FRAME_LIMIT_FIXED, hz};
}

static uint32_t cap_of(MoTechSyncMode sync, MoTechFrameLimit limit, uint32_t display_mhz) {
    uint32_t cap = 0;
    CHECK_EQ(motech_frame_limit_cap(sync, limit, display_mhz, &cap), MOTECH_OK);
    return cap;
}

/* The frames that one second of a spinning loop draws. None may come ahead of its refresh. */
static uint32_t frames_in_a_second(uint32_t cap_mhz) {
    MoTechFramePacer pacer = {0};
    uint32_t frames = 0;
    bool ahead = false;
    for (uint64_t now = 0; now < SECOND_NS; now += SPIN_NS) {
        if (motech_frame_pacer_admit(&pacer, now, cap_mhz) == 1) {
            /* frame number n is due no sooner than n periods after the first */
            ahead = ahead || (uint64_t)frames * SECOND_NS * 1000u > now * cap_mhz;
            frames++;
        }
    }
    CHECK(!ahead);
    return frames;
}

static void check_auto(void) {
    const MoTechFrameLimit follow = {MOTECH_FRAME_LIMIT_AUTO, 0};
    CHECK_EQ(cap_of(MOTECH_SYNC_OFF, follow, 60000), 60000u);
    CHECK_EQ(cap_of(MOTECH_SYNC_VSYNC, follow, 60000), 60000u);
    CHECK_EQ(cap_of(MOTECH_SYNC_VSYNC, follow, 59940), 59940u);
    CHECK_EQ(cap_of(MOTECH_SYNC_VRR, follow, 60000), 57000u);
    CHECK_EQ(cap_of(MOTECH_SYNC_VRR, follow, 144000), 141000u);
    CHECK_EQ(cap_of(MOTECH_SYNC_OFF, follow, 4000000), 4000000u);
    CHECK_EQ(frames_in_a_second(cap_of(MOTECH_SYNC_VSYNC, follow, 60000)), 60u);
    CHECK_EQ(frames_in_a_second(cap_of(MOTECH_SYNC_VSYNC, follow, 59940)), 60u);
    CHECK_EQ(frames_in_a_second(cap_of(MOTECH_SYNC_VRR, follow, 60000)), 57u);
}

static void check_fixed_and_unlimited(void) {
    static const uint32_t rates[] = {1, 30, 144, 1000, 2001, 4294967};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        for (int sync = 0; sync < MOTECH_SYNC_COUNT; sync++) {
            CHECK_EQ(cap_of((MoTechSyncMode)sync, fixed(rates[i]), 0), rates[i] * 1000u);
        }
    }
    CHECK_EQ(frames_in_a_second(cap_of(MOTECH_SYNC_OFF, fixed(2000), 60000)), 2000u);
    const MoTechFrameLimit open = {MOTECH_FRAME_LIMIT_UNLIMITED, 0};
    CHECK_EQ(cap_of(MOTECH_SYNC_OFF, open, 60000), MOTECH_FRAME_LIMIT_UNCAPPED);
    CHECK_EQ(cap_of(MOTECH_SYNC_VRR, open, 0), MOTECH_FRAME_LIMIT_UNCAPPED);
}

/* Uncapped admits every call, and a cap set after it starts a new grid. */
static void check_uncapped(void) {
    MoTechFramePacer pacer = {0};
    CHECK_EQ(motech_frame_pacer_admit(&pacer, 0, 60000), 1);
    for (uint64_t now = 1; now <= 1000; now++) {
        CHECK_EQ(motech_frame_pacer_admit(&pacer, now, MOTECH_FRAME_LIMIT_UNCAPPED), 1);
    }
    CHECK_EQ(motech_frame_pacer_admit(&pacer, 1001, 60000), 1);
    CHECK_EQ(motech_frame_pacer_admit(&pacer, 1002, 60000), 0);
}

static void check_refusals(void) {
    const MoTechFrameLimit follow = {0};
    uint32_t cap = 7;
    CHECK_EQ(motech_frame_limit_cap(MOTECH_SYNC_OFF, follow, 0, &cap), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_limit_cap(MOTECH_SYNC_VRR, follow, 3000, &cap), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_limit_cap(MOTECH_SYNC_OFF, fixed(0), 60000, &cap), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_limit_cap(MOTECH_SYNC_OFF, fixed(4294968), 60000, &cap),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_limit_cap(MOTECH_SYNC_COUNT, follow, 60000, &cap), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_limit_cap(MOTECH_SYNC_OFF, follow, 60000, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(cap, 7u);
    CHECK_EQ(motech_frame_pacer_admit(nullptr, 0, 60000), MOTECH_ERR_INVALID);
}

/* After a long stall the pacer draws one frame and no burst. */
static void check_hitch(void) {
    MoTechFramePacer pacer = {0};
    CHECK_EQ(motech_frame_pacer_admit(&pacer, 0, 1000000), 1);
    CHECK_EQ(motech_frame_pacer_admit(&pacer, SECOND_NS, 1000000), 1);
    CHECK_EQ(motech_frame_pacer_admit(&pacer, SECOND_NS + 1, 1000000), 0);
    CHECK_EQ(motech_frame_pacer_admit(&pacer, SECOND_NS + 1000000u, 1000000), 1);
}

static void check_text(void) {
    static const char *const bad[] = {"",     "0",       "060",  "-1",       "+60",       "60 ",
                                      "60.0", "4294968", "Auto", "uncapped", "4294967356"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        MoTechFrameLimit limit = fixed(75);
        CHECK_EQ(motech_frame_limit_parse(bad[i], &limit), MOTECH_ERR_INVALID);
        CHECK_EQ(limit.hz, 75u);
    }
    static const char *const good[] = {"auto", "unlimited", "1", "90", "2001", "4294967"};
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        MoTechFrameLimit limit = {0};
        char key[MOTECH_FRAME_LIMIT_TEXT_MAX];
        CHECK_EQ(motech_frame_limit_parse(good[i], &limit), MOTECH_OK);
        CHECK_EQ(motech_frame_limit_key(limit, key, sizeof(key)), MOTECH_OK);
        CHECK_STR(key, good[i]);
    }
    char label[MOTECH_FRAME_LIMIT_TEXT_MAX];
    CHECK_EQ(motech_frame_limit_label(fixed(2000), label, sizeof(label)), MOTECH_OK);
    CHECK_STR(label, "2000 Hz");
    CHECK_STR(motech_sync_mode_label(MOTECH_SYNC_VSYNC), "VSync");
    CHECK_STR(motech_sync_mode_key(MOTECH_SYNC_VRR), "vrr");
    CHECK(motech_sync_mode_key(MOTECH_SYNC_COUNT) == nullptr);
}

static void check_cvars(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    CHECK(cvars != nullptr);
    MoTechSyncMode sync = MOTECH_SYNC_OFF;
    MoTechFrameLimit limit = fixed(75);
    CHECK_EQ(motech_frame_limit_read(cvars, &sync, &limit), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_frame_limit_register(cvars, MOTECH_SYNC_VSYNC), MOTECH_OK);
    CHECK_EQ(motech_frame_limit_read(cvars, &sync, &limit), MOTECH_OK);
    CHECK_EQ(sync, MOTECH_SYNC_VSYNC);
    CHECK_EQ(limit.kind, MOTECH_FRAME_LIMIT_UNLIMITED);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_R_SYNC, "on"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_R_FRAMELIMIT, "0"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_R_FRAMELIMIT, "auto"), MOTECH_OK);
    CHECK_EQ(motech_frame_limit_read(cvars, &sync, &limit), MOTECH_OK);
    CHECK_EQ(limit.kind, MOTECH_FRAME_LIMIT_AUTO);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_R_FRAMELIMIT, "2000"), MOTECH_OK);
    CHECK_EQ(motech_frame_limit_read(cvars, &sync, &limit), MOTECH_OK);
    CHECK_EQ(limit.kind, MOTECH_FRAME_LIMIT_FIXED);
    CHECK_EQ(limit.hz, 2000);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_R_FRAMELIMIT, "unlimited"), MOTECH_OK);
    motech_cvar_registry_destroy(cvars);
}

int main(void) {
    test_begin();
    check_auto();
    check_fixed_and_unlimited();
    check_uncapped();
    check_refusals();
    check_hitch();
    check_text();
    check_cvars();
    return test_finish();
}
