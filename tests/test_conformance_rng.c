#include <float.h>

#include "check.h"
#include "motech/conformance.h"
#include "motech/shared_random.h"
#include "stateless.h"
#include "test_cvars.h"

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

/** An engine at `hz` ticks per second, booted with `game` and the seed cvar set to `pinned`. The
 * engine borrows the table, so one engine lives at a time. */
static MoTechEngine *boot_game(Game *game, const char *pinned, uint32_t hz) {
    memset(game, 0, sizeof(*game));
    static MoTechGameModApi api;
    api = (MoTechGameModApi){.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                             .self = game,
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
                                       .tick_rate = {hz, MOTECH_NS_PER_SECOND},
                                       .log = quiet_log};
    MoTechEngine *engine = motech_engine_create(&config);
    CHECK(engine != nullptr);
    CHECK_EQ(motech_engine_register_plugin(engine, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(engine), MOTECH_OK);
    MoTechCvarRegistry *cvars = motech_engine_cvars(engine);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, pinned), MOTECH_OK);
    settle(engine);
    return engine;
}

/** Runs the check on a booted game and returns the count of passed checks. */
static uint32_t check_booted(const char *pinned, uint32_t hz) {
    Game game;
    MoTechEngine *engine = boot_game(&game, pinned, hz);
    MoTechCvarRegistry *cvars = motech_engine_cvars(engine);
    const uint64_t original = motech_engine_rng_seed(engine);
    const int reseeds = game.reseeds;

    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    CHECK_EQ(motech_conformance_rng(&report, engine), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK_EQ(report.skipped, 0u);
    CHECK(report.passed > 0);
    CHECK_STR(test_cvar(cvars, MOTECH_CVAR_G_RNGSEED)->string, pinned);
    CHECK(game.reseeds > reseeds);
    CHECK_EQ(game.seed, original);
    motech_engine_destroy(engine);
    return report.passed;
}

/** The canonical bytes of the shared record after `ticks` ticks of a game at `hz`. */
static void record_after(const char *pinned, uint32_t hz, int ticks,
                         uint8_t out[MOTECH_SHARED_RANDOM_BYTES]) {
    Game game;
    MoTechEngine *engine = boot_game(&game, pinned, hz);
    for (int i = 0; i < ticks; i++) {
        CHECK_EQ(motech_engine_run_tick(engine, nullptr, 0), MOTECH_OK);
    }
    (void)motech_rng_next_u32(motech_shared_random_authority(&game.shared));
    CHECK_EQ(motech_shared_random_write(&game.shared, out), MOTECH_OK);
    motech_engine_destroy(engine);
}

/** The record depends on the seed and the count of ticks, never on the tick rate. */
static void test_equal_records(void) {
    uint8_t first[MOTECH_SHARED_RANDOM_BYTES];
    uint8_t other[MOTECH_SHARED_RANDOM_BYTES];
    record_after("18446744073709551615", 1, 37, first);
    static const uint32_t rates[] = {1, 37, 984};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        record_after("18446744073709551615", rates[i], 37, other);
        CHECK(memcmp(first, other, sizeof(first)) == 0);
    }
    record_after("18446744073709551614", 1, 37, other);
    CHECK(memcmp(first, other, sizeof(first)) != 0);
    record_after("18446744073709551615", 1, 38, other);
    CHECK(memcmp(first, other, sizeof(first)) != 0);
}

/** A range as narrow as one subnormal step draws inside it, and a bad bound draws nothing. */
static void test_extreme_bounds(void) {
    MoTechRng first;
    motech_rng_seed(&first, UINT64_MAX, 0);
    MoTechRng again = first;
    for (int i = 0; i < 64; i++) {
        float low = 1.0f;
        float high = 1.0f;
        CHECK_EQ(motech_rng_range_f32(&first, 0.0f, 0x1p-149f, &low), MOTECH_OK);
        CHECK_EQ(motech_rng_range_f32(&again, 0.0f, 0x1p-149f, &high), MOTECH_OK);
        CHECK(low == 0.0f && high == 0.0f);
        CHECK_EQ(motech_rng_triangular_f32(&first, -FLT_MAX / 2, FLT_MAX / 2, &low), MOTECH_OK);
        CHECK_EQ(motech_rng_triangular_f32(&again, -FLT_MAX / 2, FLT_MAX / 2, &high), MOTECH_OK);
        CHECK(isfinite(low) && low == high);
    }
    const uint64_t state = first.state;
    float out = 1.0f;
    CHECK_EQ(motech_rng_range_f32(&first, -0.0f, 0.0f, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_range_f32(&first, -INFINITY, INFINITY, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_triangular_f32(&first, NAN, NAN, &out), MOTECH_ERR_INVALID);
    CHECK(out == 1.0f && first.state == state);
}

int main(void) {
    test_begin();
    const uint32_t passed = check_booted("0", 60);
    CHECK_EQ(check_booted("7", 1), passed);
    CHECK_EQ(check_booted("18446744073709551615", 37), passed);
    CHECK_EQ(check_booted("1", 984), passed);
    test_equal_records();
    test_extreme_bounds();

    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_shared_random(&report), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    const uint32_t once = report.passed;
    CHECK_EQ(motech_conformance_shared_random(&report), MOTECH_OK);
    CHECK_EQ(report.passed, once * 2u);
    CHECK_EQ(motech_conformance_rng(&report, nullptr), MOTECH_ERR_CONTRACT);
    CHECK_EQ(report.failed, 1u);
    CHECK_EQ(motech_conformance_rng(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_conformance_shared_random(nullptr), MOTECH_ERR_INVALID);
    return test_finish();
}
