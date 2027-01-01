#include "motech_profiler_vulkan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * The pass times on a driver that the test plays, so each tick is exact. check/vulkan_check.c runs
 * the same code on a real one.
 */

static_assert(MOTECH_PROFILE == 1, "the pass times are a part of the seam");

enum { FRAMES = 2, PASSES = 2, ENDS = 2, QUERIES = FRAMES * PASSES * ENDS, HEARD_MAX = 8 };
constexpr float NS_PER_TICK = 2.0f;

static int g_failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            (void)fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                  \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

/** The driver of the test. */
typedef struct Driver {
    uint64_t tick, cpu_ns;
    uint64_t queries[QUERIES];
    bool ready[QUERIES];
    bool stalled; /* the GPU has not reached the timestamps */
    uint32_t valid_bits;
    uint32_t pools;
    VkResult pool_result;
    const char *missing; /* a function that the driver lacks */
} Driver;

static Driver g_driver;
static int g_handle; /* what every handle of the test points to */

/** What the profiler of the test heard. */
typedef struct Heard {
    const MoTechProfileSite *sites[HEARD_MAX];
    uint64_t starts[HEARD_MAX], times[HEARD_MAX];
    size_t passes;
    uint64_t gpu_ns;
} Heard;

static Heard g_heard;

static VKAPI_ATTR void VKAPI_CALL fake_properties([[maybe_unused]] VkPhysicalDevice physical,
                                                  VkPhysicalDeviceProperties *out) {
    *out = (VkPhysicalDeviceProperties){.limits = {.timestampPeriod = NS_PER_TICK}};
}

static VKAPI_ATTR void VKAPI_CALL fake_families([[maybe_unused]] VkPhysicalDevice physical,
                                                uint32_t *count, VkQueueFamilyProperties *out) {
    *count = 1;
    if (out) {
        out[0] = (VkQueueFamilyProperties){.timestampValidBits = g_driver.valid_bits};
    }
}

static VKAPI_ATTR VkResult VKAPI_CALL
fake_create_pool([[maybe_unused]] VkDevice device, const VkQueryPoolCreateInfo *info,
                 [[maybe_unused]] const VkAllocationCallbacks *allocator, VkQueryPool *out) {
    CHECK(info->queryType == VK_QUERY_TYPE_TIMESTAMP && info->queryCount <= QUERIES);
    if (g_driver.pool_result == VK_SUCCESS) {
        *out = (VkQueryPool)(uintptr_t)&g_handle;
        g_driver.pools++;
    }
    return g_driver.pool_result;
}

