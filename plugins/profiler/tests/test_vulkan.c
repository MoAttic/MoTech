#include "motech_profiler.h"
#include "motech_profiler_vulkan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/*
 * The pass times on a real driver. CTest names the software driver of Mesa, so the test needs no
 * graphics card. Two passes fill a large and a small buffer, and a compute pipeline is made twice.
 * The argument is a folder to work in.
 */

static_assert(MOTECH_PROFILE == 1, "the pass times are a part of the seam");

enum { LARGE = 32 << 20, SMALL = 4096, HEARD_MAX = 16, FRAMES = 2, PASSES = 2 };
constexpr uint64_t NS_PER_SECOND = 1000000000;
constexpr uint64_t CLOCK_SLACK_NS = 1000000;

static int g_failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            (void)fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                  \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

/** Ends the test when something that it needs is not there. */
static void need(bool good, const char *what) {
    if (!good) {
        (void)fprintf(stderr, "no %s\n", what);
        exit(1);
    }
}
#define NEED_OK(call) need((call) == VK_SUCCESS, #call)

/** The device of the test. */
typedef struct Gpu {
    VkInstance instance;
    VkPhysicalDevice physical;
    VkDevice device;
    uint32_t family;
    VkQueue queue;
    VkCommandPool pool;
    VkCommandBuffer commands;
    VkBuffer buffer;
    VkDeviceMemory memory;
} Gpu;

/** Finds the software device. */
static void find_device(Gpu *gpu) {
    enum { DEVICES = 8 };
    VkPhysicalDevice all[DEVICES];
    uint32_t count = DEVICES;
    need(vkEnumeratePhysicalDevices(gpu->instance, &count, all) >= VK_SUCCESS, "Vulkan device");
    for (uint32_t i = 0; i < count; i++) {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(all[i], &properties);
        if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) {
            gpu->physical = all[i];
            (void)printf("device %s\n", properties.deviceName);
        }
    }
    need(gpu->physical != nullptr, "software Vulkan device");
}

/** Finds a queue family that computes. */
static uint32_t find_family(VkPhysicalDevice physical) {
    enum { FAMILIES = 8 };
    VkQueueFamilyProperties all[FAMILIES];
    uint32_t count = FAMILIES;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, all);
    for (uint32_t i = 0; i < count; i++) {
        if (all[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
            return i;
        }
    }
    need(false, "compute queue");
    return 0;
}

/** Makes the buffer that the passes fill. */
static void make_buffer(Gpu *gpu) {
    const VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                     .size = LARGE,
                                     .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    NEED_OK(vkCreateBuffer(gpu->device, &info, nullptr, &gpu->buffer));
    VkMemoryRequirements wants;
    vkGetBufferMemoryRequirements(gpu->device, gpu->buffer, &wants);
    uint32_t type = 0;
    while ((wants.memoryTypeBits >> type & 1u) == 0) {
        type++;
    }
    const VkMemoryAllocateInfo room = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                       .allocationSize = wants.size,
                                       .memoryTypeIndex = type};
    NEED_OK(vkAllocateMemory(gpu->device, &room, nullptr, &gpu->memory));
    NEED_OK(vkBindBufferMemory(gpu->device, gpu->buffer, gpu->memory, 0));
}

