#include "check.h"
#include "motech/engine.h"
#include "motech/rng.h"

#define RECORDED 60

typedef struct Game {
    MoTechRng gameplay;
    MoTechRng cosmetic;
    uint32_t drawn[RECORDED];
    int count;
    uint64_t seed;
    int reseeds;
} Game;

static int game_init(void *self, const MoTechHost *host) {
    (void)self;
    (void)host;
    return MOTECH_OK;
}
static void game_shutdown(void *self) {
    (void)self;
}
static void game_tick(void *self, double dt) {
    (void)dt;
    Game *g = (Game *)self;
    uint32_t draw = motech_rng_next_u32(&g->gameplay);
    if (g->count < RECORDED) {
        g->drawn[g->count++] = draw;
    }
}
/* Runs once per displayed frame, so it draws from the cosmetic stream only. */
static void game_render(void *self, double alpha) {
    (void)alpha;
    (void)motech_rng_next_u32(&((Game *)self)->cosmetic);
}
static void game_input(void *self, const MoTechInputEvent *event) {
    (void)self;
    (void)event;
}
static void game_reseed(void *self, uint64_t seed) {
    Game *g = (Game *)self;
    g->seed = seed;
    g->reseeds++;
    g->count = 0;
    motech_rng_seed(&g->gameplay, seed, MOTECH_RNG_STREAM_GAMEPLAY);
    motech_rng_seed(&g->cosmetic, seed, MOTECH_RNG_STREAM_COSMETIC);
}

static void quiet_log(void *user, int level, const char *message) {
    (void)user;
    (void)level;
    (void)message;
}

static uint64_t fixed_entropy(void *user) {
    return *(const uint64_t *)user;
}

static MoTechEngine *make(uint64_t *entropy) {
    MoTechEngineConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.log = quiet_log;
    if (entropy) {
        cfg.entropy = fixed_entropy;
        cfg.entropy_user = entropy;
    }
    return motech_engine_create(&cfg);
}

static MoTechGameModApi api_of(Game *game) {
    MoTechGameModApi api = {game,       game_init, game_shutdown, game_tick,  game_render,
                            game_input, nullptr,   nullptr,       game_reseed};
    return api;
}

static int register_game(MoTechEngine *e, const MoTechGameModApi *api) {
    MoTechPluginInfo info = {MOTECH_PLUGIN_GAMEMOD, MOTECH_ABI_VERSION, "game", api};
    return motech_engine_register_plugin(e, &info);
}

