#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech/conformance.h"
#include "motech/conformance_proof.h"
#include "motech/profiler.h"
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
        const int written = snprintf(names[i], sizeof(names[i]), "j%zu", i);
        if (written < 0 || (size_t)written >= sizeof(names[i])) {
            abort();
        }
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

enum { CHAIN = 3 };

/* A chain of three joints, the root's rest flattened along z. */
static MoTechSkeletonId make_chain(const MoTechAnimationApi *api) {
    MoTechSkeletonJoint joints[CHAIN] = {{"root", -1, {{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 0}}},
                                         {"knee", 0, {{0, 1, 0}, {0, 0, 0, 1}, {1, 1, 1}}},
                                         {"foot", 1, {{0, 1, 0}, {0, 0, 0, 1}, {1, 1, 1}}}};
    MoTechSkeletonDesc desc = {joints, CHAIN};
    MoTechSkeletonId id = 0;
    CHECK(api->skeleton_create(api->self, &desc, &id) == MOTECH_OK);
    return id;
}

static void rest_chain(MoTechTransform pose[CHAIN]) {
    for (size_t i = 0; i < CHAIN; i++) {
        pose[i] = (MoTechTransform){{0, i == 0 ? 0.0f : 1.0f, 0}, {0, 0, 0, 1}, {1, 1, 1}};
    }
}