/** Opens the device with the clock of the CPU beside its own. */
static Gpu open_gpu(void) {
    Gpu gpu = {0};
    const VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                   .apiVersion = VK_API_VERSION_1_3};
    const VkInstanceCreateInfo instance = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                           .pApplicationInfo = &app};
    NEED_OK(vkCreateInstance(&instance, nullptr, &gpu.instance));
    find_device(&gpu);
    gpu.family = find_family(gpu.physical);
    static const float PRIORITY = 1.0f;
    static const char *const EXTENSIONS[] = {VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME};
    const VkDeviceQueueCreateInfo queue = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                           .queueFamilyIndex = gpu.family,
                                           .queueCount = 1,
                                           .pQueuePriorities = &PRIORITY};
    const VkDeviceCreateInfo device = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                                       .queueCreateInfoCount = 1,
                                       .pQueueCreateInfos = &queue,
                                       .enabledExtensionCount = 1,
                                       .ppEnabledExtensionNames = EXTENSIONS};
    NEED_OK(vkCreateDevice(gpu.physical, &device, nullptr, &gpu.device));
    vkGetDeviceQueue(gpu.device, gpu.family, 0, &gpu.queue);
    const VkCommandPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                          .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                          .queueFamilyIndex = gpu.family};
    NEED_OK(vkCreateCommandPool(gpu.device, &pool, nullptr, &gpu.pool));
    const VkCommandBufferAllocateInfo buffers = {.sType =
                                                     VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                                 .commandPool = gpu.pool,
                                                 .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                                 .commandBufferCount = 1};
    NEED_OK(vkAllocateCommandBuffers(gpu.device, &buffers, &gpu.commands));
    make_buffer(&gpu);
    return gpu;
}

/** Closes the device. */
static void close_gpu(const Gpu *gpu) {
    vkDestroyBuffer(gpu->device, gpu->buffer, nullptr);
    vkFreeMemory(gpu->device, gpu->memory, nullptr);
    vkDestroyCommandPool(gpu->device, gpu->pool, nullptr);
    vkDestroyDevice(gpu->device, nullptr);
    vkDestroyInstance(gpu->instance, nullptr);
}

/** The timer configuration of the device. */
static MoTechVulkanPassesConfig config_of(const Gpu *gpu) {
    return (MoTechVulkanPassesConfig){.table = MOTECH_TABLE_HEADER(MoTechVulkanPassesConfig),
                                      .loader = vkGetInstanceProcAddr,
                                      .instance = gpu->instance,
                                      .physical_device = gpu->physical,
                                      .device = gpu->device,
                                      .queue_family = gpu->family,
                                      .frames = FRAMES,
                                      .passes = PASSES,
                                      .calibrated = true};
}

/** Draws one frame of two passes and waits for the GPU. Gives what the timer said at its start. */
static int draw_frame(const Gpu *gpu, MoTechVulkanPasses *passes) {
    const VkCommandBufferBeginInfo once = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                           .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    NEED_OK(vkBeginCommandBuffer(gpu->commands, &once));
    const int rc = motech_vulkan_passes_frame(passes, gpu->commands);
    MOTECH_VULKAN_PASS_BEGIN(passes, gpu->commands, large, "Large Fill");
    vkCmdFillBuffer(gpu->commands, gpu->buffer, 0, LARGE, 1);
    MOTECH_VULKAN_PASS_END(passes, gpu->commands, large);
    MOTECH_VULKAN_PASS_BEGIN(passes, gpu->commands, small, "Small Fill");
    vkCmdFillBuffer(gpu->commands, gpu->buffer, 0, SMALL, 2);
    MOTECH_VULKAN_PASS_END(passes, gpu->commands, small);
    NEED_OK(vkEndCommandBuffer(gpu->commands));
    const VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                                 .commandBufferCount = 1,
                                 .pCommandBuffers = &gpu->commands};
    NEED_OK(vkQueueSubmit(gpu->queue, 1, &submit, VK_NULL_HANDLE));
    NEED_OK(vkQueueWaitIdle(gpu->queue));
    return rc;
}

/** What the fake profiler heard. */
typedef struct Heard {
    const char *names[HEARD_MAX];
    uint64_t starts[HEARD_MAX], times[HEARD_MAX];
    size_t passes;
    uint64_t gpu_ns;
} Heard;

static Heard g_heard;

