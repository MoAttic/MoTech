#include "conformance_toy.h"

#include <math.h>
#include <string.h>

/**
 * @module Checks the tick ring in every tier and the rewind of lag compensation. Late commands MUST
 * end in the same hashes as commands that came on time.
 */

/** The values of the ring checks. */
enum {
    RATE_TICKS = 64,
    RATE_SLOW = 37,
    RATE_FAST = 984,
    SEED = 0x5EED,
    ACTIVE = 0xF,
    LAST_ID = 3,
    REMOTE_FIRST = 2,
    ACTIVE_COUNT = 4,
    RUN_TICKS = 40,
    LATE_BY = 4,
    FAR_AHEAD = 1000,
    PREDICT_TICKS = 48,
    LATE_TICK = 16,
    REWIND_TICK = 40,
    REWIND_BACK = 4,
    FUTURE = 10,
    FULL_AXIS = 32767
};

static constexpr uint64_t US_PER_SECOND = 1000000;
static constexpr uint64_t NS_PER_US = 1000;

/** One toy world with its tables and its ring. */
typedef struct Rig {
    MoTechToy toy;
    MoTechSimOps sim;
    MoTechLagOps lag;
    MoTechRollback *ring;
    uint32_t rate; /* ticks per second */
} Rig;

/** What one probe inside a step found. */
typedef struct Probe {
    MoTechConformance *report;
    Rig *rig;
    uint64_t tick; /* the tick that the probe acts in */
    uint64_t now;  /* the tick being stepped */
} Probe;

/** The settings of a ring of one tier. */
static MoTechRollbackConfig ring_config(Rig *rig, uint32_t tier, uint32_t authority, bool lag) {
    bool rollback = tier == MOTECH_SIM_TIER_ROLLBACK;
    MoTechRollbackConfig config = {
        .table = MOTECH_TABLE_HEADER(MoTechRollbackConfig),
        .tier = tier,
        .authority = authority,
        .tick_rate = {rig->rate, MOTECH_NS_PER_SECOND},
        .sim = &rig->sim,
        .history_ticks = MOTECH_ROLLBACK_HISTORY_USUAL_TICKS,
        .resim_ticks = rollback ? MOTECH_ROLLBACK_RESIM_USUAL_TICKS : 0,
        .blend_us = MOTECH_ROLLBACK_BLEND_USUAL_US,
    };
    if (lag) {
        config.lag = &rig->lag;
        config.lag_ticks = MOTECH_ROLLBACK_LAG_USUAL_TICKS;
        config.lag_cap_us = MOTECH_ROLLBACK_LAG_CAP_USUAL_US;
    }
    return config;
}

/** Builds the tables of a fresh world that ticks at a rate. */
static void rig_world(Rig *rig, uint32_t rate) {
    *rig = (Rig){.rate = rate};
    motech_toy_reset(&rig->toy, SEED);
    rig->sim = motech_toy_sim_ops(&rig->toy);
    rig->lag = motech_toy_lag_ops(&rig->toy);
}

/** Creates a ring at tick 0 over a fresh world. False when any call refuses. */
static bool rig_open(Rig *rig, const MoTechRollbackConfig *config, uint64_t active,
                     uint64_t local) {
    return motech_rollback_create(config, &rig->ring) == MOTECH_OK &&
           motech_rollback_reset(rig->ring, 0) == MOTECH_OK &&
           motech_rollback_set_participants(rig->ring, active, local) == MOTECH_OK;
}

/** Stores the scripted commands of a range of participants for one tick. */
static void store_range(MoTechConformance *r, Rig *rig, uint64_t tick, uint32_t first,
                        uint32_t end) {
    for (uint32_t id = first; id < end; id++) {
        MoTechMoveCmd cmd;
        motech_toy_command(SEED, (MoTechParticipantId)id, tick, &cmd);
        MOTECH_TOY_EXPECT(
            r, motech_rollback_store(rig->ring, (MoTechParticipantId)id, tick, &cmd) == MOTECH_OK);
    }
}

