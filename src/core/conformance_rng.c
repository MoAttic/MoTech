#include "motech/conformance.h"

#include <stdio.h>

#include "motech/rng.h"

/** Counts one check and keeps the first failure text. */
static void record_rng(MoTechConformance *r, bool ok, const char *expr, int line) {
    if (ok) {
        r->passed++;
        return;
    }
    r->failed++;
    char text[sizeof(r->first_failure)];
    (void)snprintf(text, sizeof(text), "conformance failed (line %d): %s", line, expr);
    if (!r->first_failure[0]) {
        (void)snprintf(r->first_failure, sizeof(r->first_failure), "%s", text);
    }
    if (r->log) {
        r->log(r->log_user, text);
    }
}

#define EXPECT_RNG(r, cond) record_rng((r), (cond), #cond, __LINE__)

constexpr int DRAWS = 256;
constexpr size_t SAVED_SEED_BYTES = 32;
constexpr uint64_t PROBE_SEED = 0x1234567890ABCDEFu;
#define PROBE_SEED_TEXT "1311768467294899695"

/* The first draws of the published SplitMix64 sequence from a zero state. A run, build or
 * platform that differs here cannot reproduce a recorded scenario. */
static const uint32_t KNOWN_DRAWS[] = {0xE220A839u, 0x6E789E6Au, 0x06C45D18u};

/** Compares the next draws of two copies, leaving the originals where they were. */
static bool same_sequence(MoTechRng a, MoTechRng b) {
    for (int i = 0; i < DRAWS; i++) {
        if (motech_rng_next_u32(&a) != motech_rng_next_u32(&b)) {
            return false;
        }
    }
    return true;
}

/** The known sequence, repeats after a reset, separate streams and restore. */
static void check_sequences(MoTechConformance *r) {
    MoTechRng rng;
    motech_rng_seed(&rng, 0, MOTECH_RNG_STREAM_GAMEPLAY);
    for (size_t i = 0; i < sizeof(KNOWN_DRAWS) / sizeof(KNOWN_DRAWS[0]); i++) {
        EXPECT_RNG(r, motech_rng_next_u32(&rng) == KNOWN_DRAWS[i]);
    }
    MoTechRng first, again, cosmetic, demo, other;
    motech_rng_seed(&first, PROBE_SEED, MOTECH_RNG_STREAM_GAMEPLAY);
    motech_rng_seed(&again, PROBE_SEED, MOTECH_RNG_STREAM_GAMEPLAY);
    motech_rng_seed(&cosmetic, PROBE_SEED, MOTECH_RNG_STREAM_COSMETIC);
    motech_rng_seed(&demo, PROBE_SEED, MOTECH_RNG_STREAM_DEMO);
    motech_rng_seed(&other, PROBE_SEED + 1, MOTECH_RNG_STREAM_GAMEPLAY);
    EXPECT_RNG(r, same_sequence(first, again));
    EXPECT_RNG(r, !same_sequence(first, cosmetic));
    EXPECT_RNG(r, !same_sequence(first, demo));
    EXPECT_RNG(r, !same_sequence(cosmetic, demo));
    EXPECT_RNG(r, !same_sequence(first, other));
    (void)motech_rng_next_u32(&again); /* drift, then a reset returns to the start */
    motech_rng_seed(&again, PROBE_SEED, MOTECH_RNG_STREAM_GAMEPLAY);
    EXPECT_RNG(r, same_sequence(first, again));
    uint64_t saved = motech_rng_snapshot(&again);
    MoTechRng replay = again;
    (void)motech_rng_next_u32(&again);
    motech_rng_restore(&again, saved);
    EXPECT_RNG(r, same_sequence(replay, again));
}

/** The engine carries one seed to the game, refuses a malformed one and resets on demand. */
static void check_engine_seed(MoTechConformance *r, MoTechEngine *engine) {
    MoTechCvarRegistry *cvars = motech_engine_cvars(engine);
    const MoTechCvar *cvar = motech_cvar_find(cvars, MOTECH_CVAR_G_RNGSEED);
    EXPECT_RNG(r, cvar != nullptr);
    if (!cvar) {
        return;
    }
    char saved[SAVED_SEED_BYTES];
    (void)snprintf(saved, sizeof(saved), "%s", cvar->string);
    EXPECT_RNG(r, motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, PROBE_SEED_TEXT) == MOTECH_OK);
    EXPECT_RNG(r, motech_engine_rng_seed(engine) == PROBE_SEED);
    EXPECT_RNG(r, motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, "-1") == MOTECH_ERR_INVALID);
    EXPECT_RNG(r, motech_engine_rng_seed(engine) == PROBE_SEED);

    const MoTechPluginInfo *info =
        motech_plugin_find(motech_engine_plugins(engine), MOTECH_PLUGIN_GAMEMOD);
    const MoTechGameModApi *mod = info ? (const MoTechGameModApi *)info->api : nullptr;
    EXPECT_RNG(r, mod != nullptr);
    if (mod) {
        int want = mod->reseed ? MOTECH_OK : MOTECH_ERR_UNSUPPORTED;
        EXPECT_RNG(r, motech_engine_reset_rng(engine) == want);
    }
    EXPECT_RNG(r, motech_console_has_command(motech_engine_console(engine), "rng_reset"));
    EXPECT_RNG(r, motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, "0") == MOTECH_OK);
    uint64_t entropy = motech_engine_rng_seed(engine);
    EXPECT_RNG(r, entropy != 0 && motech_engine_rng_seed(engine) == entropy);
    EXPECT_RNG(r, motech_cvar_set(cvars, MOTECH_CVAR_G_RNGSEED, saved) == MOTECH_OK);
}

int motech_conformance_rng(MoTechConformance *r, MoTechEngine *engine) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    check_sequences(r);
    EXPECT_RNG(r, engine != nullptr);
    if (engine) {
        check_engine_seed(r, engine);
    }
    return r->failed == 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}
