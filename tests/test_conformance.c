#include <math.h>

#include "check.h"
#include "motech/conformance.h"
#include "ref_animation.h"
#include "ref_physics.h"

/*
 * Broken plugins that the shared conformance checks must fail, one per run. Each one breaks a
 * single rule of an otherwise correct plugin, so a check that misses it passes the plugin.
 */

static const MoTechRendererApi *g_renderer;
static const MoTechSceneApi *g_scene;
static const MoTechPhysicsApi *g_physics;
static const MoTechNetApi *g_net;

/* True when a report names no missing text. */
static void no_null_text(void *user, const char *line) {
    bool *clean = user;
    *clean = *clean && strstr(line, "(null)") == nullptr;
}

/* Network: every packet arrives with its size and without its bytes. */

static int poll_without_bytes(void *self, MoTechNetEvent *out) {
    int rc = g_net->poll(self, out);
    if (rc == 1 && out->kind == MOTECH_NET_EVENT_PACKET) {
        out->data = nullptr;
    }
    return rc;
}

static void elapse(void *user, uint64_t elapsed_ns) {
    motech_net_loopback_advance(user, elapsed_ns);
}

static void check_net(void) {
    constexpr uint16_t port = 4000;
    const MoTechNetLoopbackConfig config = {.table = MOTECH_TABLE_HEADER(MoTechNetLoopbackConfig),
                                            .seed = 7,
                                            .latency_us = 20000,
                                            .endpoint_count = 2};
    MoTechNetLoopback *network = nullptr;
    CHECK_EQ(motech_net_loopback_create(&config, &network), MOTECH_OK);
    MoTechNetApi host = {0};
    MoTechNetApi client = {0};
    CHECK_EQ(motech_net_loopback_api(network, 0, &host), MOTECH_OK);
    CHECK_EQ(motech_net_loopback_api(network, 1, &client), MOTECH_OK);
    const MoTechNetApi real = host;
    g_net = &real;
    host.poll = poll_without_bytes;
    const MoTechNetConfig host_config = {.table = MOTECH_TABLE_HEADER(MoTechNetConfig),
                                         .role = MOTECH_NET_HOST,
                                         .max_peers = 1,
                                         .port = port};
    const MoTechNetConfig client_config = {
        .table = MOTECH_TABLE_HEADER(MoTechNetConfig), .role = MOTECH_NET_CLIENT, .max_peers = 1};
    const MoTechConformanceLink link = {
        .host = &host,
        .client = &client,
        .host_config = &host_config,
        .client_config = &client_config,
        .address = {.family = MOTECH_NET_FAMILY_LOOPBACK, .port = port},
        .elapse = elapse,
        .user = network,
    };
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_net_link(&report, &link), MOTECH_ERR_CONTRACT);
    CHECK(report.failed > 0u);
    motech_net_loopback_destroy(network);
    g_net = nullptr;
}

/* GPU: a device that has no text for its refusals. */

static const char *no_error_text(void *self) {
    (void)self;
    return nullptr;
}

static int refuse_replay(void *self, const MoTechGpuList *list) {
    (void)self;
    (void)list;
    return MOTECH_ERR_INVALID;
}

static MoTechGpuSoft *g_soft;

static int set_output(void *user, int32_t width, int32_t height) {
    (void)user;
    return motech_gpu_soft_set_output(g_soft, width, height);
}

static void check_gpu_device(const MoTechGpuApi *api) {
    const MoTechConformanceGpu stage = {api, set_output, nullptr};
    bool clean = true;
    MoTechConformance report;
    motech_conformance_init(&report, no_null_text, &clean);
    CHECK_EQ(motech_conformance_gpu(&report, &stage), MOTECH_ERR_CONTRACT);
    CHECK(clean);
}

static void check_gpu(void) {
    g_soft = motech_gpu_soft_create();
    CHECK(g_soft != nullptr);
    MoTechGpuApi api = *motech_gpu_soft_api(g_soft);
    api.error = no_error_text;
    check_gpu_device(&api);
    api.replay = refuse_replay;
    check_gpu_device(&api);
    motech_gpu_soft_destroy(g_soft);
}

/* Physics: a push or a pose that is no number is taken. */

static int lax_impulse(MoTechPhysicsWorld *world, MoTechBodyId id, MoTechVec3 impulse,
                       const MoTechVec3 *point) {
    bool number = isfinite(impulse.x) && isfinite(impulse.y) && isfinite(impulse.z);
    number = number && (!point || isfinite(point->x));
    return number ? g_physics->body_impulse(world, id, impulse, point) : MOTECH_OK;
}

static int lax_move(MoTechPhysicsWorld *world, MoTechBodyId id, const MoTechPose *pose) {
    bool number = isfinite(pose->position.x) && isfinite(pose->rotation.w);
    return number ? g_physics->body_move(world, id, pose) : MOTECH_OK;
}

static int physics_verdict(const MoTechPhysicsApi *api) {
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    return motech_conformance_physics(&report, api);
}

static void check_impulse(void) {
    g_physics = ref_physics_api();
    MoTechPhysicsApi api = *g_physics;
    api.body_impulse = lax_impulse;
    CHECK_EQ(physics_verdict(&api), MOTECH_ERR_CONTRACT);
}

