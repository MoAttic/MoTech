#include "check.h"
#include "core/conformance_toy.h"

/* A local human, a remote peer, a bot and a recorded demo give the same match, and the check
 * catches a bot or a simulation that breaks the rule. */

enum { SEED = 0xD340, TICKS = 24, SILENT_TICKS = 5, FULL_AXIS = 32767 };

/* Ids 0, 3 and 9, so the remote pass needs two peers and leaves gaps between the ids. */
static constexpr uint64_t SPARSE = 0x209;

static MoTechToy g_toy;
static uint32_t g_steps;

static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

static uint64_t toy_hash(const MoTechSimOps *ops) {
    MoTechStateHash hash = {0};
    CHECK_EQ(motech_state_hash(&ops->state, &hash), MOTECH_OK);
    return hash.total;
}

static MoTechController bot_of(int (*fill)(void *, MoTechParticipantId, uint64_t,
                                           MoTechMoveCmd *)) {
    return (MoTechController){.table = MOTECH_TABLE_HEADER(MoTechController),
                              .self = &g_toy,
                              .kind = MOTECH_CONTROLLER_BOT_AI,
                              .fill = fill};
}

static int16_t toward(int32_t from, int32_t to) {
    if (from == to) {
        return 0;
    }
    return (int16_t)(from < to ? FULL_AXIS : -FULL_AXIS);
}

/* A bot that reads the world, runs to participant 0 and has no command on some ticks. */
static int chase_fill(void *self, MoTechParticipantId id, uint64_t tick, MoTechMoveCmd *out) {
    const MoTechToy *toy = self;
    if (tick % SILENT_TICKS == 1) {
        return MOTECH_ERR_NOT_FOUND;
    }
    motech_toy_command(SEED, id, tick, out);
    out->axes[0] = toward(toy->players[id].x, toy->players[0].x);
    out->axes[1] = toward(toy->players[id].y, toy->players[0].y);
    return MOTECH_OK;
}

/* A bot that moves its actor past the command. */
static int cheat_fill(void *self, MoTechParticipantId id, uint64_t tick, MoTechMoveCmd *out) {
    MoTechToy *toy = self;
    toy->players[id].x++;
    motech_toy_command(SEED, id, tick, out);
    return MOTECH_OK;
}

/* A simulation that treats every match after that of the bot in another way. */
static int partial_step(void *self, const MoTechSimInput *input) {
    MoTechToy *toy = self;
    MoTechSimOps fair = motech_toy_sim_ops(toy);
    toy->players[0].score += g_steps++ < TICKS ? 0u : 1u;
    return fair.step_world(self, input);
}

static int run(MoTechConformance *report, const MoTechSimOps *ops, const MoTechController *bot,
               uint64_t participants) {
    MoTechConformanceControllers match = {
        .ops = ops, .bot = bot, .participants = participants, .ticks = TICKS};
    motech_toy_reset(&g_toy, SEED);
    uint64_t before = toy_hash(ops);
    int rc = motech_conformance_controllers(report, &match);
    CHECK_EQ(toy_hash(ops), before);
    return rc;
}

static void test_every_controller_agrees(void) {
    MoTechSimOps ops = motech_toy_sim_ops(&g_toy);
    MoTechController scripted = motech_toy_controller(&g_toy);
    MoTechController chaser = bot_of(chase_fill);
    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    CHECK_EQ(run(&report, &ops, &scripted, 0xF), MOTECH_OK);
    CHECK_EQ(run(&report, &ops, &chaser, SPARSE), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 0u);
}

static void test_broken_titles_fail(void) {
    MoTechSimOps ops = motech_toy_sim_ops(&g_toy);
    MoTechController cheat = bot_of(cheat_fill);
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(run(&report, &ops, &cheat, 0xF), MOTECH_ERR_CONTRACT);
    CHECK(strstr(report.first_failure, "local human: tick 0") != nullptr);
    CHECK(strstr(report.first_failure, "in toy") != nullptr);

    MoTechController scripted = motech_toy_controller(&g_toy);
    ops.step_world = partial_step;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(run(&report, &ops, &scripted, 0xF), MOTECH_ERR_CONTRACT);
    CHECK(strstr(report.first_failure, "local human: tick 0") != nullptr);
}

static void test_refusals(void) {
    MoTechSimOps ops = motech_toy_sim_ops(&g_toy);
    MoTechController bot = motech_toy_controller(&g_toy);
    MoTechConformanceControllers good = {
        .ops = &ops, .bot = &bot, .participants = 1, .ticks = TICKS};
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_controllers(nullptr, &good), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_controllers(&report, nullptr), MOTECH_ERR_CONTRACT);
    MoTechConformanceControllers bad = good;
    bad.participants = 0;
    CHECK_EQ(motech_conformance_controllers(&report, &bad), MOTECH_ERR_CONTRACT);
    bad = good;
    bad.ticks = 0;
    CHECK_EQ(motech_conformance_controllers(&report, &bad), MOTECH_ERR_CONTRACT);
    MoTechController human = bot;
    human.kind = MOTECH_CONTROLLER_LOCAL_HUMAN;
    bad = good;
    bad.bot = &human;
    CHECK_EQ(motech_conformance_controllers(&report, &bad), MOTECH_ERR_CONTRACT);
    CHECK_EQ(report.failed, 4u);
}

int main(void) {
    test_begin();
    test_every_controller_agrees();
    test_broken_titles_fail();
    test_refusals();
    return test_finish();
}