/** Both rings hold the same hash for every tick below `end`. */
static void compare_hashes(MoTechConformance *r, const Rig *a, const Rig *b, uint64_t end) {
    for (uint64_t tick = 0; tick < end; tick++) {
        uint64_t first = 0;
        uint64_t second = 1;
        MOTECH_TOY_EXPECT(r, motech_rollback_hash(a->ring, tick, &first) == MOTECH_OK);
        MOTECH_TOY_EXPECT(r, motech_rollback_hash(b->ring, tick, &second) == MOTECH_OK);
        MOTECH_TOY_EXPECT(r, first == second);
    }
}

/** LOCKSTEP waits for every command and reaches the same hashes however late they come. */
static void check_lockstep(MoTechConformance *r, Rig *a, Rig *b) {
    MoTechRollbackConfig ca = ring_config(a, MOTECH_SIM_TIER_LOCKSTEP, 1, false);
    MoTechRollbackConfig cb = ring_config(b, MOTECH_SIM_TIER_LOCKSTEP, 1, false);
    if (!rig_open(a, &ca, ACTIVE, ACTIVE) || !rig_open(b, &cb, ACTIVE, 1)) {
        MOTECH_TOY_EXPECT(r, false);
        return;
    }
    for (uint64_t tick = 0; tick < RUN_TICKS; tick++) {
        store_range(r, a, tick, 0, ACTIVE_COUNT);
        MOTECH_TOY_EXPECT(r, motech_rollback_advance(a->ring) == 1);
        store_range(r, b, tick, 0, LAST_ID);
        MOTECH_TOY_EXPECT(r, motech_rollback_advance(b->ring) == 0);
        store_range(r, b, tick, LAST_ID, ACTIVE_COUNT);
        MOTECH_TOY_EXPECT(r, motech_rollback_advance(b->ring) == 1);
    }
    MOTECH_TOY_EXPECT(r, motech_rollback_tick(a->ring) == RUN_TICKS);
    compare_hashes(r, a, b, RUN_TICKS);
}

/** ROLLBACK with late remote commands ends in the hashes of the ring that had them on time. */
static void check_resimulation(MoTechConformance *r, Rig *a, Rig *b) {
    for (uint64_t tick = 0; tick <= RUN_TICKS; tick++) {
        store_range(r, a, tick, 0, ACTIVE_COUNT);
        MOTECH_TOY_EXPECT(r, motech_rollback_advance(a->ring) == 1);
        store_range(r, b, tick, 0, REMOTE_FIRST);
        if (tick >= LATE_BY) {
            store_range(r, b, tick - LATE_BY, REMOTE_FIRST, ACTIVE_COUNT);
        }
        if (tick < RUN_TICKS) {
            MOTECH_TOY_EXPECT(r, motech_rollback_advance(b->ring) == 1);
        }
    }
    for (uint64_t tick = RUN_TICKS - LATE_BY + 1; tick <= RUN_TICKS; tick++) {
        store_range(r, b, tick, REMOTE_FIRST, ACTIVE_COUNT);
    }
    MOTECH_TOY_EXPECT(r, motech_rollback_advance(b->ring) == 1);
    compare_hashes(r, a, b, RUN_TICKS + 1);
    MoTechRollbackStats stats = {.table = MOTECH_TABLE_HEADER(MoTechRollbackStats)};
    MOTECH_TOY_EXPECT(r, motech_rollback_stats(b->ring, &stats) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, stats.resimulated > 0 && stats.steps > 0);
}

/** A store is refused for a second value, a far tick and a bad participant. */
static void check_store(MoTechConformance *r, Rig *a) {
    uint64_t tick = motech_rollback_tick(a->ring);
    MoTechMoveCmd cmd;
    motech_toy_command(SEED, 0, tick, &cmd);
    MOTECH_TOY_EXPECT(r, motech_rollback_store(a->ring, 0, tick, &cmd) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_rollback_store(a->ring, 0, tick, &cmd) == MOTECH_OK);
    cmd.yaw++;
    MOTECH_TOY_EXPECT(r, motech_rollback_store(a->ring, 0, tick, &cmd) == MOTECH_ERR_EXISTS);
    MOTECH_TOY_EXPECT(r, motech_rollback_store(a->ring, MOTECH_PARTICIPANT_MAX, tick, &cmd) ==
                             MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, motech_rollback_store(a->ring, 0, tick + FAR_AHEAD, &cmd) ==
                             MOTECH_ERR_INVALID);
    cmd.tick = (uint32_t)(tick + FAR_AHEAD);
    MOTECH_TOY_EXPECT(r,
                      motech_rollback_store(a->ring, 0, tick + FAR_AHEAD, &cmd) == MOTECH_ERR_FULL);
    MOTECH_TOY_EXPECT(r,
                      motech_rollback_set_participants(a->ring, 1, ACTIVE) == MOTECH_ERR_INVALID);
}