static void hear_pass([[maybe_unused]] void *self, const MoTechProfileSite *site, uint64_t start_ns,
                      uint64_t ns) {
    need(g_heard.passes < HEARD_MAX, "room for a pass");
    g_heard.names[g_heard.passes] = site->name;
    g_heard.starts[g_heard.passes] = start_ns;
    g_heard.times[g_heard.passes] = ns;
    g_heard.passes++;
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

/** The clock that the passes are put on. */
static uint64_t cpu_now([[maybe_unused]] void *self) {
    struct timespec now;
    need(clock_gettime(CLOCK_MONOTONIC, &now) == 0, "clock");
    return (uint64_t)now.tv_sec * NS_PER_SECOND + (uint64_t)now.tv_nsec;
}

static const MoTechProfilerApi HEARING = {.table = MOTECH_TABLE_HEADER(MoTechProfilerApi),
                                          .zone_begin = hear_site,
                                          .zone_end = hear_site,
                                          .count = hear_count,
                                          .arena = hear_arena,
                                          .gpu_time = hear_gpu_time,
                                          .frame_end = hear_frame_end,
                                          .stack = hear_address,
                                          .now = cpu_now,
                                          .send = hear_address,
                                          .take = hear_take,
                                          .gpu_pass = hear_pass};

static void test_refusals(const Gpu *gpu) {
    MoTechVulkanPasses *passes = nullptr;
    const MoTechVulkanPassesConfig good = config_of(gpu);
    MoTechVulkanPassesConfig bad = good;
    CHECK(motech_vulkan_passes_create(nullptr, &passes) == MOTECH_ERR_INVALID);
    CHECK(motech_vulkan_passes_create(&good, nullptr) == MOTECH_ERR_INVALID);
    bad.table.abi_version = 0;
    CHECK(motech_vulkan_passes_create(&bad, &passes) == MOTECH_ERR_VERSION);
    bad = good;
    bad.loader = nullptr;
    CHECK(motech_vulkan_passes_create(&bad, &passes) == MOTECH_ERR_INVALID);
    bad = good;
    bad.frames = 0;
    CHECK(motech_vulkan_passes_create(&bad, &passes) == MOTECH_ERR_INVALID);
    bad = good;
    bad.passes = 0;
    CHECK(motech_vulkan_passes_create(&bad, &passes) == MOTECH_ERR_INVALID);
    bad = good;
    bad.queue_family = UINT32_MAX;
    CHECK(motech_vulkan_passes_create(&bad, &passes) == MOTECH_ERR_UNSUPPORTED);
    CHECK(passes == nullptr);
    CHECK(motech_vulkan_passes_frame(nullptr, gpu->commands) == MOTECH_ERR_INVALID);
    CHECK(motech_vulkan_passes_collect(nullptr) == MOTECH_ERR_INVALID);
    motech_vulkan_passes_destroy(nullptr);
}

/** Each pass has a time, and its place on the clock of the CPU is inside the frame that drew it. */
static void test_times(const Gpu *gpu) {
    const MoTechVulkanPassesConfig config = config_of(gpu);
    MoTechVulkanPasses *passes = nullptr;
    CHECK(motech_profile_bind(&HEARING) == MOTECH_OK);
    CHECK(motech_vulkan_passes_create(&config, &passes) == MOTECH_OK);
    need(passes != nullptr, "timer");
    const uint64_t before = cpu_now(nullptr);
    CHECK(draw_frame(gpu, passes) == MOTECH_OK);
    const uint64_t after = cpu_now(nullptr);
    CHECK(g_heard.passes == 0); /* no frame waits for the GPU, so none reports itself */
    CHECK(draw_frame(gpu, passes) == MOTECH_OK);
    CHECK(g_heard.passes == 0);
    CHECK(draw_frame(gpu, passes) == MOTECH_OK); /* takes the place of the first */
    CHECK(g_heard.passes == PASSES);
    CHECK(strcmp(g_heard.names[0], "Large Fill") == 0 &&
          strcmp(g_heard.names[1], "Small Fill") == 0);
    CHECK(g_heard.times[0] > 0 && g_heard.times[0] > g_heard.times[1]);
    CHECK(g_heard.starts[0] + CLOCK_SLACK_NS >= before);
    CHECK(g_heard.starts[1] + g_heard.times[1] <= after + CLOCK_SLACK_NS);
    CHECK(g_heard.starts[1] + CLOCK_SLACK_NS >= g_heard.starts[0] + g_heard.times[0]);
    CHECK(g_heard.gpu_ns >= g_heard.times[0] + g_heard.times[1]);
    (void)printf("Large Fill %.3f ms, Small Fill %.3f ms, frame %.3f ms\n",
                 (double)g_heard.times[0] / 1e6, (double)g_heard.times[1] / 1e6,
                 (double)g_heard.gpu_ns / 1e6);
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == 3 * PASSES);
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == 3 * PASSES);
    motech_vulkan_passes_destroy(passes);
    CHECK(motech_profile_unbind(&HEARING) == MOTECH_OK);
}

