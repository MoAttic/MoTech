#include <pthread.h>

#include "check.h"
#include "motech/look_mailbox.h"

static constexpr int MOVES = 4000;
static constexpr int READS = 4000;
static constexpr int RESETS = 64;
/* Binary fractions, so every sum below is exact. */
static constexpr double PER_COUNT = 0x1p-20;
static constexpr double PER_RESET = 0x1p-6;

static const MoTechLookTune TUNE = {.yaw_per_count = PER_COUNT,
                                    .pitch_per_count = PER_COUNT,
                                    .pitch_min = -1.0,
                                    .pitch_max = 1.0};

typedef struct Shared {
    MoTechLookMailbox *box;
    int torn;
    int backwards;
} Shared;

/* Every view of a generation holds pitch == turned and yaw == its reset yaw plus turned, so a
 * mix of two snapshots breaks one of the two. */
static bool whole(const MoTechLook *look) {
    return look->pitch == look->turned &&
           look->yaw == (double)look->generation * PER_RESET + look->turned;
}

static void input_step(MoTechLookMailbox *box, MoTechLook *look) {
    bool reset = false;
    CHECK_EQ(motech_look_mailbox_accept(box, look, &reset), MOTECH_OK);
    if (!reset) {
        CHECK_EQ(motech_look_mouse(look, &TUNE, 1.0, 1.0), MOTECH_OK);
    }
    CHECK_EQ(motech_look_mailbox_publish(box, look), MOTECH_OK);
}

static void *input_thread(void *arg) {
    Shared *shared = arg;
    MoTechLook look = {0};
    for (int i = 0; i < MOVES; i++) {
        input_step(shared->box, &look);
    }
    return nullptr;
}

static void *render_thread(void *arg) {
    Shared *shared = arg;
    uint64_t seen = 0;
    for (int i = 0; i < READS; i++) {
        MoTechLook look;
        if (motech_look_mailbox_read(shared->box, &look) != MOTECH_OK || !whole(&look)) {
            shared->torn++;
        } else if (look.generation < seen) {
            shared->backwards++;
        } else {
            seen = look.generation;
        }
    }
    return nullptr;
}

/* The three roles run at once: this thread is the simulation. */
static void test_threads(void) {
    Shared shared = {.box = motech_look_mailbox_create()};
    CHECK(shared.box != nullptr);
    pthread_t input;
    pthread_t render;
    CHECK_EQ(pthread_create(&input, nullptr, input_thread, &shared), 0);
    CHECK_EQ(pthread_create(&render, nullptr, render_thread, &shared), 0);
    for (int i = 1; i <= RESETS; i++) {
        const MoTechLookAngles to = {(double)i * PER_RESET, 0.0};
        CHECK_EQ(motech_look_mailbox_reset(shared.box, &TUNE, to), MOTECH_OK);
        MoTechLook look;
        CHECK_EQ(motech_look_mailbox_read(shared.box, &look), MOTECH_OK);
        CHECK_EQ(look.generation, (uint64_t)i);
        CHECK(whole(&look));
    }
    CHECK_EQ(pthread_join(input, nullptr), 0);
    CHECK_EQ(pthread_join(render, nullptr), 0);
    CHECK_EQ(shared.torn, 0);
    CHECK_EQ(shared.backwards, 0);
    motech_look_mailbox_destroy(shared.box);
}

/* One thread, step by step: a reset wins over counts queued before it. */
static void test_reset_order(void) {
    MoTechLookMailbox *box = motech_look_mailbox_create();
    CHECK(box != nullptr);
    MoTechLook look = {0};
    MoTechLook seen;
    bool reset = true;
    CHECK_EQ(motech_look_mailbox_read(box, &seen), MOTECH_OK);
    CHECK_EQ(seen.yaw, 0.0);
    input_step(box, &look);
    CHECK_EQ(motech_look_mailbox_reset(box, &TUNE, (MoTechLookAngles){PER_RESET, 0.0}), MOTECH_OK);
    /* posted after the accept of this poll: its publication loses against the reset */
    CHECK_EQ(motech_look_mailbox_publish(box, &look), MOTECH_OK);
    CHECK_EQ(motech_look_mailbox_read(box, &seen), MOTECH_OK);
    CHECK_EQ(seen.yaw, PER_RESET);
    CHECK_EQ(seen.turned, 0.0);
    CHECK_EQ(motech_look_mailbox_accept(box, &look, &reset), MOTECH_OK);
    CHECK(reset);
    CHECK_EQ(look.yaw, PER_RESET);
    CHECK_EQ(motech_look_mailbox_accept(box, &look, &reset), MOTECH_OK);
    CHECK(!reset);
    const MoTechLook stale = {0};
    CHECK_EQ(motech_look_mailbox_publish(box, &stale), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_mailbox_publish(nullptr, &look), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_mailbox_accept(box, &look, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_mailbox_reset(box, nullptr, (MoTechLookAngles){0}), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_mailbox_reset(nullptr, &TUNE, (MoTechLookAngles){0}),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_look_mailbox_read(box, nullptr), MOTECH_ERR_INVALID);
    motech_look_mailbox_destroy(box);
    motech_look_mailbox_destroy(nullptr);
}

int main(void) {
    test_begin();
    test_reset_order();
    test_threads();
    return test_finish();
}
