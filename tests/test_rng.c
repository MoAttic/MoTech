#include <float.h>

#include "check.h"
#include "motech/engine.h"
#include "motech/rng.h"
#include "motech/shared_random.h"
#include "stateless.h"

#define RECORDED 60
#define COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

/* The seed of the "fresh" generator of the vectors in motech/rng.h. */
constexpr uint64_t FRESH_SEED = 0x1234567890ABCDEFu;

typedef struct Game {
    MoTechSharedRandom shared;
    MoTechRng local;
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
    motech_shared_random_advance(&g->shared);
    uint32_t draw = motech_rng_next_u32(motech_shared_random_authority(&g->shared));
    if (g->count < RECORDED) {
        g->drawn[g->count++] = draw;
    }
}
/* Runs once per displayed frame, so it draws from the Local generator only. */
static void game_render(void *self, double alpha) {
    (void)alpha;
    (void)motech_rng_next_u32(&((Game *)self)->local);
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
    motech_shared_random_start(&g->shared, seed);
    motech_rng_seed(&g->local, seed, motech_rng_key("menu"));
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
    cfg.table = (MoTechTableHeader)MOTECH_TABLE_HEADER(MoTechEngineConfig);
    cfg.log = quiet_log;
    if (entropy) {
        cfg.entropy = fixed_entropy;
        cfg.entropy_user = entropy;
    }
    return motech_engine_create(&cfg);
}

static MoTechGameModApi api_of(Game *game) {
    MoTechGameModApi api = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                            .self = game,
                            .init = game_init,
                            .shutdown = game_shutdown,
                            .tick = game_tick,
                            .render = game_render,
                            .on_input = game_input,
                            .reseed = game_reseed,
                            .state = no_state,
                            .on_event = no_event};
    return api;
}

static int register_game(MoTechEngine *e, const MoTechGameModApi *api) {
    MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                             .kind = MOTECH_PLUGIN_GAMEMOD,
                             .api_size = sizeof(*api),
                             .name = "game",
                             .api = api};
    return motech_engine_register_plugin(e, &info);
}