/** A pass without room is lost alone and said once, and one without a shared clock has no place. */
static void test_full_and_uncalibrated(const Gpu *gpu) {
    MoTechVulkanPassesConfig config = config_of(gpu);
    config.passes = 1;
    config.calibrated = false;
    MoTechVulkanPasses *passes = nullptr;
    g_heard = (Heard){0};
    CHECK(motech_profile_bind(&HEARING) == MOTECH_OK);
    CHECK(motech_vulkan_passes_create(&config, &passes) == MOTECH_OK);
    need(passes != nullptr, "timer");
    CHECK(draw_frame(gpu, passes) == MOTECH_OK);
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_ERR_FULL);
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_OK);
    CHECK(g_heard.passes == 1 && g_heard.times[0] > 0 && g_heard.starts[0] == 0);
    motech_vulkan_passes_destroy(passes);
    CHECK(motech_profile_unbind(&HEARING) == MOTECH_OK);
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

/** Makes one compute pipeline through a cache, inside the compile hook. */
static void compile_pipeline(const Gpu *gpu, VkPipelineCache cache) {
    /* void main() {} in SPIR-V */
    static const uint32_t CODE[] = {
        0x07230203, 0x00010000, 0, 5,          0,         0x00020011, 1,          0x0003000e, 0, 1,
        0x0005000f, 5,          1, 0x6e69616d, 0,         0x00060010, 1,          17,         1, 1,
        1,          0x00020013, 2, 0x00030021, 3,         2,          0x00050036, 2,          1, 0,
        3,          0x000200f8, 4, 0x000100fd, 0x00010038};
    const VkShaderModuleCreateInfo code = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                           .codeSize = sizeof CODE,
                                           .pCode = CODE};
    const VkPipelineLayoutCreateInfo empty = {.sType =
                                                  VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkShaderModule module;
    VkPipelineLayout layout;
    VkPipeline pipeline;
    NEED_OK(vkCreateShaderModule(gpu->device, &code, nullptr, &module));
    NEED_OK(vkCreatePipelineLayout(gpu->device, &empty, nullptr, &layout));
    VkPipelineCreationFeedback feedback = {0};
    VkPipelineCreationFeedback stage = {0};
    const VkPipelineCreationFeedbackCreateInfo ask = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO,
        .pPipelineCreationFeedback = &feedback,
        .pipelineStageCreationFeedbackCount = 1,
        .pPipelineStageCreationFeedbacks = &stage};
    const VkComputePipelineCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .pNext = &ask,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                  .module = module,
                  .pName = "main"},
        .layout = layout};
    MOTECH_PROFILE_COMPILE_BEGIN(compile_zone, "Pipeline Compile", MOTECH_PROFILE_TAG_GPU);
    NEED_OK(vkCreateComputePipelines(gpu->device, cache, 1, &info, nullptr, &pipeline));
    MOTECH_PROFILE_COMPILE_END(compile_zone,
                               MOTECH_PROFILE_PIPELINE | motech_vulkan_compile_bits(&feedback));
    (void)printf("pipeline feedback flags 0x%x\n", (unsigned)feedback.flags);
    vkDestroyPipeline(gpu->device, pipeline, nullptr);
    vkDestroyPipelineLayout(gpu->device, layout, nullptr);
    vkDestroyShaderModule(gpu->device, module, nullptr);
}

/** Reads a file of a run. */
static char *read_file(const char *folder, const char *name) {
    enum { ROOM = 1 << 20 };
    char path[4096];
    const int length = snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *file = length > 0 && (size_t)length < sizeof path ? fopen(path, "r") : nullptr;
    char *text = (char *)calloc(ROOM, 1);
    need(file && text, path);
    CHECK(fread(text, 1, ROOM - 1, file) > 0);
    CHECK(fclose(file) == 0);
    return text;
}

