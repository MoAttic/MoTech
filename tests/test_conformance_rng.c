#include "check.h"
#include "motech/conformance.h"
#include "motech/shared_random.h"
#include "stateless.h"

/** The state of the small GameMod: its shared record and the reseed calls it saw. */
typedef struct Game {
    MoTechSharedRandom shared;
    int reseeds;
    uint64_t seed;
} Game;

static int game_init(void *self, const MoTechHost *host) {
    (void)self;
    (void)host;
    return MOTECH_OK;
}

static void game_shutdown(void *self) {
    (void)self;
}

static void game_tick(void *self, double fixed_dt) {
    (void)fixed_dt;
    motech_shared_random_advance(&((Game *)self)->shared);
}

static void game_render(void *self, double alpha) {
    (void)self;
    (void)alpha;
}

static void game_input(void *self, const MoTechInputEvent *event) {
    (void)self;
    (void)event;
}

static void game_reseed(void *self, uint64_t seed) {
    Game *game = (Game *)self;
    game->reseeds++;
    game->seed = seed;
    motech_shared_random_start(&game->shared, seed);
}

static void quiet_log(void *user, int level, const char *message) {
    (void)user;
    (void)level;
    (void)message;
}

static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

/** Runs the check on a booted game whose seed cvar holds `pinned`. */
static void check_booted(const char *pinned) {
    Game game;
    memset(&game, 0, sizeof(game));
    const MoTechGameModApi api = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                                  .self = &game,
                                  .init = game_init,
                                  .shutdown = game_shutdown,
                                  .tick = game_tick,
                                  .render = game_render,
                                  .on_input = game_input,
                                  .reseed = game_reseed,
                                  .state = no_state,
                                  .on_event = no_event};
    const MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                                   .kind = MOTECH_PLUGIN_GAMEMOD,
                                   .api_size = (uint32_t)sizeof(api),
                                   .name = "game",
                                   .api = &api};
    const MoTechEngineConfig config = {.table = MOTECH_TABLE_HEADER(MoTechEngineConfig),
                                       .log = quiet_log};
    MoTechEngine *engine = motech_engine_create(&config);
    CHECK(engine != nullptr);
    CHECK_EQ(motech_engine_register_plugin(engine, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(engine), MOTECH_OK);
    MoTechCvarRegistry *cvars = motech_engine_cvars(engine);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, pinned), MOTECH_OK);
    settle(engine);
    const uint64_t original = motech_engine_rng_seed(engine);
    const int reseeds = game.reseeds;

    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    CHECK_EQ(motech_conformance_rng(&report, engine), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK_EQ(report.skipped, 0u);
    CHECK(report.passed > 0);
    CHECK_STR(motech_cvar_find(cvars, MOTECH_CVAR_G_RNGSEED)->string, pinned);
    CHECK(game.reseeds > reseeds);
    CHECK_EQ(game.seed, original);
    motech_engine_destroy(engine);
}

int main(void) {
    test_begin();
    check_booted("0");
    check_booted("7");

    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_shared_random(&report), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK_EQ(motech_conformance_rng(&report, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(report.failed, 1u);
    CHECK_EQ(motech_conformance_rng(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_shared_random(nullptr), MOTECH_ERR_INVALID);
    return test_finish();
}
