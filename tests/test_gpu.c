#include "check.h"
#include "motech/gpu.h"
#include "motech/plugin.h"

/* The parts of the GPU module that the conformance checks do not reach. */

static MoTechGpuSoft *g_soft;
static const MoTechGpuApi *g_api;
static int g_calls;
static int g_status;

static void done(void *user, int status) {
    (void)user;
    g_calls++;
    g_status = status;
}

static int replay(const MoTechGpuCommand *commands, size_t count) {
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), commands, count, nullptr, 0};
    return g_api->replay(g_api->self, &list);
}

static MoTechGpuCommand create(uint32_t name, int32_t width, int32_t height) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_CREATE_TARGET};
    c.as.target = (MoTechGpuTargetCommand){name, width, height, 1};
    return c;
}

static void test_table(void) {
    CHECK_EQ(motech_gpu_api_check(g_api), MOTECH_OK);
    CHECK_EQ(motech_gpu_api_check(nullptr), MOTECH_ERR_INVALID);
    MoTechGpuApi broken = *g_api;
    broken.forget = nullptr;
    CHECK_EQ(motech_gpu_api_check(&broken), MOTECH_ERR_CONTRACT);
    broken = *g_api;
    broken.table.struct_size--;
    CHECK_EQ(motech_gpu_api_check(&broken), MOTECH_ERR_CONTRACT);
    broken.table.abi_version = 0;
    CHECK_EQ(motech_gpu_api_check(&broken), MOTECH_ERR_VERSION);

    /* a device registers under its own kind */
    CHECK_STR(motech_plugin_kind_name(MOTECH_PLUGIN_GPU), "gpu");
    MoTechPluginRegistry *registry = motech_plugin_registry_create();
    MoTechPluginInfo info = {MOTECH_TABLE_HEADER(MoTechPluginInfo), MOTECH_PLUGIN_GPU,
                             (uint32_t)sizeof(MoTechGpuApi), "soft", g_api};
    CHECK_EQ(motech_plugin_register(registry, &info), MOTECH_OK);
    const MoTechPluginInfo *found = motech_plugin_find(registry, MOTECH_PLUGIN_GPU);
    CHECK(found && found->api == g_api);
    motech_plugin_registry_destroy(registry);
}

static void test_soft_lifecycle(void) {
    uint64_t ns = 0;
    CHECK(motech_gpu_soft_api(nullptr) == nullptr);
    motech_gpu_soft_destroy(nullptr);
    CHECK_EQ(motech_gpu_soft_set_output(nullptr, 1, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, 0, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->gpu_time(g_api->self, &ns), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(g_api->gpu_time(g_api->self, nullptr), MOTECH_ERR_INVALID);
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow)};
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_ERR_INVALID); /* no output size yet */
    CHECK(strstr(g_api->error(g_api->self), "output") != nullptr);
    CHECK_EQ(motech_gpu_soft_set_output(g_soft, 8, 8), MOTECH_OK);
    CHECK_EQ(g_api->show(g_api->self, &show), MOTECH_OK);
}

/* A surface past the memory of any machine is refused and leaves no name behind. */
static void test_no_memory(void) {
    MoTechGpuCommand big = create(1, INT32_MAX, INT32_MAX);
    CHECK_EQ(replay(&big, 1), MOTECH_ERR_NOMEM);
    CHECK_STR(g_api->error(g_api->self), "create target at index 0: no memory for the pixels");
    MoTechGpuCommand small = create(1, 2, 2);
    CHECK_EQ(replay(&small, 1), MOTECH_OK);
    big.kind = MOTECH_GPU_RESIZE_TARGET;
    CHECK_EQ(replay(&big, 1), MOTECH_ERR_NOMEM);
    /* the refused resize left the old target alone */
    uint32_t pixels[4] = {1, 1, 1, 1};
    MoTechGpuCommand read = {.kind = MOTECH_GPU_READBACK};
    read.as.readback = (MoTechGpuReadback){1, {0, 0, 2, 2}, pixels, 4, done, nullptr};
    CHECK_EQ(replay(&read, 1), MOTECH_OK);
    CHECK_EQ(g_calls, 1);
    CHECK_EQ(g_status, MOTECH_OK);
    CHECK_EQ(pixels[3], 0u);
}

/* Many names in any order are found again, and forget frees them all. */
static void test_names(void) {
    constexpr uint32_t count = 97;
    constexpr uint32_t stride = 31;
    g_api->forget(g_api->self);
    for (uint32_t i = 0; i < count; i++) {
        MoTechGpuCommand c = create(i * stride % count + 1, (int32_t)i + 1, 1);
        CHECK_EQ(replay(&c, 1), MOTECH_OK);
    }
    for (uint32_t i = 0; i < count; i += 2) {
        MoTechGpuCommand c = {.kind = MOTECH_GPU_DESTROY_TARGET};
        c.as.target.target = i + 1;
        CHECK_EQ(replay(&c, 1), MOTECH_OK);
        CHECK_EQ(replay(&c, 1), MOTECH_ERR_NOT_FOUND);
    }
    for (uint32_t i = 1; i < count; i += 2) {
        MoTechGpuCommand c = create(i + 1, 1, 1);
        CHECK_EQ(replay(&c, 1), MOTECH_ERR_EXISTS);
    }
    g_api->forget(g_api->self);
    MoTechGpuCommand c = create(2, 1, 1);
    CHECK_EQ(replay(&c, 1), MOTECH_OK);
}

int main(void) {
    test_begin();
    g_soft = motech_gpu_soft_create();
    CHECK(g_soft != nullptr);
    g_api = motech_gpu_soft_api(g_soft);
    test_table();
    test_soft_lifecycle();
    test_no_memory();
    test_names();
    motech_gpu_soft_destroy(g_soft);
    return test_finish();
}