static VKAPI_ATTR void VKAPI_CALL
fake_destroy_pool([[maybe_unused]] VkDevice device, [[maybe_unused]] VkQueryPool pool,
                  [[maybe_unused]] const VkAllocationCallbacks *allocator) {
    g_driver.pools--;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_results([[maybe_unused]] VkDevice device,
                                                   [[maybe_unused]] VkQueryPool pool,
                                                   uint32_t first, uint32_t count, size_t bytes,
                                                   void *out, VkDeviceSize stride,
                                                   VkQueryResultFlags flags) {
    CHECK(first + count <= QUERIES && bytes == count * sizeof(uint64_t));
    CHECK(stride == sizeof(uint64_t) && flags == VK_QUERY_RESULT_64_BIT); /* it never waits */
    for (uint32_t i = first; i < first + count && i < QUERIES; i++) {
        if (g_driver.stalled || !g_driver.ready[i]) {
            return VK_NOT_READY;
        }
    }
    memcpy(out, &g_driver.queries[first % QUERIES], bytes);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL fake_reset([[maybe_unused]] VkCommandBuffer commands,
                                             [[maybe_unused]] VkQueryPool pool, uint32_t first,
                                             uint32_t count) {
    for (uint32_t i = first; i < first + count && i < QUERIES; i++) {
        g_driver.ready[i] = false;
    }
}

static VKAPI_ATTR void VKAPI_CALL fake_write([[maybe_unused]] VkCommandBuffer commands,
                                             VkPipelineStageFlagBits stage,
                                             [[maybe_unused]] VkQueryPool pool, uint32_t query) {
    CHECK(query < QUERIES && !g_driver.ready[query % QUERIES]);
    CHECK(stage == (query % ENDS == 0 ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
                                      : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT));
    g_driver.queries[query % QUERIES] = g_driver.tick;
    g_driver.ready[query % QUERIES] = true;
}

static VKAPI_ATTR VkResult VKAPI_CALL fake_calibrate([[maybe_unused]] VkDevice device,
                                                     uint32_t count,
                                                     const VkCalibratedTimestampInfoEXT *infos,
                                                     uint64_t *times, uint64_t *deviation) {
    CHECK(count == 2 && infos[0].timeDomain == VK_TIME_DOMAIN_DEVICE_EXT &&
          infos[1].timeDomain == VK_TIME_DOMAIN_CLOCK_MONOTONIC_EXT);
    times[0] = g_driver.tick;
    times[1] = g_driver.cpu_ns;
    *deviation = 0;
    return VK_SUCCESS;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_device_loader(VkDevice device,
                                                                   const char *name);

/** One function of the driver. */
typedef struct Entry {
    const char *name;
    PFN_vkVoidFunction function;
} Entry;

/** Finds a function of the driver, unless the test took it away. */
static PFN_vkVoidFunction find(const char *name) {
    static const Entry ENTRIES[] = {
        {"vkGetDeviceProcAddr", (PFN_vkVoidFunction)fake_device_loader},
        {"vkGetPhysicalDeviceProperties", (PFN_vkVoidFunction)fake_properties},
        {"vkGetPhysicalDeviceQueueFamilyProperties", (PFN_vkVoidFunction)fake_families},
        {"vkCreateQueryPool", (PFN_vkVoidFunction)fake_create_pool},
        {"vkDestroyQueryPool", (PFN_vkVoidFunction)fake_destroy_pool},
        {"vkGetQueryPoolResults", (PFN_vkVoidFunction)fake_results},
        {"vkCmdResetQueryPool", (PFN_vkVoidFunction)fake_reset},
        {"vkCmdWriteTimestamp", (PFN_vkVoidFunction)fake_write},
        {"vkGetCalibratedTimestampsKHR", (PFN_vkVoidFunction)fake_calibrate}};
    if (g_driver.missing && strcmp(name, g_driver.missing) == 0) {
        return nullptr;
    }
    for (size_t i = 0; i < sizeof ENTRIES / sizeof ENTRIES[0]; i++) {
        if (strcmp(name, ENTRIES[i].name) == 0) {
            return ENTRIES[i].function;
        }
    }
    return nullptr;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_device_loader([[maybe_unused]] VkDevice device,
                                                                   const char *name) {
    return find(name);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_loader([[maybe_unused]] VkInstance instance,
                                                            const char *name) {
    return find(name);
}

static void hear_pass([[maybe_unused]] void *self, const MoTechProfileSite *site, uint64_t start_ns,
                      uint64_t ns) {
    const size_t at = g_heard.passes++ % HEARD_MAX;
    g_heard.sites[at] = site;
    g_heard.starts[at] = start_ns;
    g_heard.times[at] = ns;
}

static void hear_gpu_time([[maybe_unused]] void *self, uint64_t ns) {
    g_heard.gpu_ns = ns;
}

static void hear_site([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site) {
}

static void hear_count([[maybe_unused]] void *self, [[maybe_unused]] uint32_t counter,
                       [[maybe_unused]] uint64_t amount) {
}

static void hear_arena([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site,
                       [[maybe_unused]] uint64_t used, [[maybe_unused]] uint64_t capacity) {
}

static void hear_frame_end([[maybe_unused]] void *self) {
}

static void hear_address([[maybe_unused]] void *self, [[maybe_unused]] const void *address) {
}

static void hear_take([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site,
                      [[maybe_unused]] const void *key) {
}

static uint64_t hear_now([[maybe_unused]] void *self) {
    return g_driver.cpu_ns;
}

static const MoTechProfilerApi HEARING = {.table = MOTECH_TABLE_HEADER(MoTechProfilerApi),
                                          .zone_begin = hear_site,
                                          .zone_end = hear_site,
                                          .count = hear_count,
                                          .arena = hear_arena,
                                          .gpu_time = hear_gpu_time,
                                          .frame_end = hear_frame_end,
                                          .stack = hear_address,
                                          .now = hear_now,
                                          .send = hear_address,
                                          .take = hear_take,
                                          .gpu_pass = hear_pass};

static const VkCommandBuffer COMMANDS = (VkCommandBuffer)(void *)&g_handle;

/** A fresh driver and the configuration of a timer on it. */
static MoTechVulkanPassesConfig fresh(void) {
    g_driver = (Driver){.tick = 1000, .cpu_ns = 50000, .valid_bits = 64};
    g_heard = (Heard){0};
    return (MoTechVulkanPassesConfig){.table = MOTECH_TABLE_HEADER(MoTechVulkanPassesConfig),
                                      .loader = fake_loader,
                                      .instance = (VkInstance)(void *)&g_handle,
                                      .physical_device = (VkPhysicalDevice)(void *)&g_handle,
                                      .device = (VkDevice)(void *)&g_handle,
                                      .frames = FRAMES,
                                      .passes = PASSES,
                                      .calibrated = true};
}

/** Makes a timer, or ends the test. */
static MoTechVulkanPasses *open_timer(const MoTechVulkanPassesConfig *config) {
    MoTechVulkanPasses *passes = nullptr;
    if (motech_vulkan_passes_create(config, &passes) != MOTECH_OK) {
        (void)fprintf(stderr, "no timer\n");
        exit(1);
    }
    return passes;
}

/** Lets the GPU work for some ticks, and the clock of the CPU goes along. */
static void work(uint64_t ticks) {
    g_driver.tick += ticks;
    g_driver.cpu_ns += ticks * (uint64_t)NS_PER_TICK;
}

/** Draws a frame: 10 ticks of shadows, a gap of 5 and 20 ticks of the world. */
static int draw_frame(MoTechVulkanPasses *passes) {
    const int rc = motech_vulkan_passes_frame(passes, COMMANDS);
    MOTECH_VULKAN_PASS_BEGIN(passes, COMMANDS, shadows, "Shadow Draw");
    work(10);
    MOTECH_VULKAN_PASS_END(passes, COMMANDS, shadows);
    work(5);
    MOTECH_VULKAN_PASS_BEGIN(passes, COMMANDS, world, "World Draw");
    work(20);
    MOTECH_VULKAN_PASS_END(passes, COMMANDS, world);
    return rc;
}

/** A refused timer leaves out unchanged and no query pool behind. */
static void check_refused(const MoTechVulkanPassesConfig *config, int wanted) {
    MoTechVulkanPasses *passes = nullptr;
    CHECK(motech_vulkan_passes_create(config, &passes) == wanted);
    CHECK(passes == nullptr && g_driver.pools == 0);
}

static void test_refusals(void) {
    MoTechVulkanPassesConfig bad = fresh();
    CHECK(motech_vulkan_passes_create(&bad, nullptr) == MOTECH_ERR_INVALID);
    check_refused(nullptr, MOTECH_ERR_INVALID);
    bad.table.abi_version = 0;
    check_refused(&bad, MOTECH_ERR_VERSION);
    bad = fresh();
    bad.loader = nullptr;
    check_refused(&bad, MOTECH_ERR_INVALID);
    bad = fresh();
    bad.frames = 0;
    check_refused(&bad, MOTECH_ERR_INVALID);
    bad = fresh();
    bad.passes = 0;
    check_refused(&bad, MOTECH_ERR_INVALID);
    bad = fresh();
    bad.queue_family = 1;
    check_refused(&bad, MOTECH_ERR_UNSUPPORTED);
    bad = fresh();
    g_driver.valid_bits = 0;
    check_refused(&bad, MOTECH_ERR_UNSUPPORTED);
    bad = fresh();
    g_driver.missing = "vkCmdWriteTimestamp";
    check_refused(&bad, MOTECH_ERR_CONTRACT);
    bad = fresh();
    g_driver.missing = "vkGetCalibratedTimestampsKHR";
    check_refused(&bad, MOTECH_ERR_CONTRACT);
    bad = fresh();
    g_driver.pool_result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    check_refused(&bad, MOTECH_ERR_IO);
    CHECK(motech_vulkan_passes_frame(nullptr, COMMANDS) == MOTECH_ERR_INVALID);
    CHECK(motech_vulkan_passes_collect(nullptr) == MOTECH_ERR_INVALID);
    motech_vulkan_passes_destroy(nullptr);
}

/** A frame reports when its place is used again, with exact times on the clock of the CPU. */
static void test_times(void) {
    const MoTechVulkanPassesConfig config = fresh();
    MoTechVulkanPasses *passes = open_timer(&config);
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(g_heard.passes == 0);
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(g_heard.passes == PASSES);
    CHECK(strcmp(g_heard.sites[0]->name, "Shadow Draw") == 0);
    CHECK(strcmp(g_heard.sites[1]->name, "World Draw") == 0);
    CHECK(g_heard.starts[0] == 50000 && g_heard.times[0] == 20);
    CHECK(g_heard.starts[1] == 50030 && g_heard.times[1] == 40);
    CHECK(g_heard.gpu_ns == 70);
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == FRAMES * PASSES + PASSES);
    CHECK(g_heard.starts[2] == 50070 && g_heard.starts[4] == 50140); /* the oldest frame first */
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == FRAMES * PASSES + PASSES);
    motech_vulkan_passes_destroy(passes);
    CHECK(g_driver.pools == 0);
}

/** A counter of few bits that wraps inside a pass still gives the time of the pass. */
static void test_wrap(void) {
    const MoTechVulkanPassesConfig config = fresh();
    g_driver.valid_bits = 36;
    g_driver.tick = (UINT64_C(1) << 36) - 4;
    MoTechVulkanPasses *passes = open_timer(&config);
    CHECK(motech_vulkan_passes_frame(passes, COMMANDS) == MOTECH_OK);
    MOTECH_VULKAN_PASS_BEGIN(passes, COMMANDS, wrapped, "World Draw");
    g_driver.tick = 6; /* ten ticks later */
    g_driver.cpu_ns += 20;
    MOTECH_VULKAN_PASS_END(passes, COMMANDS, wrapped);
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == 1 && g_heard.times[0] == 20 && g_heard.starts[0] == 50000);
    motech_vulkan_passes_destroy(passes);
}

/** A frame that the GPU has not finished is lost and said, and the next ones go on. */
static void test_unfinished(void) {
    const MoTechVulkanPassesConfig config = fresh();
    MoTechVulkanPasses *passes = open_timer(&config);
    CHECK(draw_frame(passes) == MOTECH_OK);
    g_driver.stalled = true;
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_ERR_CONTRACT);
    CHECK(g_heard.passes == 0);
    g_driver.stalled = false;
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == PASSES);
    motech_vulkan_passes_destroy(passes);
}

/** A pass without room is lost alone and said once, and one without a shared clock has no place. */
static void test_full_and_uncalibrated(void) {
    MoTechVulkanPassesConfig config = fresh();
    config.passes = 1;
    config.calibrated = false;
    MoTechVulkanPasses *passes = open_timer(&config);
    CHECK(draw_frame(passes) == MOTECH_OK);
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_ERR_FULL);
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == 1 && g_heard.times[0] == 20 && g_heard.starts[0] == 0);
    motech_vulkan_passes_destroy(passes);
}

/** Only a proven hit in the cache of the application is warm. */
static void test_compile_bits(void) {
    const VkPipelineCreationFeedbackFlags valid = VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT;
    const VkPipelineCreationFeedbackFlags hit =
        VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT;
    const VkPipelineCreationFeedback warm = {.flags = valid | hit};
    const VkPipelineCreationFeedback cold = {.flags = valid};
    const VkPipelineCreationFeedback unknown = {.flags = hit};
    CHECK(motech_vulkan_compile_bits(&warm) == MOTECH_PROFILE_WARM);
    CHECK(motech_vulkan_compile_bits(&cold) == 0);
    CHECK(motech_vulkan_compile_bits(&unknown) == 0);
    CHECK(motech_vulkan_compile_bits(nullptr) == 0);
}

int main(void) {
    CHECK(motech_profile_bind(&HEARING) == MOTECH_OK);
    test_refusals();
    test_times();
    test_wrap();
    test_unfinished();
    test_full_and_uncalibrated();
    test_compile_bits();
    CHECK(motech_profile_unbind(&HEARING) == MOTECH_OK);
    if (g_failures != 0) {
        (void)fprintf(stderr, "%d check(s) failed\n", g_failures);
    }
    return g_failures != 0;
}