/* A table of another ABI and arguments that are missing are refused. */
static void test_refusals(const MoTechAnimationApi *api) {
    MoTechAnimationApi other = *api;
    other.table.abi_version = (MOTECH_ABI_MAJOR + 1u) << 16;
    CHECK(motech_animation_api_check(&other) == MOTECH_ERR_VERSION);
    other.table.abi_version = MOTECH_ABI_VERSION + 1u;
    CHECK(motech_animation_api_check(&other) == MOTECH_ERR_VERSION);
    other = *api;
    other.table.struct_size = sizeof(MoTechTableHeader);
    CHECK(motech_animation_api_check(&other) == MOTECH_ERR_CONTRACT);

    MoTechSkeletonId id = 0;
    CHECK(api->skeleton_create(api->self, nullptr, &id) == MOTECH_ERR_INVALID);
    CHECK(api->clip_create(api->self, nullptr, nullptr) == MOTECH_ERR_INVALID);
    CHECK(api->clip_destroy(api->self, 0) == MOTECH_ERR_NOT_FOUND);
    CHECK(api->skeleton_destroy(api->self, UINT32_MAX) == MOTECH_ERR_NOT_FOUND);
    MoTechSkeletonId chain = make_chain(api);
    CHECK(api->blend(api->self, chain, nullptr, 1, nullptr, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(api->model_matrices(api->self, chain, nullptr, nullptr, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(api->two_bone_ik(api->self, chain, nullptr, nullptr, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(api->aim_ik(api->self, chain, nullptr, nullptr, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_OK);
}

/* True when no rotation differs, which is all that a solver writes. */
static bool same_turns(const MoTechTransform a[CHAIN], const MoTechTransform b[CHAIN]) {
    for (size_t i = 0; i < CHAIN; i++) {
        MoTechQuat p = a[i].rotation;
        MoTechQuat q = b[i].rotation;
        if (p.x != q.x || p.y != q.y || p.z != q.z || p.w != q.w) {
            return false;
        }
    }
    return true;
}

/* Finite inputs that overflow, and a flat rest scale, never put NaN into a caller's arrays. */
static void test_non_finite(const MoTechAnimationApi *api) {
    MoTechSkeletonId chain = make_chain(api);
    MoTechTransform pose[CHAIN];
    MoTechTransform out[CHAIN];
    rest_chain(pose);
    MoTechBlendLayer added[] = {{pose, nullptr, 1.0f, 0}, {pose, nullptr, 1.0f, 1}};
    CHECK(api->blend(api->self, chain, added, 2, out, CHAIN) == MOTECH_OK);
    CHECK(motech_transforms_valid(out, CHAIN));

    MoTechTransform far[CHAIN];
    rest_chain(far);
    far[1].position.x = 3.0e38f;
    far[2].position.x = 3.0e38f;
    float matrices[CHAIN][MOTECH_MATRIX_FLOATS] = {0};
    CHECK(api->model_matrices(api->self, chain, far, matrices, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(matrices[0][0] == 0.0f);

    MoTechBlendLayer heavy[] = {{far, nullptr, 3.0e38f, 0}, {far, nullptr, 3.0e38f, 0}};
    rest_chain(out);
    int rc = api->blend(api->self, chain, heavy, 2, out, CHAIN);
    CHECK(rc == MOTECH_OK || rc == MOTECH_ERR_INVALID);
    CHECK(motech_transforms_valid(out, CHAIN));

    MoTechTwoBoneIk ik = {0, 1, 2, {1, 1, 0}, {0, 0, 1}, {0, 0, 1}, 1.0f, 1.0f};
    MoTechTransform kept[CHAIN];
    memcpy(kept, far, sizeof(kept));
    CHECK(api->two_bone_ik(api->self, chain, &ik, far, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(same_turns(kept, far));
    MoTechAimIk aim = {2, {1, 1, 0}, {0, 1, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 0}, 1.0f};
    CHECK(api->aim_ik(api->self, chain, &aim, far, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(same_turns(kept, far));
    ik.target.x = NAN;
    rest_chain(pose);
    CHECK(api->two_bone_ik(api->self, chain, &ik, pose, CHAIN) == MOTECH_ERR_INVALID);
    pose[0].rotation = (MoTechQuat){NAN, 0, 0, 1};
    CHECK(api->model_matrices(api->self, chain, pose, matrices, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_OK);
}

/* One second of a clip sampled tick by tick at an odd rate stays valid and ends on its last key. */
static void test_rate(const MoTechAnimationApi *api, uint64_t ticks) {
    MoTechSkeletonId chain = make_chain(api);
    MoTechVec3Key moves[] = {{0.0f, {0, 0, 0}}, {1.0f, {2, 0, 0}}};
    MoTechClipTrack tracks[CHAIN] = {{.positions = moves, .position_count = 2}};
    MoTechClipDesc desc = {chain, 1.0f, tracks, CHAIN};
    MoTechClipId clip = 0;
    CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_OK);
    const MoTechTickRate rate = {ticks, MOTECH_NS_PER_SECOND};
    MoTechTransform pose[CHAIN];
    float last = -1.0f;
    int bad = 0;
    for (uint64_t tick = 0; tick <= ticks; tick++) {
        const uint64_t ns = motech_tick_rate_time_ns(rate, tick);
        const float at = (float)((double)ns / (double)MOTECH_NS_PER_SECOND);
        bad += api->sample(api->self, clip, at, pose, CHAIN) == MOTECH_OK &&
                       motech_transforms_valid(pose, CHAIN) && pose[0].position.x >= last
                   ? 0
                   : 1;
        last = pose[0].position.x;
    }
    CHECK(bad == 0);
    CHECK(fabsf(last - 2.0f) < 0.01f);
    CHECK(api->sample(api->self, clip, nextafterf(1.0f, 2.0f), pose, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(api->sample(api->self, clip, NAN, pose, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(api->sample(api->self, clip, 0.0f, nullptr, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(api->sample(api->self, clip, 0.0f, pose, CHAIN - 1) == MOTECH_ERR_INVALID);
    CHECK(api->clip_destroy(api->self, clip) == MOTECH_OK);
    CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_OK);
}

/* A clip keeps the largest value it can store and refuses any larger one, keyed or at rest. */
static void test_key_range(const MoTechAnimationApi *api, uint64_t ticks) {
    const float most = 65504.0f;
    const float beyond = 1.0e5f;
    MoTechSkeletonId chain = make_chain(api);
    MoTechVec3Key moves[] = {{0.0f, {-most, 0, 0}}, {1.0f, {most, 0, 0}}};
    MoTechClipTrack tracks[CHAIN] = {{.positions = moves, .position_count = 2}};
    MoTechClipDesc desc = {chain, 1.0f, tracks, CHAIN};
    MoTechClipId clip = 0;
    CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_OK);
    const MoTechTickRate rate = {ticks, MOTECH_NS_PER_SECOND};
    MoTechTransform pose[CHAIN];
    int bad = 0;
    for (uint64_t tick = 0; tick <= ticks; tick++) {
        const uint64_t ns = motech_tick_rate_time_ns(rate, tick);
        const float at = (float)((double)ns / (double)MOTECH_NS_PER_SECOND);
        bad += api->sample(api->self, clip, at, pose, CHAIN) == MOTECH_OK &&
                       motech_transforms_valid(pose, CHAIN)
                   ? 0
                   : 1;
    }
    CHECK(bad == 0);
    CHECK(api->clip_destroy(api->self, clip) == MOTECH_OK);
    moves[1].value.x = beyond;
    CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_ERR_INVALID);
    moves[1].value = motech_vec3(0, 0, -beyond);
    CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_ERR_INVALID);
    moves[1].value = motech_vec3(0, beyond, 0);
    tracks[0] = (MoTechClipTrack){.scales = moves, .scale_count = 2};
    CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_ERR_INVALID);
    CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_OK);

    const MoTechSkeletonJoint far = {"far", -1, {{beyond, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}}};
    const MoTechSkeletonDesc one = {&far, 1};
    CHECK(api->skeleton_create(api->self, &one, &chain) == MOTECH_OK);
    const MoTechClipTrack still = {0};
    desc = (MoTechClipDesc){chain, 1.0f, &still, 1};
    CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_ERR_INVALID);
    CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_OK);
}

/* A clip too short or too long for the builder is refused. Those at the ends of the range play. */
static void test_length(const MoTechAnimationApi *api) {
    MoTechSkeletonId chain = make_chain(api);
    const MoTechClipTrack tracks[CHAIN] = {0};
    MoTechClipDesc desc = {chain, 1.0f, tracks, CHAIN};
    MoTechClipId clip = 0;
    static const float refused[] = {1.0e-45f, 1.0e-39f, 9.0e-7f, 86401.0f, 1.0e30f,
                                    3.0e38f,  0.0f,     -1.0f,   NAN,      INFINITY};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        desc.seconds = refused[i];
        CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_ERR_INVALID);
    }
    static const float kept[] = {1.0e-6f, 86400.0f};
    for (size_t i = 0; i < sizeof(kept) / sizeof(kept[0]); i++) {
        desc.seconds = kept[i];
        CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_OK);
        MoTechTransform pose[CHAIN];
        CHECK(api->sample(api->self, clip, 0.0f, pose, CHAIN) == MOTECH_OK);
        CHECK(api->sample(api->self, clip, kept[i], pose, CHAIN) == MOTECH_OK);
        CHECK(motech_transforms_valid(pose, CHAIN));
        CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_ERR_READONLY);
        CHECK(api->clip_destroy(api->self, clip) == MOTECH_OK);
        CHECK(api->clip_destroy(api->self, clip) == MOTECH_ERR_NOT_FOUND);
        CHECK(api->sample(api->self, clip, 0.0f, pose, CHAIN) == MOTECH_ERR_NOT_FOUND);
    }
    CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_OK);
    CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_ERR_NOT_FOUND);
}

/* The x of the root at the end of a clip with two keys on the root. */
static float end_of(const MoTechAnimationApi *api, float length, MoTechVec3Key first,
                    MoTechVec3Key last) {
    MoTechSkeletonId chain = make_chain(api);
    const MoTechVec3Key moves[] = {first, last};
    const MoTechClipTrack tracks[CHAIN] = {{.positions = moves, .position_count = 2}};
    const MoTechClipDesc desc = {chain, length, tracks, CHAIN};
    MoTechClipId clip = 0;
    CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_OK);
    MoTechTransform pose[CHAIN] = {0};
    CHECK(api->sample(api->self, clip, length, pose, CHAIN) == MOTECH_OK);
    CHECK(api->clip_destroy(api->self, clip) == MOTECH_OK);
    CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_OK);
    return pose[0].position.x;
}

/* Key times that the builder rounds to one share of the length, or to a share just below the end,
 * still play their last value at the end. */
static void test_end_keys(const MoTechAnimationApi *api) {
    static const float lengths[] = {0.48f, 0.96f, 1.73f, 984.0f};
    for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
        const float length = lengths[i];
        const float near = nextafterf(length, 0.0f);
        const float appended =
            end_of(api, length, (MoTechVec3Key){0, {0, 0, 0}}, (MoTechVec3Key){near, {2, 0, 0}});
        CHECK(fabsf(appended - 2.0f) < 0.01f);
        const float both = end_of(api, length, (MoTechVec3Key){near, {0, 0, 0}},
                                  (MoTechVec3Key){length, {10, 0, 0}});
        CHECK(fabsf(both - 10.0f) < 0.01f);
    }
}

#if defined(__linux__) && defined(__LP64__)

/* The new and delete of the C++ runtime, replaced so that a chosen allocation of the plugin finds
 * no memory. The library behind the plugin allocates with malloc and is not touched. */
void *test_new(size_t size) __asm__("_Znwm");
void *test_new_quiet(size_t size, const void *tag) __asm__("_ZnwmRKSt9nothrow_t");
void test_delete(void *block) __asm__("_ZdlPv");
void test_delete_sized(void *block, size_t size) __asm__("_ZdlPvm");
void test_delete_quiet(void *block, const void *tag) __asm__("_ZdlPvRKSt9nothrow_t");
[[noreturn]] void test_throw_bad_alloc(void) __asm__("_ZSt17__throw_bad_allocv");

static size_t g_allocations_left = SIZE_MAX; /* SIZE_MAX lets every allocation pass */
static bool g_allocation_failed;

static bool allocation_fails(void) {
    if (g_allocations_left == SIZE_MAX) {
        return false;
    }
    if (g_allocations_left > 0) {
        g_allocations_left--;
        return false;
    }
    g_allocations_left = SIZE_MAX;
    g_allocation_failed = true;
    return true;
}

void *test_new(size_t size) {
    void *block = allocation_fails() ? nullptr : malloc(size > 0 ? size : 1);
    if (block == nullptr) {
        test_throw_bad_alloc();
    }
    return block;
}

void *test_new_quiet(size_t size, const void *tag) {
    (void)tag;
    return allocation_fails() ? nullptr : malloc(size > 0 ? size : 1);
}

void test_delete(void *block) {
    free(block);
}

void test_delete_sized(void *block, size_t size) {
    (void)size;
    free(block);
}

void test_delete_quiet(void *block, const void *tag) {
    (void)tag;
    free(block);
}

/* Runs a call again and again, and fails one allocation further in every time. */
#define WITHOUT_MEMORY(call, after_success, after_refusal)                                         \
    do {                                                                                           \
        int refusals = 0;                                                                          \
        for (size_t nth = 0;; nth++) {                                                             \
            g_allocation_failed = false;                                                           \
            g_allocations_left = nth;                                                              \
            const int rc = (call);                                                                 \
            g_allocations_left = SIZE_MAX;                                                         \
            CHECK(rc >= 0 || rc == MOTECH_ERR_NOMEM);                                              \
            if (rc >= 0) {                                                                         \
                after_success;                                                                     \
            } else {                                                                               \
                refusals++;                                                                        \
                after_refusal;                                                                     \
            }                                                                                      \
            if (!g_allocation_failed) {                                                            \
                break;                                                                             \
            }                                                                                      \
        }                                                                                          \
        CHECK(refusals > 0);                                                                       \
    } while (0)

/* True when no number differs. */
static bool same_pose(const MoTechTransform a[CHAIN], const MoTechTransform b[CHAIN]) {
    bool same = same_turns(a, b);
    for (size_t i = 0; i < CHAIN; i++) {
        same = same && a[i].position.x == b[i].position.x && a[i].position.y == b[i].position.y &&
               a[i].position.z == b[i].position.z && a[i].scale.x == b[i].scale.x &&
               a[i].scale.y == b[i].scale.y && a[i].scale.z == b[i].scale.z;
    }
    return same;
}

/* A callback without memory says so, writes nothing and leaves the plugin usable. */
static void test_no_memory(const MoTechAnimationApi *api) {
    MoTechOzz *other = nullptr;
    WITHOUT_MEMORY(motech_ozz_create(&other), motech_ozz_destroy(other), (void)0);

    const MoTechSkeletonJoint joints[CHAIN] = {{"root", -1, {{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}}},
                                               {"knee", 0, {{0, 1, 0}, {0, 0, 0, 1}, {1, 1, 1}}},
                                               {"foot", 1, {{0, 1, 0}, {0, 0, 0, 1}, {1, 1, 1}}}};
    const MoTechSkeletonDesc body = {joints, CHAIN};
    MoTechSkeletonId chain = 0;
    WITHOUT_MEMORY(api->skeleton_create(api->self, &body, &chain),
                   CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_OK), (void)0);
    chain = make_chain(api);

    const MoTechClipTrack tracks[CHAIN] = {0};
    const MoTechClipDesc desc = {chain, 1.0f, tracks, CHAIN};
    MoTechClipId clip = 0;
    WITHOUT_MEMORY(api->clip_create(api->self, &desc, &clip),
                   CHECK(api->clip_destroy(api->self, clip) == MOTECH_OK), (void)0);
    CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_OK);

    MoTechTransform pose[CHAIN];
    MoTechTransform out[CHAIN];
    MoTechTransform kept[CHAIN];
    rest_chain(pose);
    rest_chain(out);
    out[0].position.x = 77.0f;
    memcpy(kept, out, sizeof(kept));
    WITHOUT_MEMORY(api->sample(api->self, clip, 0.5f, out, CHAIN), memcpy(out, kept, sizeof(out)),
                   CHECK(same_pose(out, kept)));
    const float weights[CHAIN] = {1.0f, 0.5f, 0.0f};
    const MoTechBlendLayer layers[] = {{pose, weights, 1.0f, 0}, {pose, weights, 1.0f, 1}};
    WITHOUT_MEMORY(api->blend(api->self, chain, layers, 2, out, CHAIN),
                   memcpy(out, kept, sizeof(out)), CHECK(same_pose(out, kept)));
    float matrices[CHAIN][MOTECH_MATRIX_FLOATS] = {0};
    WITHOUT_MEMORY(api->model_matrices(api->self, chain, pose, matrices, CHAIN),
                   memset(matrices, 0, sizeof(matrices)), CHECK(matrices[0][0] == 0.0f));
    const MoTechTwoBoneIk ik = {0, 1, 2, {1, 1, 0}, {0, 0, 1}, {0, 0, 1}, 1.0f, 1.0f};
    WITHOUT_MEMORY(api->two_bone_ik(api->self, chain, &ik, pose, CHAIN), rest_chain(pose), (void)0);
    const MoTechAimIk aim = {2, {1, 1, 0}, {0, 1, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 0}, 1.0f};
    WITHOUT_MEMORY(api->aim_ik(api->self, chain, &aim, pose, CHAIN), rest_chain(pose), (void)0);

    CHECK(api->clip_destroy(api->self, clip) == MOTECH_OK);
    CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_OK);
}

