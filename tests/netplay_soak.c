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

/* Plays one match and prints its line. Returns 1 when it failed. */
static int run(uint32_t tier, uint32_t loss, uint32_t round_trip_ms) {
    uint32_t one_way_us = round_trip_ms * US_PER_MS / 2;
    MoTechConformanceSoak soak = {
        .tick_rate = {RATE_TICKS, MOTECH_NS_PER_SECOND},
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
    (void)printf("tier %" PRIu32 " loss %" PRIu32 "/10000 rtt %" PRIu32 " ms ticks %" PRIu64
                 " hash %016" PRIx64 " datagram %" PRIu64 " B bytes %" PRIu64 " B/s %s\n",
                 tier, loss, round_trip_ms, result.ticks, result.hash, result.largest_datagram,
                 result.bytes_per_second, rc == MOTECH_OK ? "ok" : "FAILED");
    const bool flushed = fflush(stdout) == 0;
    return rc == MOTECH_OK && flushed ? 0 : 1;
}

int main(void) {
    int failures = 0;
    for (size_t t = 0; t < COUNT_OF(TIERS); t++) {
        for (size_t l = 0; l < COUNT_OF(LOSSES); l++) {
            for (size_t d = 0; d < COUNT_OF(ROUND_TRIPS_MS); d++) {
                failures += run(TIERS[t], LOSSES[l], ROUND_TRIPS_MS[d]);
            }
        }
    }
    return failures == 0 ? 0 : 1;
}
