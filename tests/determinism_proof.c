#include <inttypes.h>
#include <stdio.h>

#include "motech/conformance_proof.h"
#include "ref_animation.h"
#include "ref_physics.h"

/*
 * The full determinism proof on the reference plugins. It is plain ISO C23 without a timer or a
 * signal, so the same file runs on Linux, on Windows and on Arm. Every platform compares with one
 * number, which proves equal bits between them.
 */

constexpr uint64_t PROOF_HASH = 0xea7dca772d1775c6;
enum { BACK = 8, THREADS = 4 };

static void print_line(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

/* Proves a short shape of the reference game and gives its hash, or 0 when it fails. */
static uint64_t short_hash(const MoTechPhysicsApi *physics, bool animated, uint32_t ticks,
                           uint32_t back, uint32_t threads) {
    RefAnimation *animation = ref_animation_create();
    if (!animation) {
        return 0;
    }
    MoTechAnimationApi api;
    ref_animation_api(animation, &api);
    const MoTechReferenceProof proof = {physics, animated ? &api : nullptr, ticks, back, threads};
    MoTechConformance report;
    motech_conformance_init(&report, print_line, nullptr);
    MoTechProofResult result;
    int rc = motech_conformance_reference_proof(&report, &proof, &result);
    ref_animation_destroy(animation);
    bool clean =
        rc == MOTECH_OK && report.failed == 0 && result.pass[0] == 0 && result.part[0] == 0;
    return clean ? result.hash : 0;
}

/* The hash depends on the plugins and the ticks, never on the rollback depth or the threads, and a
 * fresh plugin gives it again. 97 ticks are a prime count, so a depth is 1 or the whole run. */
static bool shapes_agree(void) {
    static const uint32_t shapes[][2] = {{1, 2}, {1, 3}, {97, 4}, {97, 7}};
    constexpr uint32_t ticks = 97;
    bool agree = true;
    for (int variant = 0; variant < 3; variant++) {
        const MoTechPhysicsApi *physics = variant == 2 ? nullptr : ref_physics_api();
        const bool animated = variant != 1;
        const uint64_t first = short_hash(physics, animated, ticks, 1, 2);
        agree = agree && first != 0;
        for (size_t i = 0; i < sizeof shapes / sizeof shapes[0]; i++) {
            agree =
                agree && short_hash(physics, animated, ticks, shapes[i][0], shapes[i][1]) == first;
        }
    }
    /* the smallest proof there is */
    const uint64_t least = short_hash(ref_physics_api(), true, 2, 1, 2);
    return agree && least != 0 && short_hash(ref_physics_api(), true, 2, 2, 2) == least;
}

/* A shape that no proof can run is refused and leaves an empty result. */
static bool shapes_refused(void) {
    const MoTechPhysicsApi *physics = ref_physics_api();
    const MoTechReferenceProof bad[] = {{nullptr, nullptr, 8, 1, 2}, {physics, nullptr, 1, 1, 2},
                                        {physics, nullptr, 0, 1, 2}, {physics, nullptr, 3, 2, 2},
                                        {physics, nullptr, 8, 0, 2}, {physics, nullptr, 8, 1, 1},
                                        {physics, nullptr, 8, 1, 0}};
    constexpr size_t count = sizeof bad / sizeof bad[0];
    bool refused =
        motech_conformance_reference_proof(nullptr, &bad[0], nullptr) == MOTECH_ERR_INVALID;
    for (size_t i = 0; i <= count; i++) { /* the last round has no shape at all */
        MoTechConformance report;
        motech_conformance_init(&report, nullptr, nullptr);
        MoTechProofResult result = {.hash = 1, .tick = 1, .pass = "old", .part = "old"};
        const int rc =
            motech_conformance_reference_proof(&report, i < count ? &bad[i] : nullptr, &result);
        refused = refused && rc == MOTECH_ERR_CONTRACT && report.failed == 1 && result.hash == 0 &&
                  result.tick == 0 && result.pass[0] == 0 && result.part[0] == 0;
    }
    return refused;
}

int main(void) {
    if (!shapes_refused()) {
        (void)fprintf(stderr, "a shape that no proof can run was not refused cleanly\n");
        return 1;
    }
    if (!shapes_agree()) {
        (void)fprintf(stderr, "short proofs of equal ticks give different hashes\n");
        return 1;
    }
    RefAnimation *animation = ref_animation_create();
    if (!animation) {
        return 1;
    }
    MoTechAnimationApi api;
    ref_animation_api(animation, &api);
    const MoTechReferenceProof proof = {ref_physics_api(), &api, MOTECH_PROOF_TICKS_USUAL, BACK,
                                        THREADS};
    MoTechConformance report;
    motech_conformance_init(&report, print_line, nullptr);
    MoTechProofResult result;
    int rc = motech_conformance_reference_proof(&report, &proof, &result);
    ref_animation_destroy(animation);
    (void)printf("determinism: %u ticks, %u checks, %u failed, hash %016" PRIx64 "\n",
                 (unsigned)MOTECH_PROOF_TICKS_USUAL, report.passed, report.failed, result.hash);
    if (result.hash != PROOF_HASH) {
        (void)fprintf(stderr, "the hash differs from that of the other platforms, %016" PRIx64 "\n",
                      PROOF_HASH);
        return 1;
    }
    return rc == MOTECH_OK ? 0 : 1;
}
