#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "motech/conformance.h"
#include "motech/conformance_proof.h"
#include "motech_ozz.h"

/*
 * The plugin passes the contract checks, and a walk of a 23 joint body gives one hash on every
 * processor, so a pose may start a ragdoll of a saved match.
 */

constexpr uint64_t WALK_HASH = 0x3eed610b26f52d7f;
constexpr uint64_t PROOF_HASH = 0x9e9a04e1789a2af8;
constexpr size_t JOINTS = 23;
constexpr uint32_t KEYS = 9;
constexpr uint32_t PICTURES = 500;

static int g_failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

static uint64_t mix(uint64_t hash, const void *data, size_t size) {
    const uint8_t *bytes = data;
    for (size_t i = 0; i < size; i++) {
        hash = (hash ^ bytes[i]) * 1099511628211ull;
    }
    return hash;
}

/* A rotation from three small whole numbers, so every processor starts from equal bits. */
static MoTechQuat turn_of(uint32_t a, uint32_t b) {
    return motech_quat_normalize(motech_quat((float)(a % 7) - 3.0f, (float)(b % 5) - 2.0f,
                                             (float)((a + b) % 3) - 1.0f, 12.0f));
}

static void test_equal_bits(const MoTechAnimationApi *api) {
    static char names[JOINTS][8];
    MoTechSkeletonJoint joints[JOINTS];
    for (size_t i = 0; i < JOINTS; i++) {
        (void)snprintf(names[i], sizeof(names[i]), "j%zu", i);
        joints[i] = (MoTechSkeletonJoint){names[i],
                                          i == 0 ? -1 : (int32_t)((i - 1) / 2),
                                          {{0, 0.25f, 0}, {0, 0, 0, 1}, {1, 1, 1}}};
    }
    MoTechSkeletonDesc body = {joints, JOINTS};
    MoTechSkeletonId skeleton = 0;
    CHECK(api->skeleton_create(api->self, &body, &skeleton) == MOTECH_OK);

    static MoTechQuatKey turns[JOINTS][KEYS];
    MoTechVec3Key steps[KEYS];
    MoTechClipTrack tracks[JOINTS] = {0};
    for (uint32_t k = 0; k < KEYS; k++) {
        steps[k] = (MoTechVec3Key){(float)k * 0.125f, {(float)k * 0.2f, 1, 0}};
        for (uint32_t i = 0; i < JOINTS; i++) {
            turns[i][k] = (MoTechQuatKey){(float)k * 0.125f, turn_of(i + k * 3, i * 2 + k)};
        }
    }
    for (size_t i = 0; i < JOINTS; i++) {
        tracks[i].rotations = turns[i];
        tracks[i].rotation_count = KEYS;
    }
    tracks[0].positions = steps;
    tracks[0].position_count = KEYS;
    MoTechClipDesc walk = {skeleton, 1.0f, tracks, JOINTS};
    MoTechClipId clip = 0;
    CHECK(api->clip_create(api->self, &walk, &clip) == MOTECH_OK);

    uint64_t hash = 14695981039346656037ull;
    int bad = 0;
    for (uint32_t n = 0; n < PICTURES; n++) {
        MoTechTransform now[JOINTS] = {0};
        MoTechTransform late[JOINTS] = {0};
        MoTechTransform both[JOINTS] = {0};
        float matrices[JOINTS][MOTECH_MATRIX_FLOATS] = {0};
        float at = (float)(n * 37 % PICTURES) / (float)PICTURES;
        bad += api->sample(api->self, clip, at, now, JOINTS) == MOTECH_OK ? 0 : 1;
        bad += api->sample(api->self, clip, 1.0f - at, late, JOINTS) == MOTECH_OK ? 0 : 1;
        MoTechBlendLayer layers[] = {
            {now, nullptr, 1.0f - at, 0}, {late, nullptr, at, 0}, {late, nullptr, 0.25f, 1}};
        bad += api->blend(api->self, skeleton, layers, 3, both, JOINTS) == MOTECH_OK ? 0 : 1;
        bad +=
            api->model_matrices(api->self, skeleton, both, matrices, JOINTS) == MOTECH_OK ? 0 : 1;
        hash = mix(mix(hash, both, sizeof(both)), matrices, sizeof(matrices));
    }
    CHECK(bad == 0);
    (void)printf("walk: hash %016" PRIx64 "\n", hash);
    CHECK(hash == WALK_HASH);
    CHECK(api->clip_destroy(api->self, clip) == MOTECH_OK);
    CHECK(api->skeleton_destroy(api->self, skeleton) == MOTECH_OK);
    CHECK(api->skeleton_destroy(api->self, skeleton) == MOTECH_ERR_NOT_FOUND);
}

static void print_line(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

/* A GameMod that samples and blends gives equal bits twice and after rollbacks, so the cursor that
 * the library keeps for each clip never changes a result. */
static void test_proof(const MoTechAnimationApi *api) {
    const MoTechReferenceProof proof = {
        .animation = api, .ticks = MOTECH_PROOF_TICKS_USUAL, .back = 8, .threads = 2};
    MoTechConformance report;
    MoTechProofResult result;
    motech_conformance_init(&report, print_line, nullptr);
    CHECK(motech_conformance_reference_proof(&report, &proof, &result) == MOTECH_OK);
    (void)printf("proof: %u ticks, %u failed, hash %016" PRIx64 "\n", proof.ticks, report.failed,
                 result.hash);
    CHECK(result.hash == PROOF_HASH);
}

int main(void) {
    MoTechOzz *plugin = nullptr;
    CHECK(motech_ozz_create(nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_ozz_create(&plugin) == MOTECH_OK);
    motech_ozz_destroy(nullptr);
    const MoTechAnimationApi *api = motech_ozz_api(plugin);
    if (!api) {
        return 1;
    }
    MoTechConformance report;
    motech_conformance_init(&report, print_line, nullptr);
    CHECK(motech_conformance_animation(&report, api) == MOTECH_OK);
    (void)printf("conformance: %u passed, %u failed\n", report.passed, report.failed);
    test_equal_bits(api);
    test_proof(api);
    motech_ozz_destroy(plugin);
    (void)printf("test_ozz: %d failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
