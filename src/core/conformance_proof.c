#include "motech/conformance_proof.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "conformance_toy.h"
#include "motech/text.h"

/** Sizes of the proof. */
enum { REASON_BYTES = 160, SEED_BYTES = 32, SHORT_TICKS = 32 };

/** How a pass runs its ticks. */
typedef enum PassKind { PASS_FIRST, PASS_STRAIGHT, PASS_ROLLBACK, PASS_JOINED } PassKind;

/** One pass of the proof. */
typedef struct Pass {
    const char *name;
    PassKind kind;
    bool many; /* on many threads */
} Pass;

/** A proof while it runs. */
typedef struct Proof {
    MoTechConformance *report;
    const MoTechConformanceProof *plan;
    MoTechProofResult *result;
    const Pass *pass;
    MoTechStateHash *want; /* the hash of each tick of the first pass */
    MoTechTickEntry *inputs;
    uint8_t *middle; /* the state of the first pass in the middle of the run */
    size_t middle_bytes;
    uint8_t *state; /* the state before a rollback */
    size_t room;
    bool failed;
} Proof;

/** Records what failed first and ends the proof. */
static void fail_proof(Proof *p, uint64_t tick, const char *part, const char *reason) {
    char text[REASON_BYTES];
    motech_text_message(text, sizeof(text), "determinism: pass %s, tick %" PRIu64 ", part %s: %s",
                        p->pass->name, tick, part, reason);
    p->failed = true;
    p->result->tick = tick;
    motech_text_message(p->result->pass, sizeof(p->result->pass), "%s", p->pass->name);
    motech_text_message(p->result->part, sizeof(p->result->part), "%s", part);
    motech_toy_expect(p->report, false, text, __LINE__);
}

/** Ends the proof when a call was refused. */
static bool passed(Proof *p, int status, uint64_t tick, const char *part) {
    if (status != MOTECH_OK) {
        fail_proof(p, tick, part, motech_status_name(status));
    }
    return status == MOTECH_OK;
}

/** Compares the state after a tick with that of the first pass. */
static void compare_tick(Proof *p, MoTechEngine *engine, uint64_t tick) {
    MoTechStateSet set;
    MoTechStateHash now;
    if (!passed(p, motech_engine_state(engine, &set), tick, "set") ||
        !passed(p, motech_state_hash(&set, &now), tick, "hash")) {
        return;
    }
    MoTechStateHash *want = &p->want[tick];
    if (p->pass->kind == PASS_FIRST) {
        *want = now;
        return;
    }
    if (memcmp(&now, want, sizeof(now)) != 0) {
        const uint32_t part = motech_state_diverged(&now, want);
        fail_proof(p, tick, part < set.count ? set.parts[part].name : "count",
                   "the state differs from the first pass");
    }
}

/** Runs one tick with its inputs. */
static bool run_tick(Proof *p, MoTechEngine *engine, uint64_t tick) {
    const size_t count = p->plan->inputs(p->plan->user, tick, p->inputs, MOTECH_TICK_ENTRIES_MAX);
    return passed(p, motech_engine_run_tick(engine, p->inputs, count), tick, "tick");
}

/** Runs the ticks from `from` up to `end` and compares each one. */
static void run_ticks(Proof *p, MoTechEngine *engine, uint64_t from, uint64_t end) {
    for (uint64_t tick = from; !p->failed && tick < end; tick++) {
        if (run_tick(p, engine, tick)) {
            compare_tick(p, engine, tick);
        }
    }
}

/** Saves the state of an engine that is about to run a tick. */
static bool save(Proof *p, MoTechEngine *engine, uint64_t tick, uint8_t *out, size_t *size) {
    MoTechStateSet set;
    return passed(p, motech_engine_state(engine, &set), tick, "set") &&
           passed(p, motech_state_save(&set, out, p->room, size), tick, "save");
}

/** Restores a saved state. */
static bool restore(Proof *p, MoTechEngine *engine, uint64_t tick, const uint8_t *in, size_t size) {
    MoTechStateSet set;
    return passed(p, motech_engine_state(engine, &set), tick, "set") &&
           passed(p, motech_state_restore(&set, in, size), tick, "restore");
}

/** Plays a wrong guess without inputs, goes back, plays the truth, goes back and plays it again. */
static void roll_back(Proof *p, MoTechEngine *engine, uint64_t from, uint64_t end) {
    size_t size = 0;
    if (!save(p, engine, from, p->state, &size)) {
        return;
    }
    for (uint64_t tick = from; !p->failed && tick < end; tick++) {
        (void)passed(p, motech_engine_run_tick(engine, nullptr, 0), tick, "guess");
    }
    for (int again = 0; !p->failed && again < 2; again++) {
        if (restore(p, engine, from, p->state, size)) {
            run_ticks(p, engine, from, end);
        }
    }
}