static uint32_t bits_of(float value) {
    uint32_t bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static float float_of(uint32_t bits) {
    float value = 0.0f;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static MoTechRng fresh(void) {
    MoTechRng rng;
    motech_rng_seed(&rng, FRESH_SEED, 0);
    return rng;
}

/* A fresh generator that moved `draws` steps has this state. */
static uint64_t state_after(int draws) {
    MoTechRng rng = fresh();
    for (int i = 0; i < draws; i++) {
        (void)motech_rng_next_u32(&rng);
    }
    return rng.state;
}

static void test_key(void) {
    CHECK_EQ(motech_rng_key(""), 0xCBF29CE484222325u);
    CHECK_EQ(motech_rng_key("a"), 0xAF63DC4C8601EC8Cu);
    CHECK_EQ(motech_rng_key("foobar"), 0x85944171F73967E8u);
    CHECK_EQ(motech_rng_key("menu"), 0x42FF01A2E311EE9Au);
}

static void test_seed_vectors(void) {
    static const struct {
        uint64_t seed;
        uint64_t key;
        uint64_t state;
        uint32_t draws[4];
    } vectors[] = {
        {0, 0, 0, {0xE220A839u, 0x6E789E6Au, 0x06C45D18u, 0xF88BB8A8u}},
        {FRESH_SEED, 0, 0x9C4DA3D43E3C6037u, {0x19220DB7u, 0x1DAE857Bu, 0x40EE5A5Eu, 0x2E0BE2A9u}},
        {FRESH_SEED, 1, 0x00D01BEA48593C82u, {0xADE2B484u, 0x00C69EB3u, 0xAC5D5F6Eu, 0xBFE11F58u}},
        {FRESH_SEED,
         0x42FF01A2E311EE9Au, /* the key of "menu" */
         0xAB8C96AD7B0B6B49u,
         {0x947B4083u, 0x2A17261Eu, 0x0900FE2Bu, 0xE7D3577Cu}},
        {UINT64_MAX,
         UINT64_MAX,
         0x9D94E4DFFE69BA13u,
         {0x717E1E7Bu, 0x2E94C32Au, 0x730F2278u, 0xAA129608u}},
    };
    for (size_t i = 0; i < COUNT_OF(vectors); i++) {
        MoTechRng rng;
        motech_rng_seed(&rng, vectors[i].seed, vectors[i].key);
        CHECK_EQ(rng.state, vectors[i].state);
        for (size_t d = 0; d < COUNT_OF(vectors[i].draws); d++) {
            CHECK_EQ(motech_rng_next_u32(&rng), vectors[i].draws[d]);
        }
    }
}

static void test_range_u32(void) {
    static const uint32_t small[] = {10, 10, 11, 11, 11, 14, 14, 12, 15, 14, 12, 13};
    MoTechRng rng = fresh();
    for (size_t i = 0; i < COUNT_OF(small); i++) {
        uint32_t out = 0;
        CHECK_EQ(motech_rng_range_u32(&rng, 10, 16, &out), MOTECH_OK);
        CHECK_EQ(out, small[i]);
    }
    CHECK_EQ(rng.state, state_after(12));
    CHECK_EQ(rng.state, 0x06E7588635BA3133u);

    static const uint32_t wide[] = {0x0C9106DBu, 0x0ED742BDu, 0x1705F154u,
                                    0x5770D9BAu, 0x697188DCu, 0x3E030684u};
    rng = fresh();
    for (size_t i = 0; i < COUNT_OF(wide); i++) {
        uint32_t out = 0;
        CHECK_EQ(motech_rng_range_u32(&rng, 0, 0x80000001u, &out), MOTECH_OK);
        CHECK_EQ(out, wide[i]);
    }
    CHECK_EQ(rng.state, state_after(8));
    CHECK_EQ(rng.state, 0x8E0971A0389040DFu);

    uint32_t out = 5;
    uint64_t saved = rng.state;
    CHECK_EQ(motech_rng_range_u32(&rng, 3, 3, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_range_u32(&rng, 4, 3, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_range_u32(nullptr, 0, 6, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_range_u32(&rng, 0, 6, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(out, 5u);
    CHECK_EQ(rng.state, saved);
}

static void test_chance(void) {
    static const bool expected[16] = {true, true, false, true};
    MoTechRng rng = fresh();
    for (size_t i = 0; i < COUNT_OF(expected); i++) {
        bool out = !expected[i];
        CHECK_EQ(motech_rng_chance(&rng, 21, 100, &out), MOTECH_OK);
        CHECK_EQ(out, expected[i]);
    }
    CHECK_EQ(rng.state, state_after(16));
    CHECK_EQ(rng.state, 0x7FC53F6C32E42187u);

    bool out = true;
    rng = fresh();
    CHECK_EQ(motech_rng_chance(&rng, 0, 5, &out), MOTECH_OK);
    CHECK(!out);
    CHECK_EQ(rng.state, 0x3A851D8DBD86DC4Cu);
    rng = fresh();
    CHECK_EQ(motech_rng_chance(&rng, 5, 5, &out), MOTECH_OK);
    CHECK(out);
    CHECK_EQ(rng.state, 0x3A851D8DBD86DC4Cu);

    uint64_t saved = rng.state;
    CHECK_EQ(motech_rng_chance(&rng, 0, 0, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_chance(&rng, 6, 5, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_chance(nullptr, 1, 5, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_chance(&rng, 1, 5, nullptr), MOTECH_ERR_INVALID);
    CHECK(out);
    CHECK_EQ(rng.state, saved);
}

static void test_unit_and_centered(void) {
    static const uint32_t unit[] = {0x3DC91068u, 0x3DED7428u, 0x3E81DCB4u,
                                    0x3E382F88u, 0x3E9B5FA4u, 0x3F2EE1B3u};
    static const uint32_t centered[] = {0xBF4DBBE6u, 0xBF44A2F6u, 0xBEFC4698u,
                                        0xBF23E83Cu, 0xBEC940B8u, 0x3EBB86CCu};
    MoTechRng a = fresh();
    MoTechRng b = fresh();
    for (size_t i = 0; i < COUNT_OF(unit); i++) {
        CHECK_EQ(bits_of(motech_rng_unit_f32(&a)), unit[i]);
        CHECK_EQ(bits_of(motech_rng_centered_f32(&b)), centered[i]);
    }
    CHECK_EQ(a.state, state_after(6));
    CHECK_EQ(b.state, state_after(6));
}

typedef int (*FloatDraw)(MoTechRng *rng, float min, float end, float *out);

/* Draws six floats from a fresh generator and checks their bits and the draws they took. */
static MoTechRng check_floats(FloatDraw draw, float min, float end, const uint32_t expected[6],
                              int draws) {
    MoTechRng rng = fresh();
    for (int i = 0; i < 6; i++) {
        float out = 0.0f;
        CHECK_EQ(draw(&rng, min, end, &out), MOTECH_OK);
        CHECK_EQ(bits_of(out), expected[i]);
    }
    CHECK_EQ(rng.state, state_after(draws));
    return rng;
}

static void test_range_f32(void) {
    static const uint32_t plain[] = {0xBFC57A00u, 0xBFAF4D38u, 0xBCDD8280u,
                                     0xBF3F0C24u, 0x3EEAE480u, 0x40852312u};
    (void)check_floats(motech_rng_range_f32, -2.5f, 7.25f, plain, 6);

    static const uint32_t unfused[] = {0xBD78BFADu, 0xBD5BA313u, 0x3ABEAE80u,
                                       0xBCE5CE4Cu, 0x3CAF30E8u, 0x3E316920u};
    MoTechRng rng = check_floats(motech_rng_range_f32, -0.1f, 0.3f, unfused, 6);
    CHECK_EQ(rng.state, 0x519A7E2D39FB48B5u);

    static const uint32_t narrow[] = {0x3F800000u, 0x3F800000u, 0x3F800000u,
                                      0x3F800000u, 0x3F800000u, 0x3F800000u};
    rng =
        check_floats(motech_rng_range_f32, float_of(0x3F800000u), float_of(0x3F800001u), narrow, 8);
    CHECK_EQ(rng.state, 0x8E0971A0389040DFu);
}

static void test_triangular_f32(void) {
    static const uint32_t plain[] = {0xBFBA639Cu, 0xBEC5F838u, 0x4013D15Au,
                                     0x40782C1Cu, 0x40C1F542u, 0x401CC290u};
    (void)check_floats(motech_rng_triangular_f32, -2.5f, 7.25f, plain, 12);

    static const uint32_t narrow[] = {0xBD6A3160u, 0xBC59E364u, 0x3DC74F3Du,
                                      0x3E25874Bu, 0x3E80A0FEu, 0x3DD30C90u};
    MoTechRng rng = check_floats(motech_rng_triangular_f32, -0.1f, 0.3f, narrow, 12);
    CHECK_EQ(rng.state, 0x06E7588635BA3133u);
}

static void test_float_refusals(void) {
    const struct {
        float min;
        float end;
    } bad[] = {{1.0f, 1.0f},     {2.0f, 1.0f},      {NAN, 1.0f},        {0.0f, NAN},
               {0.0f, INFINITY}, {-INFINITY, 0.0f}, {-FLT_MAX, FLT_MAX}};
    static const FloatDraw draws[] = {motech_rng_range_f32, motech_rng_triangular_f32};
    MoTechRng rng = fresh();
    uint64_t saved = rng.state;
    float out = 9.0f;
    for (size_t d = 0; d < COUNT_OF(draws); d++) {
        for (size_t i = 0; i < COUNT_OF(bad); i++) {
            CHECK_EQ(draws[d](&rng, bad[i].min, bad[i].end, &out), MOTECH_ERR_INVALID);
        }
        CHECK_EQ(draws[d](nullptr, 0.0f, 1.0f, &out), MOTECH_ERR_INVALID);
        CHECK_EQ(draws[d](&rng, 0.0f, 1.0f, nullptr), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(bits_of(out), bits_of(9.0f));
    CHECK_EQ(rng.state, saved);
}

static void test_weighted(void) {
    static const uint32_t weights[] = {1, 0, 3, 6};
    static const uint32_t expected[] = {0, 2, 2, 2, 2, 3, 3, 3, 3, 3, 2, 3, 3, 3, 3, 3};
    MoTechRng rng = fresh();
    for (size_t i = 0; i < COUNT_OF(expected); i++) {
        uint32_t out = 9;
        CHECK_EQ(motech_rng_weighted_u32(&rng, weights, 4, &out), MOTECH_OK);
        CHECK_EQ(out, expected[i]);
    }
    CHECK_EQ(rng.state, state_after(16));
    CHECK_EQ(rng.state, 0x7FC53F6C32E42187u);

    static const uint32_t zeros[] = {0, 0};
    static const uint32_t over[] = {UINT32_MAX, 1};
    uint32_t out = 9;
    uint64_t saved = rng.state;
    CHECK_EQ(motech_rng_weighted_u32(&rng, weights, 0, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_weighted_u32(&rng, zeros, 2, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_weighted_u32(&rng, over, 2, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_weighted_u32(nullptr, weights, 4, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_weighted_u32(&rng, nullptr, 4, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_weighted_u32(&rng, weights, 4, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(out, 9u);
    CHECK_EQ(rng.state, saved);

    /* the largest sum that fits is accepted */
    CHECK_EQ(motech_rng_weighted_u32(&rng, over, 1, &out), MOTECH_OK);
    CHECK_EQ(out, 0u);
}

static void test_parse_seed(void) {
    uint64_t seed = 7;
    CHECK_EQ(motech_rng_parse_seed("0", &seed), MOTECH_OK);
    CHECK_EQ(seed, 0u);
    CHECK_EQ(motech_rng_parse_seed("18446744073709551615", &seed), MOTECH_OK);
    CHECK_EQ(seed, UINT64_MAX);
    static const char *const bad[] = {"",   "-1",  "+1",   " 1",
                                      "1 ", "1.5", "0x10", "18446744073709551616"};
    for (size_t i = 0; i < COUNT_OF(bad); i++) {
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

    /* a scenario start replays the same Shared and Local sequences */
    uint32_t shared_draw = motech_rng_next_u32(motech_shared_random_authority(&game.shared));
    uint32_t local_draw = motech_rng_next_u32(&game.local);
    CHECK(shared_draw != local_draw);
    CHECK_EQ(motech_console_exec(con, "rng_reset"), MOTECH_OK);
    CHECK_EQ(game.reseeds, 1); /* the reset is an input of the next tick */
    settle(e);
    CHECK_EQ(game.reseeds, 2);
    CHECK_EQ(game.drawn[0], shared_draw); /* and that tick drew first */
    CHECK_EQ(motech_rng_next_u32(&game.local), local_draw);

    /* a live change applies in the next tick, a refused one changes nothing, 0 returns to entropy
     */
    CHECK_EQ(motech_console_exec(con, "set g_rngSeed 42"), MOTECH_OK);
    settle(e);
    CHECK_EQ(game.reseeds, 3);
    CHECK_EQ(game.seed, 42u);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, "-3"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_rng_seed(e), 42u);
    CHECK_EQ(game.reseeds, 3);
    CHECK_EQ(motech_console_exec(con, "set g_rngSeed 0"), MOTECH_OK);
    settle(e);
    CHECK_EQ(game.seed, 777u);
    motech_engine_destroy(e);

    /* the hook is mandatory, so a game without it never boots */
    e = make(&entropy);
    api.reseed = nullptr;
    CHECK_EQ(register_game(e, &api), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(e), MOTECH_ERR_CONTRACT);
    CHECK_STR(motech_engine_contract_error(e),
              "contract violated: GameMod callback reseed is missing");
    CHECK_EQ(motech_engine_reset_rng(e), MOTECH_ERR_INVALID);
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

/* Displays frames at `display_hz` until the game recorded its Shared draws. */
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
    for (size_t i = 0; i < COUNT_OF(rates); i++) {
        play(rates[i], &other);
        CHECK_EQ(memcmp(reference.drawn, other.drawn, sizeof(reference.drawn)), 0);
    }
}

/* The widest ranges and weights work, and one past them is refused without a draw. */
static void test_widest_ranges(void) {
    MoTechRng rng = fresh();
    uint32_t pick = 0;
    for (int i = 0; i < 37; i++) {
        CHECK_EQ(motech_rng_range_u32(&rng, UINT32_MAX - 1, UINT32_MAX, &pick), MOTECH_OK);
        CHECK_EQ(pick, UINT32_MAX - 1);
    }
    static const uint32_t most[] = {UINT32_MAX - 1, 1};
    CHECK_EQ(motech_rng_weighted_u32(&rng, most, 2, &pick), MOTECH_OK);
    CHECK(pick < 2);
    const MoTechRng before = rng;
    static const uint32_t over[] = {UINT32_MAX, 1};
    CHECK_EQ(motech_rng_weighted_u32(&rng, over, 2, &pick), MOTECH_ERR_INVALID);
    float out = 3.0f;
    CHECK_EQ(motech_rng_range_f32(&rng, -FLT_MAX, FLT_MAX, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_triangular_f32(&rng, 0.0f, INFINITY, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(rng.state, before.state);
    CHECK_EQ(out, 3.0f);
    for (int i = 0; i < 984; i++) {
        CHECK_EQ(motech_rng_range_f32(&rng, -FLT_MAX, 0.0f, &out), MOTECH_OK);
        CHECK(out >= -FLT_MAX && out < 0.0f);
    }
}

/* The ends of the state, of the ranges and of the text all behave. */
static void test_edges(void) {
    MoTechRng end = {UINT64_MAX};
    (void)motech_rng_next_u32(&end);
    CHECK_EQ(end.state, 0x9E3779B97F4A7C15u - 1u); /* the counter wraps */

    MoTechRng rng = fresh();
    uint32_t pick = 7;
    CHECK_EQ(motech_rng_range_u32(&rng, 0, 1, &pick), MOTECH_OK);
    CHECK_EQ(pick, 0u);
    CHECK_EQ(rng.state, state_after(1)); /* one value still costs a draw */
    bool hit = false;
    CHECK_EQ(motech_rng_chance(&rng, UINT32_MAX, UINT32_MAX, &hit), MOTECH_OK);
    CHECK(hit);
    CHECK_EQ(motech_rng_chance(&rng, 0, UINT32_MAX, &hit), MOTECH_OK);
    CHECK(!hit);
    for (int i = 0; i < 37; i++) {
        CHECK_EQ(motech_rng_range_u32(&rng, 0, UINT32_MAX, &pick), MOTECH_OK);
        CHECK(pick < UINT32_MAX);
        /* a range of one subnormal step only ever gives its start */
        float out = 3.0f;
        CHECK_EQ(motech_rng_range_f32(&rng, 0.0f, FLT_TRUE_MIN, &out), MOTECH_OK);
        CHECK_EQ(bits_of(out), 0u);
    }
    float out = 3.0f;
    CHECK_EQ(motech_rng_range_f32(&rng, -0.0f, 0.0f, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_range_f32(&rng, 0.0f, -0.0f, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(out, 3.0f);

    /* a byte above 127 is hashed as it stands, not sign extended */
    CHECK_EQ(motech_rng_key("\xff"), (0xCBF29CE484222325u ^ 0xFFu) * 0x100000001B3u);

    uint64_t seed = 0;
    CHECK_EQ(motech_rng_parse_seed("000000000000000000000000984", &seed), MOTECH_OK);
    CHECK_EQ(seed, 984u);
    CHECK_EQ(motech_rng_parse_seed("99999999999999999999", &seed), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_parse_seed("184467440737095516150", &seed), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_rng_parse_seed("1\xff", &seed), MOTECH_ERR_INVALID);
    CHECK_EQ(seed, 984u);
}

int main(void) {
    test_begin();
    test_edges();
    test_key();
    test_seed_vectors();
    test_range_u32();
    test_chance();
    test_unit_and_centered();
    test_range_f32();
    test_triangular_f32();
    test_float_refusals();
    test_weighted();
    test_parse_seed();
    test_widest_ranges();
    test_engine_seed();
    test_boot_entropy();
    test_display_rate();
    return test_finish();
}
