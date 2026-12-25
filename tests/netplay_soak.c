/*
 * The netplay soak: the toy match over the loopback backend for every tier, at every loss and round
 * trip, with four seats per peer. It prints one line per run and fails on a wrong hash, an
 * oversize datagram or a peer above its byte limit. Equal builds and different processors print
 * equal hashes.
 */
#include <inttypes.h>
#include <stdio.h>

#include "core/conformance_toy.h"

enum {
    RATE_TICKS = 64,
    TICKS = 600,
    SEED = 0x50AC,
    PEERS = 3,
    SEATS = 4,
    BOTS = 4,
    US_PER_MS = 1000,
    JITTER_SHARE = 10
};

static const uint32_t LOSSES[] = {0, 200, 1000};
static const uint32_t ROUND_TRIPS_MS[] = {20, 80, 150};
static const uint32_t TIERS[] = {MOTECH_SIM_TIER_LOCKSTEP, MOTECH_SIM_TIER_PREDICT,
                                 MOTECH_SIM_TIER_ROLLBACK};

#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))

static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

/* Odd tick rates, each played by every tier over one middling link. */
static const uint32_t WEIRD_RATES_HZ[] = {37, 984, 1};
enum { WEIRD_LOSS = 200, WEIRD_ROUND_TRIP_MS = 80 };

/*
 * Plays one match and prints its line. Returns 1 when it failed. `agreed` holds the hash that
 * every link must give, 0 before the first match, or is null where the link decides the inputs.
 */
static int run(uint32_t tier, uint32_t rate_hz, uint32_t loss, uint32_t round_trip_ms,
               uint64_t *agreed) {
    uint32_t one_way_us = round_trip_ms * US_PER_MS / 2;
    MoTechConformanceSoak soak = {
        .tick_rate = {rate_hz, MOTECH_NS_PER_SECOND},
        .link = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                 .seed = SEED,
                 .latency_us = one_way_us,
                 .jitter_us = one_way_us / JITTER_SHARE,
                 .loss_per_10000 = loss},
        .tier = tier,
        .ticks = TICKS,
        .peers = PEERS,
        .seats = SEATS,
        .bots = BOTS,
    };
    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    MoTechNetplayResult result = {0};
    int rc = motech_netplay_run(&report, &soak, &result);
    /* a match that stopped early or sent nothing proves nothing */
    bool played = result.ticks >= TICKS && result.hash != 0 && result.bytes_per_second > 0 &&
                  report.passed > 0;
    /* only a predicting match sends the unreliable datagrams that are measured */
    played = played && (tier != MOTECH_SIM_TIER_PREDICT || result.largest_datagram > 0);
    bool same = true;
    if (agreed != nullptr) {
        same = *agreed == 0 || *agreed == result.hash;
        *agreed = result.hash;
    }
    bool ok = rc == MOTECH_OK && played && same;
    (void)printf("tier %" PRIu32 " rate %" PRIu32 " Hz loss %" PRIu32 "/10000 rtt %" PRIu32
                 " ms ticks %" PRIu64 " hash %016" PRIx64 " datagram %" PRIu64 " B bytes %" PRIu64
                 " B/s %s\n",
                 tier, rate_hz, loss, round_trip_ms, result.ticks, result.hash,
                 result.largest_datagram, result.bytes_per_second, ok ? "ok" : "FAILED");
    const bool flushed = fflush(stdout) == 0;
    return ok && flushed ? 0 : 1;
}

int main(void) {
    int failures = 0;
    /* LOCKSTEP and ROLLBACK play the same commands, so every link and tick rate must end alike */
    uint64_t hash = 0;
    for (size_t t = 0; t < COUNT_OF(TIERS); t++) {
        /* a predicting host steps with what arrived, so its inputs depend on the link */
        uint64_t *agreed = TIERS[t] == MOTECH_SIM_TIER_PREDICT ? nullptr : &hash;
        for (size_t l = 0; l < COUNT_OF(LOSSES); l++) {
            for (size_t d = 0; d < COUNT_OF(ROUND_TRIPS_MS); d++) {
                failures += run(TIERS[t], RATE_TICKS, LOSSES[l], ROUND_TRIPS_MS[d], agreed);
            }
        }
        for (size_t r = 0; r < COUNT_OF(WEIRD_RATES_HZ); r++) {
            failures += run(TIERS[t], WEIRD_RATES_HZ[r], WEIRD_LOSS, WEIRD_ROUND_TRIP_MS, agreed);
        }
    }
    return failures == 0 ? 0 : 1;
}