/** Plays the whole length of a pass on a booted engine. */
static void play(Proof *p, MoTechEngine *engine) {
    const uint64_t ticks = p->plan->ticks;
    const uint64_t middle = ticks / 2;
    if (p->pass->kind == PASS_JOINED) {
        if (restore(p, engine, middle, p->middle, p->middle_bytes)) {
            run_ticks(p, engine, middle, ticks);
        }
        return;
    }
    if (p->pass->kind != PASS_ROLLBACK) {
        run_ticks(p, engine, 0, middle);
        if (!p->failed && p->pass->kind == PASS_FIRST) {
            (void)save(p, engine, middle, p->middle, &p->middle_bytes);
        }
        run_ticks(p, engine, middle, ticks);
        return;
    }
    for (uint64_t tick = 0; !p->failed && tick < ticks; tick += p->plan->back) {
        roll_back(p, engine, tick, tick + p->plan->back);
    }
}

/** Pins the seed of a fresh engine and boots it. */
static int boot(const Proof *p, MoTechEngine *engine) {
    char seed[SEED_BYTES];
    int rc = motech_text_format(seed, sizeof(seed), "%" PRIu64, p->plan->seed);
    if (rc == MOTECH_OK) {
        rc = motech_cvar_set(motech_engine_cvars(engine), MOTECH_CVAR_G_RNGSEED, seed);
    }
    return rc == MOTECH_OK ? motech_engine_boot(engine) : rc;
}

/** Makes room for the saved states, once the parts of the game are known. */
static int make_room(Proof *p, MoTechEngine *engine) {
    if (p->room > 0) {
        return MOTECH_OK;
    }
    MoTechStateSet set;
    int rc = motech_engine_state(engine, &set);
    if (rc != MOTECH_OK) {
        return rc;
    }
    p->room = motech_state_bytes(&set);
    p->middle = malloc(p->room);
    p->state = malloc(p->room);
    return p->middle && p->state ? MOTECH_OK : MOTECH_ERR_NOMEM;
}

/** Runs one pass on an engine of its own. */
static void run_pass(Proof *p, const Pass *pass) {
    p->pass = pass;
    MoTechEngine *engine = nullptr;
    auto threads = pass->many ? p->plan->threads : 1;
    if (!passed(p, p->plan->open(p->plan->user, threads, &engine), 0, "open") ||
        !passed(p, engine ? MOTECH_OK : MOTECH_ERR_INVALID, 0, "open")) {
        return;
    }
    if (passed(p, boot(p, engine), 0, "boot") && passed(p, make_room(p, engine), 0, "set")) {
        play(p, engine);
    }
    p->plan->close(p->plan->user, engine);
    MOTECH_TOY_EXPECT(p->report, !p->failed);
}

/** True when a plan has a size prefix, callbacks and bounds that fit. */
static bool plan_ok(const MoTechConformanceProof *plan) {
    bool valid = plan != nullptr &&
                 motech_table_check(&plan->table, MOTECH_TABLE_BYTES_THROUGH(MoTechConformanceProof,
                                                                             user)) == MOTECH_OK;
    valid = valid && plan->open && plan->close;
    valid = valid && plan->inputs && plan->seed != 0;
    valid = valid && plan->back >= 1 && plan->ticks >= 2;
    return valid && plan->ticks % plan->back == 0 && plan->threads >= 2;
}

int motech_conformance_proof(MoTechConformance *report, const MoTechConformanceProof *plan,
                             MoTechProofResult *result) {
    static const Pass passes[] = {
        {"first run", PASS_FIRST, false},      {"second run", PASS_STRAIGHT, false},
        {"rollback", PASS_ROLLBACK, false},    {"state of another engine", PASS_JOINED, false},
        {"many threads", PASS_STRAIGHT, true}, {"many threads rollback", PASS_ROLLBACK, true}};
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    MoTechProofResult own;
    Proof p = {.report = report, .plan = plan, .result = result ? result : &own};
    *p.result = (MoTechProofResult){0};
    const bool planned = plan_ok(plan);
    MOTECH_TOY_EXPECT(report, planned);
    if (!planned) {
        return MOTECH_ERR_CONTRACT;
    }
    p.want = calloc(plan->ticks, sizeof(*p.want));
    p.inputs = calloc(MOTECH_TICK_ENTRIES_MAX, sizeof(*p.inputs));
    MOTECH_TOY_EXPECT(report, p.want != nullptr && p.inputs != nullptr);
    p.failed = !p.want || !p.inputs;
    for (size_t i = 0; !p.failed && i < sizeof(passes) / sizeof(passes[0]); i++) {
        run_pass(&p, &passes[i]);
    }
    if (!p.failed) {
        p.result->hash = p.want[plan->ticks - 1].total;
    }
    free(p.want);
    free(p.inputs);
    free(p.middle);
    free(p.state);
    return motech_toy_verdict(report);
}