static void test_generator(void) {
    MoTechRng rng;
    motech_rng_seed(&rng, 0, MOTECH_RNG_STREAM_GAMEPLAY);
    CHECK_EQ(motech_rng_next_u32(&rng), 0xE220A839u);
    CHECK_EQ(motech_rng_next_u32(&rng), 0x6E789E6Au);
    motech_rng_seed(nullptr, 1, 0);
    motech_rng_restore(nullptr, 1);

    MoTechRng a, b;
    motech_rng_seed(&a, 99, MOTECH_RNG_STREAM_DEMO);
    motech_rng_seed(&b, 99, MOTECH_RNG_STREAM_DEMO);
    bool hit[6] = {false};
    for (int i = 0; i < 200; i++) {
        uint32_t x = 0;
        uint32_t y = 1;
        CHECK_EQ(motech_rng_range_u32(&a, 10, 16, &x), MOTECH_OK);
        CHECK_EQ(motech_rng_range_u32(&b, 10, 16, &y), MOTECH_OK);
        CHECK_EQ(x, y);
        CHECK(x >= 10 && x < 16);
        hit[x >= 10 && x < 16 ? x - 10 : 0] = true;
        float unit = motech_rng_unit_f32(&a);
        CHECK(unit >= 0.0f && unit < 1.0f);
        CHECK(unit == motech_rng_unit_f32(&b));
    }
    for (int i = 0; i < 6; i++) {
        CHECK(hit[i]);
    }

    uint64_t saved = motech_rng_snapshot(&a);
    uint32_t next = motech_rng_next_u32(&a);
    motech_rng_restore(&a, saved);
    CHECK_EQ(motech_rng_next_u32(&a), next);

    uint32_t out = 5;
    saved = motech_rng_snapshot(&a);
    CHECK_EQ(motech_rng_range_u32(&a, 3, 3, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_range_u32(&a, 4, 3, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_range_u32(nullptr, 0, 6, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_range_u32(&a, 0, 6, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(out, 5u);
    CHECK_EQ(motech_rng_snapshot(&a), saved);
}

static void test_parse_seed(void) {
    uint64_t seed = 7;
    CHECK_EQ(motech_rng_parse_seed("0", &seed), MOTECH_OK);
    CHECK_EQ(seed, 0u);
    CHECK_EQ(motech_rng_parse_seed("18446744073709551615", &seed), MOTECH_OK);
    CHECK_EQ(seed, UINT64_MAX);
    static const char *const bad[] = {"",   "-1",  "+1",   " 1",
                                      "1 ", "1.5", "0x10", "18446744073709551616"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_rng_parse_seed(bad[i], &seed), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_rng_parse_seed(nullptr, &seed), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_parse_seed("1", nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(seed, UINT64_MAX);
}

static void test_engine_seed(void) {
    uint64_t entropy = 777;
    MoTechEngine *e = make(&entropy);
    Game game;
    memset(&game, 0, sizeof(game));
    MoTechGameModApi api = api_of(&game);
    CHECK_EQ(register_game(e, &api), MOTECH_OK);
    MoTechCvarRegistry *cvars = motech_engine_cvars(e);
    MoTechConsole *con = motech_engine_console(e);

    /* a seed set before boot reaches the game at boot, once */
    CHECK_EQ(motech_engine_rng_seed(e), 777u);
    CHECK_EQ(motech_engine_reset_rng(e), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, "41"), MOTECH_OK);
    CHECK_EQ(game.reseeds, 0);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_EQ(game.reseeds, 1);
    CHECK_EQ(game.seed, 41u);

    /* a scenario start replays the same gameplay and cosmetic sequences */
    uint32_t gameplay_draw = motech_rng_next_u32(&game.gameplay);
    uint32_t cosmetic_draw = motech_rng_next_u32(&game.cosmetic);
    CHECK(gameplay_draw != cosmetic_draw);
    CHECK_EQ(motech_console_exec(con, "rng_reset"), MOTECH_OK);
    CHECK_EQ(game.reseeds, 2);
    CHECK_EQ(motech_rng_next_u32(&game.gameplay), gameplay_draw);
    CHECK_EQ(motech_rng_next_u32(&game.cosmetic), cosmetic_draw);

    /* a live change applies at once, a refused one changes nothing, 0 returns to entropy */
    CHECK_EQ(motech_console_exec(con, "set g_rngSeed 42"), MOTECH_OK);
    CHECK_EQ(game.reseeds, 3);
    CHECK_EQ(game.seed, 42u);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, "-3"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_rng_seed(e), 42u);
    CHECK_EQ(game.reseeds, 3);
    CHECK_EQ(motech_console_exec(con, "set g_rngSeed 0"), MOTECH_OK);
    CHECK_EQ(game.seed, 777u);
    motech_engine_destroy(e);

    /* without the optional hook the game boots and a reset says so */
    e = make(&entropy);
    api.reseed = nullptr;
    CHECK_EQ(register_game(e, &api), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    CHECK_EQ(motech_engine_reset_rng(e), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(motech_engine_reset_rng(nullptr), MOTECH_ERR_INVALID);
    motech_engine_destroy(e);
}

/* The system source gives each engine its own seed, and a zero draw is never used as a seed. */
static void test_boot_entropy(void) {
    MoTechEngine *first = make(nullptr);
    MoTechEngine *second = make(nullptr);
    CHECK(motech_engine_rng_seed(first) != 0);
    CHECK(motech_engine_rng_seed(first) != motech_engine_rng_seed(second));
    motech_engine_destroy(first);
    motech_engine_destroy(second);

    uint64_t zero = 0;
    MoTechEngine *e = make(&zero);
    CHECK_EQ(motech_engine_rng_seed(e), 1u);
    motech_engine_destroy(e);
}

/* Displays frames at `display_hz` until the game recorded its gameplay draws. */
static void play(double display_hz, Game *game) {
    MoTechEngine *e = make(nullptr);
    memset(game, 0, sizeof(*game));
    MoTechGameModApi api = api_of(game);
    CHECK_EQ(register_game(e, &api), MOTECH_OK);
    CHECK_EQ(motech_cvar_set(motech_engine_cvars(e), MOTECH_CVAR_G_RNGSEED, "5"), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_OK);
    for (int frame = 0; frame < 2000 && game->count < RECORDED; frame++) {
        CHECK(motech_engine_advance(e, 1.0 / display_hz) >= 0);
    }
    CHECK_EQ(game->count, RECORDED);
    motech_engine_destroy(e);
}

static void test_display_rate(void) {
    Game reference;
    Game other;
    play(60.0, &reference);
    static const double rates[] = {37.0, 984.0};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        play(rates[i], &other);
        CHECK_EQ(memcmp(reference.drawn, other.drawn, sizeof(reference.drawn)), 0);
    }
}

int main(void) {
    test_begin();
    test_generator();
    test_parse_seed();
    test_engine_seed();
    test_boot_entropy();
    test_display_rate();
    return test_finish();
}
