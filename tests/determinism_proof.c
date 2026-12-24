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

int main(void) {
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
