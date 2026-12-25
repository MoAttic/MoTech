#include <malloc.h>

#include "check.h"
#include "core/conformance_toy.h"

/* The shape of the short matches: enough to join, predict, resimulate and compare. */
enum { RATE_TICKS = 64, TICKS = 32, SIM_TICKS = 24, SEED = 0x7E57, LATENCY_US = 10000, LOSS = 200 };

/* The bytes of the heap in use. A sanitizer reports 0, so the plain builds judge this. */
static size_t heap_in_use(void) {
    struct mallinfo2 heap = mallinfo2();
    return heap.uordblks + heap.hblkhd;
}

static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

/* A ROLLBACK ring with late commands steps and resimulates without growing the heap. */
static void check_no_allocation(void) {
    static MoTechToy toy;
    motech_toy_reset(&toy, SEED);
    MoTechSimOps sim = motech_toy_sim_ops(&toy);
    MoTechRollbackConfig config = {.table = MOTECH_TABLE_HEADER(MoTechRollbackConfig),
                                   .tier = MOTECH_SIM_TIER_ROLLBACK,
                                   .authority = 1,
                                   .tick_rate = {RATE_TICKS, MOTECH_NS_PER_SECOND},
                                   .sim = &sim,
                                   .history_ticks = MOTECH_ROLLBACK_HISTORY_USUAL_TICKS,
                                   .resim_ticks = MOTECH_ROLLBACK_RESIM_USUAL_TICKS};
    MoTechRollback *ring = nullptr;
    CHECK_EQ(motech_rollback_create(&config, &ring), MOTECH_OK);
    CHECK_EQ(motech_rollback_reset(ring, 0), MOTECH_OK);
    CHECK_EQ(motech_rollback_set_participants(ring, 3, 1), MOTECH_OK);
    size_t before = heap_in_use();
    for (uint64_t tick = 0; tick < SIM_TICKS; tick++) {
        MoTechMoveCmd cmd;
        motech_toy_command(SEED, 0, tick, &cmd);
        CHECK_EQ(motech_rollback_store(ring, 0, tick, &cmd), MOTECH_OK);
        CHECK_EQ(motech_rollback_advance(ring), 1);
        if (tick > 0) {
            motech_toy_command(SEED, 1, tick - 1, &cmd);
            CHECK_EQ(motech_rollback_store(ring, 1, tick - 1, &cmd), MOTECH_OK);
        }
    }
    CHECK_EQ(heap_in_use(), before);
    motech_rollback_destroy(ring);
}

/* The toy passes the title facing simulation check on every tier. */
static void check_sim(MoTechConformance *report) {
    static MoTechToy toy;
    static MoTechMoveCmd cmds[SIM_TICKS * MOTECH_PARTICIPANT_MAX];
    motech_toy_reset(&toy, SEED);
    for (uint64_t tick = 0; tick < SIM_TICKS; tick++) {
        for (uint32_t id = 0; id < MOTECH_TOY_PARTICIPANTS; id++) {
            motech_toy_command(SEED, (MoTechParticipantId)id, tick,
                               &cmds[tick * MOTECH_PARTICIPANT_MAX + id]);
        }
    }
    MoTechSimOps sim = motech_toy_sim_ops(&toy);
    for (uint32_t tier = MOTECH_SIM_TIER_LOCKSTEP; tier <= MOTECH_SIM_TIER_ROLLBACK; tier++) {
        CHECK_EQ(motech_conformance_sim(report, &sim, tier, cmds, SIM_TICKS), MOTECH_OK);
    }
    CHECK_EQ(motech_conformance_sim(report, &sim, MOTECH_SIM_TIER_PREDICT, cmds, 0),
             MOTECH_ERR_CONTRACT);
}

/* One short match of a tier over a lossy link. */
static void check_match(uint32_t tier) {
    MoTechConformanceSoak soak = {
        .tick_rate = {RATE_TICKS, MOTECH_NS_PER_SECOND},
        .link = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                 .seed = SEED,
                 .latency_us = LATENCY_US,
                 .loss_per_10000 = LOSS},
        .tier = tier,
        .ticks = TICKS,
        .peers = 2,
        .seats = 2,
        .bots = 1,
    };
    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    CHECK_EQ(motech_conformance_netplay(&report, &soak), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 0u);
    soak.seats = MOTECH_PEER_SEATS_MAX + 1;
    CHECK_EQ(motech_conformance_netplay(&report, &soak), MOTECH_ERR_INVALID);
}

/* A match the toy cannot play is refused before anything runs, so the report hears nothing. */
static void check_refused_soaks(void) {
    const MoTechConformanceSoak good = {
        .tick_rate = {RATE_TICKS, MOTECH_NS_PER_SECOND},
        .link = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig), .seed = SEED},
        .tier = MOTECH_SIM_TIER_PREDICT,
        .ticks = TICKS,
        .peers = 2,
        .seats = 2,
        .bots = 1,
    };
    MoTechConformanceSoak bad[12];
    constexpr size_t count = sizeof(bad) / sizeof(bad[0]);
    for (size_t i = 0; i < count; i++) {
        bad[i] = good;
    }
    bad[0].peers = 0;
    bad[1].peers = UINT32_MAX;
    bad[2].seats = 0;
    bad[3].bots = UINT32_MAX;
    bad[4].bots = MOTECH_TOY_PARTICIPANTS - 1; /* with four seats that is too many in all */
    bad[5].ticks = 0;
    bad[6].ticks = (1u << 20) + 1u;
    bad[7].tier = MOTECH_SIM_TIER_LOCKSTEP - 1;
    bad[8].tier = MOTECH_SIM_TIER_ROLLBACK + 1;
    bad[9].tick_rate = (MoTechTickRate){0, 0};
    bad[10].tick_rate = (MoTechTickRate){1001, MOTECH_NS_PER_SECOND};
    bad[11].tick_rate = (MoTechTickRate){UINT64_MAX, MOTECH_NS_PER_SECOND};
    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    for (size_t i = 0; i < count; i++) {
        CHECK_EQ(motech_conformance_netplay(&report, &bad[i]), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_conformance_netplay(nullptr, &good), MOTECH_ERR_INVALID);
    CHECK_EQ(report.passed, 0u);
    CHECK_EQ(report.failed, 0u);
}

int main(void) {
    test_begin();
    check_no_allocation();
    check_refused_soaks();

    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    CHECK_EQ(motech_conformance_participant(&report), MOTECH_OK);
    CHECK_EQ(motech_conformance_rollback(&report), MOTECH_OK);
    check_sim(&report);
    CHECK_EQ(report.failed, 1u); /* the refused run of no ticks */
    CHECK_EQ(motech_conformance_netplay(&report, nullptr), MOTECH_ERR_INVALID);

    check_match(MOTECH_SIM_TIER_LOCKSTEP);
    check_match(MOTECH_SIM_TIER_PREDICT);
    check_match(MOTECH_SIM_TIER_ROLLBACK);
    return test_finish();
}