/** The plugin writes the passes and the compiles of a real device into every file. */
static void test_run(const Gpu *gpu, const char *parent) {
    char folder[2048];
    const int length = snprintf(folder, sizeof folder, "%s/vulkan-XXXXXX", parent);
    need(length > 0 && (size_t)length < sizeof folder && mkdtemp(folder) != nullptr, "folder");
    const MoTechProfilerConfig config = {.table = MOTECH_TABLE_HEADER(MoTechProfilerConfig),
                                         .product = "test",
                                         .commit = "0123abc",
                                         .out_dir = folder,
                                         .budget_ns = NS_PER_SECOND,
                                         .verbosity = MOTECH_PROFILER_DETAILED,
                                         .threads = 32,
                                         .spans = 4096,
                                         .allocations = 1 << 16,
                                         .calls = 4096,
                                         .call_min_ns = 1,
                                         .trace_frames = 1};
    const MoTechVulkanPassesConfig timer = config_of(gpu);
    MoTechProfiler *run = nullptr;
    MoTechVulkanPasses *passes = nullptr;
    VkPipelineCache cache;
    const VkPipelineCacheCreateInfo fresh = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    CHECK(motech_profiler_create(&config, &run) == MOTECH_OK);
    CHECK(motech_profile_bind(motech_profiler_api(run)) == MOTECH_OK);
    CHECK(motech_vulkan_passes_create(&timer, &passes) == MOTECH_OK);
    need(passes != nullptr, "timer");
    NEED_OK(vkCreatePipelineCache(gpu->device, &fresh, nullptr, &cache));
    compile_pipeline(gpu, cache);
    compile_pipeline(gpu, cache);
    CHECK(draw_frame(gpu, passes) == MOTECH_OK);
    CHECK(motech_vulkan_passes_collect(passes) == MOTECH_OK);
    MOTECH_PROFILE_FRAME_END();
    vkDestroyPipelineCache(gpu->device, cache, nullptr);
    motech_vulkan_passes_destroy(passes);
    CHECK(motech_profile_unbind(motech_profiler_api(run)) == MOTECH_OK);
    CHECK(motech_profiler_close(run) == MOTECH_OK);

    char *calls = read_file(folder, "calls.txt");
    const char *compiles = strstr(calls, "\nCompiles of 2 pipelines and 0 shaders\n");
    const char *shown = strstr(calls, "\nPasses of the GPU\n");
    CHECK(compiles != nullptr && shown != nullptr);
    CHECK(shown && strstr(shown, "  Large Fill [gpu]\n") && strstr(shown, "  Small Fill [gpu]\n"));
    (void)fputs(compiles ? compiles : calls, stdout);
    free(calls);
    char *trace = read_file(folder, "trace.json");
    CHECK(strstr(trace, "{\"name\":\"Large Fill\",\"cat\":\"gpu\",\"ph\":\"X\"") != nullptr);
    CHECK(strstr(trace, "\"args\":{\"name\":\"GPU\"}}") != nullptr);
    free(trace);
    char *lines = read_file(folder, "spans.jsonl");
    CHECK(strstr(lines, "\"Source\":\"GpuPass\",\"Action\":\"Small Fill\"") != nullptr);
    CHECK(strstr(lines, "{\"Kind\":\"GpuPass\",") != nullptr);
    free(lines);
}

int main(int argc, char **argv) {
    if (argc != 2) {
        (void)fprintf(stderr, "usage: %s folder\n", argv[0]);
        return 2;
    }
    const Gpu gpu = open_gpu();
    test_refusals(&gpu);
    test_times(&gpu);
    test_full_and_uncalibrated(&gpu);
    test_compile_bits();
    test_run(&gpu, argv[1]);
    close_gpu(&gpu);
    if (g_failures != 0) {
        (void)fprintf(stderr, "%d check(s) failed\n", g_failures);
    }
    return g_failures != 0;
}