/* ---- the short proof on a booted engine ---- */

/** The digest of the engine now. A refusal counts as a failure. */
static MoTechStateHash hash_now(MoTechConformance *r, MoTechEngine *engine) {
    MoTechStateSet set;
    MoTechStateHash now = {0};
    const bool known = motech_engine_state(engine, &set) == MOTECH_OK;
    MOTECH_TOY_EXPECT(r, known && motech_state_hash(&set, &now) == MOTECH_OK);
    return now;
}

/** Compares two digests and names the part that differs. */
static void expect_same(MoTechConformance *r, MoTechEngine *engine, const MoTechStateHash *want,
                        const char *what) {
    const MoTechStateHash now = hash_now(r, engine);
    const uint32_t part = motech_state_diverged(&now, want);
    MoTechStateSet set;
    if (now.total == want->total || motech_engine_state(engine, &set) != MOTECH_OK) {
        MOTECH_TOY_EXPECT(r, now.total == want->total);
        return;
    }
    char text[REASON_BYTES];
    motech_text_message(text, sizeof(text), "determinism: %s, tick %" PRIu64 ", part %s", what,
                        motech_engine_tick_count(engine),
                        part < set.count ? set.parts[part].name : "count");
    motech_toy_expect(r, false, text, __LINE__);
}

/** Restores a state of the short proof. */
static void bring_back(MoTechConformance *r, MoTechEngine *engine, const uint8_t *in, size_t size) {
    MoTechStateSet set;
    const bool known = motech_engine_state(engine, &set) == MOTECH_OK;
    MOTECH_TOY_EXPECT(r, known && motech_state_restore(&set, in, size) == MOTECH_OK);
}

/** Runs the short ticks twice from one state. */
static void check_reruns(MoTechConformance *r, MoTechEngine *engine, const uint8_t *in,
                         size_t size) {
    MoTechStateHash want[SHORT_TICKS];
    const MoTechStateHash start = hash_now(r, engine);
    for (uint32_t i = 0; i < SHORT_TICKS; i++) {
        MOTECH_TOY_EXPECT(r, motech_engine_run_tick(engine, nullptr, 0) == MOTECH_OK);
        want[i] = hash_now(r, engine);
    }
    bring_back(r, engine, in, size);
    expect_same(r, engine, &start, "a restore gives another state");
    for (uint32_t i = 0; i < SHORT_TICKS; i++) {
        MOTECH_TOY_EXPECT(r, motech_engine_run_tick(engine, nullptr, 0) == MOTECH_OK);
        expect_same(r, engine, &want[i], "a rerun gives another state");
    }
}

/** A render and a paused advance change nothing, and a step runs one tick. */
static void check_pause(MoTechConformance *r, MoTechEngine *engine) {
    const MoTechStateHash start = hash_now(r, engine);
    const uint64_t tick = motech_engine_tick_count(engine);
    const double step = motech_engine_fixed_dt(engine);
    motech_engine_set_paused(engine, true);
    const double alpha = motech_engine_alpha(engine);
    MOTECH_TOY_EXPECT(r, motech_engine_advance(engine, step * 2.0) == 0);
    MOTECH_TOY_EXPECT(r, motech_engine_tick_count(engine) == tick);
    MOTECH_TOY_EXPECT(r, motech_engine_alpha(engine) == alpha);
    expect_same(r, engine, &start, "a render changed the state");
    MOTECH_TOY_EXPECT(r, motech_engine_step(engine) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_engine_tick_count(engine) == tick + 1);
    MOTECH_TOY_EXPECT(r, motech_engine_paused(engine));
}

int motech_conformance_determinism(MoTechConformance *r, MoTechEngine *engine) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    MoTechStateSet set = {0};
    const bool known = engine != nullptr && motech_engine_state(engine, &set) == MOTECH_OK;
    MOTECH_TOY_EXPECT(r, known);
    if (!known) {
        return motech_toy_verdict(r);
    }
    const bool paused = motech_engine_paused(engine);
    const MoTechStateHash start = hash_now(r, engine);
    const size_t room = motech_state_bytes(&set);
    size_t size = 0;
    uint8_t *state = malloc(room);
    const bool saved = state != nullptr && motech_state_save(&set, state, room, &size) == MOTECH_OK;
    MOTECH_TOY_EXPECT(r, saved);
    if (saved) {
        check_reruns(r, engine, state, size);
        check_pause(r, engine);
        bring_back(r, engine, state, size);
        expect_same(r, engine, &start, "the check left another state");
        motech_engine_set_paused(engine, paused);
    }
    free(state);
    return motech_toy_verdict(r);
}