/** ROLLBACK waits once the oldest unconfirmed tick is too old. */
static void check_wait(MoTechConformance *r, Rig *a) {
    int rc = 1;
    for (uint32_t i = 0; i <= MOTECH_ROLLBACK_RESIM_USUAL_TICKS && rc == 1; i++) {
        rc = motech_rollback_advance(a->ring);
    }
    MOTECH_TOY_EXPECT(r, rc == 0);
    MoTechRollbackStats stats = {.table = MOTECH_TABLE_HEADER(MoTechRollbackStats)};
    MOTECH_TOY_EXPECT(r, motech_rollback_stats(a->ring, &stats) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, stats.waits > 0 && stats.repeated > 0);
}

/** The ROLLBACK tier: resimulation, refused stores and the wait. */
static void check_rollback_tier(MoTechConformance *r, Rig *a, Rig *b) {
    MoTechRollbackConfig ca = ring_config(a, MOTECH_SIM_TIER_ROLLBACK, 1, false);
    MoTechRollbackConfig cb = ring_config(b, MOTECH_SIM_TIER_ROLLBACK, 1, false);
    if (!rig_open(a, &ca, ACTIVE, ACTIVE) || !rig_open(b, &cb, ACTIVE, ACTIVE)) {
        MOTECH_TOY_EXPECT(r, false);
        return;
    }
    check_resimulation(r, a, b);
    check_store(r, a);
    check_wait(r, b);
}

/** Steps the client and the host once and returns the answer of the reconcile. */
static int predict_tick(MoTechConformance *r, Rig *host, Rig *client, uint64_t tick) {
    store_range(r, client, tick, 0, 1);
    MOTECH_TOY_EXPECT(r, motech_rollback_advance(client->ring) == 1);
    if (tick != LATE_TICK) {
        store_range(r, host, tick, 0, 1);
    }
    MOTECH_TOY_EXPECT(r, motech_rollback_advance(host->ring) == 1);
    uint8_t state[MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES] = {0};
    MOTECH_TOY_EXPECT(r, host->sim.participant_save(host->sim.self, 0, state) == MOTECH_OK);
    return motech_rollback_reconcile(client->ring, 0, tick, state,
                                     host->sim.participant_state_bytes);
}

/** True while a correction made in the step of LATE_TICK still fades after the step of `tick`. */
static bool still_fades(const Rig *rig, uint64_t tick) {
    MoTechTickRate rate = {rig->rate, MOTECH_NS_PER_SECOND};
    uint64_t blend_ns = (uint64_t)MOTECH_ROLLBACK_BLEND_USUAL_US * NS_PER_US;
    return tick >= LATE_TICK && motech_tick_rate_time_ns(rate, tick - LATE_TICK) < blend_ns;
}

/** A fresh correction refuses an alpha outside 0 to 1 and has faded further at alpha 1. */
static void check_alpha(MoTechConformance *r, const Rig *client) {
    static const float refused[] = {-0.5f, 1.5f, NAN, INFINITY, -INFINITY};
    MoTechCorrection fade = {0};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        MOTECH_TOY_EXPECT(r, motech_rollback_correction(client->ring, 0, refused[i], &fade) ==
                                 MOTECH_ERR_INVALID);
    }
    MOTECH_TOY_EXPECT(r, motech_rollback_correction(client->ring, 0, 1.0f, &fade) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, fade.weight > 0.0f && fade.weight < 1.0f);
}