#else

static void test_no_memory(const MoTechAnimationApi *api) {
    (void)api;
}

#endif

#if MOTECH_PROFILE

/** What a fake profiler heard of the sample zone. */
typedef struct SampleHeard {
    uint32_t begins;
    uint32_t ends;
    uint32_t others; /* marks of any other name or owner */
} SampleHeard;

static void hear_sample(SampleHeard *heard, const MoTechProfileSite *site, uint32_t *marks) {
    const bool ours =
        strcmp(site->name, "Animation Sample") == 0 && site->tag == MOTECH_PROFILE_TAG_ANIMATION;
    *(ours ? marks : &heard->others) += 1;
}

static void sample_begin(void *self, const MoTechProfileSite *site) {
    SampleHeard *heard = self;
    hear_sample(heard, site, &heard->begins);
}

static void sample_end(void *self, const MoTechProfileSite *site) {
    SampleHeard *heard = self;
    hear_sample(heard, site, &heard->ends);
}

static void sample_count(void *self, uint32_t counter, uint64_t amount) {
    (void)self;
    (void)counter;
    (void)amount;
}

static void sample_arena(void *self, const MoTechProfileSite *site, uint64_t used,
                         uint64_t capacity) {
    (void)self;
    (void)site;
    (void)used;
    (void)capacity;
}