static void check_move(void) {
    g_physics = ref_physics_api();
    MoTechPhysicsApi api = *g_physics;
    api.body_move = lax_move;
    CHECK_EQ(physics_verdict(&api), MOTECH_ERR_CONTRACT);
}

/* Renderer: a camera that is no number is taken. */

static int lax_camera(void *self, const MoTechCamera *camera) {
    bool number = isfinite(camera->x) && isfinite(camera->y) && isfinite(camera->zoom);
    return number ? g_renderer->set_camera(self, camera) : MOTECH_OK;
}

static void check_render(void) {
    MoTechSoftRenderer *soft = motech_soft_renderer_create();
    CHECK(soft != nullptr);
    g_renderer = motech_soft_renderer_api(soft);
    MoTechRendererApi api = *g_renderer;
    api.set_camera = lax_camera;
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_render(&report, &api), MOTECH_ERR_CONTRACT);
    motech_soft_renderer_destroy(soft);
}

/* Scene: a light that is no number is taken. */

static int lax_light(void *self, const MoTechLight *light) {
    return isfinite(light->intensity) ? g_scene->submit_light(self, light) : MOTECH_OK;
}

/* A table that names one light or instance more, or one less, than the renderer takes. */
static void check_scene_limits(void) {
    for (int step = 0; step < 2; step++) {
        const uint32_t off = step == 0 ? 1u : UINT32_MAX;
        MoTechSceneApi lights = *g_scene;
        MoTechSceneApi instances = *g_scene;
        lights.limits.lights += off;
        instances.limits.instances += off;
        MoTechConformance report;
        motech_conformance_init(&report, nullptr, nullptr);
        CHECK_EQ(motech_conformance_scene(&report, &lights), MOTECH_ERR_CONTRACT);
        motech_conformance_init(&report, nullptr, nullptr);
        CHECK_EQ(motech_conformance_scene(&report, &instances), MOTECH_ERR_CONTRACT);
    }
}

static void check_scene(void) {
    MoTechSoftScene *soft = motech_soft_scene_create();
    CHECK(soft != nullptr);
    g_scene = motech_soft_scene_api(soft);
    MoTechSceneApi api = *g_scene;
    api.submit_light = lax_light;
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_scene(&report, &api), MOTECH_ERR_CONTRACT);
    check_scene_limits();
    motech_soft_scene_destroy(soft);
}

/*
 * Animation: the reference has no solvers, so two stand ins with none of their own take their
 * place. Both fail the same checks, and the one that takes a lost target must fail two more.
 */

static int strict_two_bone(void *self, MoTechSkeletonId id, const MoTechTwoBoneIk *ik,
                           MoTechTransform *pose, size_t joint_count) {
    (void)self;
    (void)id;
    (void)pose;
    (void)joint_count;
    return isfinite(ik->target.x) ? 0 : MOTECH_ERR_INVALID;
}

static int strict_aim(void *self, MoTechSkeletonId id, const MoTechAimIk *ik, MoTechTransform *pose,
                      size_t joint_count) {
    (void)self;
    (void)id;
    (void)pose;
    (void)joint_count;
    return isfinite(ik->target.x) ? 0 : MOTECH_ERR_INVALID;
}

static int lax_two_bone(void *self, MoTechSkeletonId id, const MoTechTwoBoneIk *ik,
                        MoTechTransform *pose, size_t joint_count) {
    (void)self;
    (void)id;
    (void)ik;
    (void)pose;
    (void)joint_count;
    return 0;
}

static int lax_aim(void *self, MoTechSkeletonId id, const MoTechAimIk *ik, MoTechTransform *pose,
                   size_t joint_count) {
    (void)self;
    (void)id;
    (void)ik;
    (void)pose;
    (void)joint_count;
    return 0;
}

static uint32_t animation_failures(const MoTechAnimationApi *api) {
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    (void)motech_conformance_animation(&report, api);
    return report.failed;
}

static void check_animation(void) {
    RefAnimation *ref = ref_animation_create();
    CHECK(ref != nullptr);
    MoTechAnimationApi api = {0};
    ref_animation_api(ref, &api);
    api.capabilities |= MOTECH_ANIMATION_CAP_IK;
    api.two_bone_ik = strict_two_bone;
    api.aim_ik = strict_aim;
    const uint32_t strict = animation_failures(&api);
    api.two_bone_ik = lax_two_bone;
    CHECK_EQ(animation_failures(&api), strict + 1u);
    api.two_bone_ik = strict_two_bone;
    api.aim_ik = lax_aim;
    CHECK_EQ(animation_failures(&api), strict + 1u);
    ref_animation_destroy(ref);
}

/** A broken plugin by the name that CTest passes. */
typedef struct Broken {
    const char *name;
    void (*check)(void);
} Broken;

int main(int argc, char **argv) {
    static const Broken broken[] = {{"net", check_net},
                                    {"gpu", check_gpu},
                                    {"impulse", check_impulse},
                                    {"move", check_move},
                                    {"render", check_render},
                                    {"scene", check_scene},
                                    {"animation", check_animation}};
    test_begin();
    bool known = false;
    for (size_t i = 0; argc == 2 && i < sizeof(broken) / sizeof(broken[0]); i++) {
        if (strcmp(argv[1], broken[i].name) == 0) {
            known = true;
            broken[i].check();
        }
    }
    CHECK(known);
    return test_finish();
}