/** A late command makes one correction, which starts whole and fades for the blend time. */
static void check_corrections(MoTechConformance *r, Rig *host, Rig *client) {
    uint64_t end = LATE_TICK;
    while (still_fades(client, end)) {
        end++;
    }
    end = end < PREDICT_TICKS ? PREDICT_TICKS : end + 1;
    float last = 1.0f;
    for (uint64_t tick = 0; tick < end; tick++) {
        int rc = predict_tick(r, host, client, tick);
        MOTECH_TOY_EXPECT(r, rc == (tick == LATE_TICK ? 1 : 0));
        bool fades = still_fades(client, tick);
        MoTechCorrection fade = {0};
        MOTECH_TOY_EXPECT(r, motech_rollback_correction(client->ring, 0, 0.0f, &fade) ==
                                 (fades ? MOTECH_OK : MOTECH_ERR_NOT_FOUND));
        if (tick == LATE_TICK) {
            MOTECH_TOY_EXPECT(r, fade.weight == 1.0f);
            check_alpha(r, client);
        } else if (fades) {
            MOTECH_TOY_EXPECT(r, fade.weight > 0.0f && fade.weight < last);
        }
        last = fades ? fade.weight : last;
    }
}

/** The refusals of a predicting ring and of a late command on its host. */
static void check_predict_refusals(MoTechConformance *r, Rig *host, Rig *client) {
    uint8_t state[MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES] = {0};
    uint32_t size = client->sim.participant_state_bytes;
    uint64_t last = motech_rollback_tick(client->ring) - 1;
    MOTECH_TOY_EXPECT(r, motech_rollback_reconcile(client->ring, 0, last, state, size - 1) ==
                             MOTECH_ERR_FORMAT);
    MOTECH_TOY_EXPECT(r, motech_rollback_reconcile(client->ring, 0, last + FAR_AHEAD, state,
                                                   size) == MOTECH_ERR_NOT_FOUND);
    MOTECH_TOY_EXPECT(r, motech_rollback_reconcile(client->ring, 0, 1, state, size) == 0);
    MoTechMoveCmd cmd;
    motech_toy_command(SEED, 0, LATE_TICK, &cmd);
    MOTECH_TOY_EXPECT(r,
                      motech_rollback_store(host->ring, 0, LATE_TICK, &cmd) == MOTECH_ERR_READONLY);
    uint64_t hash = 0;
    MOTECH_TOY_EXPECT(r, motech_rollback_hash(host->ring, last, &hash) == MOTECH_ERR_UNSUPPORTED);
}

/** The PREDICT tier of a host and a client. */
static void check_predict_tier(MoTechConformance *r, Rig *host, Rig *client) {
    MoTechRollbackConfig ch = ring_config(host, MOTECH_SIM_TIER_PREDICT, 1, false);
    MoTechRollbackConfig cc = ring_config(client, MOTECH_SIM_TIER_PREDICT, 0, false);
    if (!rig_open(host, &ch, 1, 0) || !rig_open(client, &cc, 1, 1)) {
        MOTECH_TOY_EXPECT(r, false);
        return;
    }
    check_corrections(r, host, client);
    check_predict_refusals(r, host, client);
}

/** A rewind within the cap uses the asked view and restores the present. */
static void probe_near(Probe *p) {
    MoTechToy *toy = &p->rig->toy;
    MoTechTickTime view = {.tick = p->now - REWIND_BACK};
    MoTechTickTime used = {0};
    int32_t present = toy->hit_x[1];
    MOTECH_TOY_EXPECT(p->report,
                      motech_rollback_rewind(p->rig->ring, 0, &view, &used) == MOTECH_OK);
    MOTECH_TOY_EXPECT(p->report, used.tick == view.tick && used.fraction == view.fraction);
    MOTECH_TOY_EXPECT(p->report, toy->hit_x[1] < present);
    MOTECH_TOY_EXPECT(p->report,
                      motech_rollback_rewind(p->rig->ring, 0, &view, &used) == MOTECH_ERR_EXISTS);
    MOTECH_TOY_EXPECT(p->report, motech_rollback_restore(p->rig->ring) == MOTECH_OK);
    MOTECH_TOY_EXPECT(p->report, toy->hit_x[1] == present);
    MOTECH_TOY_EXPECT(p->report, motech_rollback_restore(p->rig->ring) == MOTECH_ERR_INVALID);
}

/** The view that a rewind to tick 0 gets in the step of `now`: the cap, the ring or the start. */
static MoTechTickTime oldest_view(uint32_t rate, uint64_t now) {
    uint64_t present = now - 1;
    uint64_t age =
        (uint64_t)MOTECH_ROLLBACK_LAG_CAP_USUAL_US * rate * MOTECH_TICK_FRACTIONS / US_PER_SECOND;
    uint64_t ring = (uint64_t)MOTECH_ROLLBACK_LAG_USUAL_TICKS * MOTECH_TICK_FRACTIONS;
    age = age < ring ? age : ring;
    age = age < present * MOTECH_TICK_FRACTIONS ? age : present * MOTECH_TICK_FRACTIONS;
    uint64_t at = present * MOTECH_TICK_FRACTIONS - age;
    return (MoTechTickTime){.tick = at / MOTECH_TICK_FRACTIONS,
                            .fraction = (uint32_t)(at % MOTECH_TICK_FRACTIONS)};
}