static void sample_gpu_time(void *self, uint64_t ns) {
    (void)self;
    (void)ns;
}

static void sample_frame_end(void *self) {
    (void)self;
}

static void sample_stack(void *self, const void *stack) {
    (void)self;
    (void)stack;
}

static uint64_t sample_now(void *self) {
    (void)self;
    return 1;
}

static void sample_send(void *self, const void *key) {
    (void)self;
    (void)key;
}

static void sample_take(void *self, const MoTechProfileSite *site, const void *key) {
    (void)self;
    (void)site;
    (void)key;
}

static void sample_gpu_pass(void *self, const MoTechProfileSite *site, uint64_t start_ns,
                            uint64_t ns) {
    (void)self;
    (void)site;
    (void)start_ns;
    (void)ns;
}

/* A bound profiler hears one zone for each sample and none for a refused one. */
static void test_sample_zone(const MoTechAnimationApi *api) {
    SampleHeard heard = {0};
    const MoTechProfilerApi fake = {.table = MOTECH_TABLE_HEADER(MoTechProfilerApi),
                                    .self = &heard,
                                    .zone_begin = sample_begin,
                                    .zone_end = sample_end,
                                    .count = sample_count,
                                    .arena = sample_arena,
                                    .gpu_time = sample_gpu_time,
                                    .frame_end = sample_frame_end,
                                    .stack = sample_stack,
                                    .now = sample_now,
                                    .send = sample_send,
                                    .take = sample_take,
                                    .gpu_pass = sample_gpu_pass};
    MoTechSkeletonId chain = make_chain(api);
    const MoTechClipTrack tracks[CHAIN] = {0};
    const MoTechClipDesc desc = {chain, 1.0f, tracks, CHAIN};
    MoTechClipId clip = 0;
    CHECK(api->clip_create(api->self, &desc, &clip) == MOTECH_OK);
    MoTechTransform pose[CHAIN];
    CHECK(motech_profile_bind(&fake) == MOTECH_OK);
    CHECK(api->sample(api->self, clip, NAN, pose, CHAIN) == MOTECH_ERR_INVALID);
    CHECK(heard.begins == 0 && heard.ends == 0);
    CHECK(api->sample(api->self, clip, 0.0f, pose, CHAIN) == MOTECH_OK);
    CHECK(api->sample(api->self, clip, 0.5f, pose, CHAIN) == MOTECH_OK);
    CHECK(motech_profile_unbind(&fake) == MOTECH_OK);
    (void)printf("zone \"Animation Sample\": %u begins, %u ends, %u others\n", heard.begins,
                 heard.ends, heard.others);
    CHECK(heard.begins == 2 && heard.ends == 2 && heard.others == 0);
    CHECK(api->clip_destroy(api->self, clip) == MOTECH_OK);
    CHECK(api->skeleton_destroy(api->self, chain) == MOTECH_OK);
}

#else

static void test_sample_zone(const MoTechAnimationApi *api) {
    (void)api;
}

#endif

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
    test_refusals(api);
    test_non_finite(api);
    test_rate(api, 37);
    test_rate(api, 984);
    test_key_range(api, 37);
    test_key_range(api, 984);
    test_length(api);
    test_end_keys(api);
    test_sample_zone(api);
    test_no_memory(api); /* last, since an escaped exception stops the program */
    motech_ozz_destroy(plugin);
    (void)printf("test_ozz: %d failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