/** A view too old is capped, and counted, and a view in the future is the present. */
static void probe_limits(Probe *p) {
    MoTechTickTime old = {0};
    MoTechTickTime used = {0};
    MoTechRollbackStats before = {.table = MOTECH_TABLE_HEADER(MoTechRollbackStats)};
    MoTechRollbackStats after = {.table = MOTECH_TABLE_HEADER(MoTechRollbackStats)};
    MOTECH_TOY_EXPECT(p->report, motech_rollback_stats(p->rig->ring, &before) == MOTECH_OK);
    MOTECH_TOY_EXPECT(p->report, motech_rollback_rewind(p->rig->ring, 0, &old, &used) == MOTECH_OK);
    MoTechTickTime want = oldest_view(p->rig->rate, p->now);
    MOTECH_TOY_EXPECT(p->report, used.tick == want.tick && used.fraction == want.fraction);
    MOTECH_TOY_EXPECT(p->report, motech_rollback_stats(p->rig->ring, &after) == MOTECH_OK);
    MOTECH_TOY_EXPECT(p->report, after.capped_rewinds == before.capped_rewinds + 1);
    MOTECH_TOY_EXPECT(p->report, motech_rollback_restore(p->rig->ring) == MOTECH_OK);
    MoTechTickTime ahead = {.tick = p->now + FUTURE};
    MOTECH_TOY_EXPECT(p->report,
                      motech_rollback_rewind(p->rig->ring, 0, &ahead, &used) == MOTECH_OK);
    MOTECH_TOY_EXPECT(p->report, used.tick == p->now - 1 && used.fraction == 0);
    MOTECH_TOY_EXPECT(p->report, motech_rollback_restore(p->rig->ring) == MOTECH_OK);
}

/** Runs the rewind checks inside the step of one tick. */
static int probe_rewind(void *user) {
    Probe *p = user;
    if (p->now == p->tick) {
        probe_near(p);
        probe_limits(p);
    }
    return MOTECH_OK;
}

/** Opens a rewind and never restores it. */
static int probe_leave_open(void *user) {
    Probe *p = user;
    MoTechTickTime view = {0};
    MoTechTickTime used = {0};
    if (p->now == p->tick) {
        MOTECH_TOY_EXPECT(p->report,
                          motech_rollback_rewind(p->rig->ring, 0, &view, &used) == MOTECH_OK);
    }
    return MOTECH_OK;
}

/** A ring without lag compensation refuses a rewind. */
static int probe_unsupported(void *user) {
    Probe *p = user;
    MoTechTickTime view = {0};
    MoTechTickTime used = {0};
    MOTECH_TOY_EXPECT(p->report, motech_rollback_rewind(p->rig->ring, 0, &view, &used) ==
                                     MOTECH_ERR_UNSUPPORTED);
    return MOTECH_OK;
}

/** Steps a host with a moving target and a still actor until the probe tick ran. */
static int run_target(Probe *p) {
    int rc = 1;
    for (p->now = 0; p->now <= p->tick && rc == 1; p->now++) {
        MoTechMoveCmd still = {.tick = (uint32_t)p->now};
        MoTechMoveCmd moving = {.tick = (uint32_t)p->now, .axes = {FULL_AXIS, 0, 0, 0}};
        MOTECH_TOY_EXPECT(p->report,
                          motech_rollback_store(p->rig->ring, 0, p->now, &still) == MOTECH_OK);
        MOTECH_TOY_EXPECT(p->report,
                          motech_rollback_store(p->rig->ring, 1, p->now, &moving) == MOTECH_OK);
        rc = motech_rollback_advance(p->rig->ring);
    }
    return rc;
}

/** One host case with a probe inside its step: the status of the last advance. */
static int rewind_case(Probe *p, bool lag, int (*probe)(void *user)) {
    rig_world(p->rig, p->rig->rate);
    MoTechRollbackConfig config = ring_config(p->rig, MOTECH_SIM_TIER_PREDICT, 1, lag);
    int rc = MOTECH_ERR_CONTRACT;
    if (rig_open(p->rig, &config, ACTIVE_COUNT - 1, 0)) {
        p->rig->toy.probe = probe;
        p->rig->toy.probe_user = p;
        rc = run_target(p);
        /* the run ended in the probed tick, so the probe ran and nothing failed before it */
        MOTECH_TOY_EXPECT(p->report, p->now == p->tick + 1);
    } else {
        MOTECH_TOY_EXPECT(p->report, false);
    }
    motech_rollback_destroy(p->rig->ring);
    p->rig->ring = nullptr;
    return rc;
}

/** Rewind with its cap, restore and the refusals of an open or unsupported rewind. */
static void check_rewind(MoTechConformance *r, Rig *rig) {
    Probe p = {.report = r, .rig = rig, .tick = REWIND_TICK};
    MOTECH_TOY_EXPECT(r, rewind_case(&p, true, probe_rewind) == 1);
    MOTECH_TOY_EXPECT(r, rewind_case(&p, true, probe_leave_open) == MOTECH_ERR_CONTRACT);
    p.tick = 0;
    MOTECH_TOY_EXPECT(r, rewind_case(&p, false, probe_unsupported) == 1);
}

/** A move step that draws from the authority stream ends a predicting ring. */
static void check_rogue_move(MoTechConformance *r, Rig *rig) {
    rig_world(rig, rig->rate);
    rig->toy.rogue_move = true;
    MoTechRollbackConfig config = ring_config(rig, MOTECH_SIM_TIER_PREDICT, 0, false);
    if (!rig_open(rig, &config, 1, 1)) {
        MOTECH_TOY_EXPECT(r, false);
        return;
    }
    store_range(r, rig, 0, 0, 1);
    MOTECH_TOY_EXPECT(r, motech_rollback_advance(rig->ring) == MOTECH_ERR_CONTRACT);
}

/** A ring refuses a wrong config and every call before its first reset. */
static void check_create(MoTechConformance *r, Rig *rig) {
    rig_world(rig, RATE_TICKS);
    MoTechRollbackConfig config = ring_config(rig, MOTECH_SIM_TIER_LOCKSTEP, 1, false);
    config.history_ticks = 1;
    MOTECH_TOY_EXPECT(r, motech_rollback_create(&config, &rig->ring) == MOTECH_ERR_INVALID);
    config = ring_config(rig, MOTECH_SIM_TIER_LOCKSTEP, 1, true);
    MOTECH_TOY_EXPECT(r, motech_rollback_create(&config, &rig->ring) == MOTECH_ERR_INVALID);
    config = ring_config(rig, MOTECH_SIM_TIER_LOCKSTEP, 1, false);
    MOTECH_TOY_EXPECT(r, motech_rollback_create(&config, &rig->ring) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_rollback_tick(rig->ring) == 0);
    MOTECH_TOY_EXPECT(r, motech_rollback_advance(rig->ring) == MOTECH_ERR_INVALID);
}

/** Destroys both rings and builds two fresh worlds at a rate. */
static void renew(Rig *a, Rig *b, uint32_t rate) {
    motech_rollback_destroy(a->ring);
    motech_rollback_destroy(b->ring);
    rig_world(a, rate);
    rig_world(b, rate);
}

/** Every tier, the rewind and the rogue move at one rate. */
static void check_rate(MoTechConformance *r, Rig *a, Rig *b, uint32_t rate) {
    renew(a, b, rate);
    check_lockstep(r, a, b);
    renew(a, b, rate);
    check_rollback_tier(r, a, b);
    renew(a, b, rate);
    check_predict_tier(r, a, b);
    renew(a, b, rate);
    check_rewind(r, a);
    check_rogue_move(r, b);
}

int motech_conformance_rollback(MoTechConformance *report) {
    static const uint32_t rates[] = {RATE_TICKS, RATE_SLOW, RATE_FAST};
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    Rig a = {0};
    Rig b = {0};
    check_create(report, &a);
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        check_rate(report, &a, &b, rates[i]);
    }
    renew(&a, &b, RATE_TICKS);
    return motech_toy_verdict(report);
}
