#include "motech_profiler_vulkan.h"

/*
 * The times of the passes of a Vulkan device. Each frame in flight owns a part of one query pool,
 * so a frame reads the results of the one whose part it takes and never waits for the GPU.
 */

#if MOTECH_PROFILE

#include <stdlib.h>

/** The timestamps of a pass: its start and its end. */
enum { ENDS = 2 };
constexpr uint32_t TICK_BITS = 64;

/** The functions of the driver that the timer calls. */
typedef struct Driver {
    PFN_vkCreateQueryPool create_pool;
    PFN_vkDestroyQueryPool destroy_pool;
    PFN_vkGetQueryPoolResults get_results;
    PFN_vkCmdResetQueryPool reset_queries;
    PFN_vkCmdWriteTimestamp write_timestamp;
    PFN_vkGetCalibratedTimestampsEXT calibrate; /* null for a device without it */
} Driver;

/** The passes of one frame. */
typedef struct Frame {
    uint32_t count;
    const MoTechProfileSite **sites;
} Frame;

/** The timer of one device. */
struct MoTechVulkanPasses {
    Driver driver;
    VkDevice device;
    VkQueryPool pool;
    double ns_per_tick;
    uint64_t tick_mask; /* the bits that the queue writes */
    uint32_t frames, passes;
    uint32_t frame; /* the one that records */
    bool lost;      /* a pass found no room */
    Frame *in_flight;
    const MoTechProfileSite **sites; /* of every frame */
    uint64_t *ticks;                 /* of one frame */
};

/** One moment on both clocks. */
typedef struct Moment {
    uint64_t ticks, ns;
    bool known;
} Moment;

/** Gives the bits of a timestamp that a queue family writes, 0 for a family without them. */
static uint32_t timestamp_bits(const MoTechVulkanPassesConfig *c) {
    const PFN_vkGetPhysicalDeviceQueueFamilyProperties get =
        (PFN_vkGetPhysicalDeviceQueueFamilyProperties)c->loader(
            c->instance, "vkGetPhysicalDeviceQueueFamilyProperties");
    uint32_t count = 0;
    if (!get) {
        return 0;
    }
    get(c->physical_device, &count, nullptr);
    VkQueueFamilyProperties *families =
        (VkQueueFamilyProperties *)calloc((size_t)count + 1, sizeof(VkQueueFamilyProperties));
    uint32_t bits = 0;
    if (families) {
        get(c->physical_device, &count, families);
        bits = c->queue_family < count ? families[c->queue_family].timestampValidBits : 0;
    }
    free(families);
    return bits;
}

/** Finds the functions of the driver. False when one is missing that the configuration needs. */
static bool load(Driver *driver, const MoTechVulkanPassesConfig *c) {
    const PFN_vkGetDeviceProcAddr get =
        (PFN_vkGetDeviceProcAddr)c->loader(c->instance, "vkGetDeviceProcAddr");
    if (!get) {
        return false;
    }
    VkDevice device = c->device;
    driver->create_pool = (PFN_vkCreateQueryPool)get(device, "vkCreateQueryPool");
    driver->destroy_pool = (PFN_vkDestroyQueryPool)get(device, "vkDestroyQueryPool");
    driver->get_results = (PFN_vkGetQueryPoolResults)get(device, "vkGetQueryPoolResults");
    driver->reset_queries = (PFN_vkCmdResetQueryPool)get(device, "vkCmdResetQueryPool");
    driver->write_timestamp = (PFN_vkCmdWriteTimestamp)get(device, "vkCmdWriteTimestamp");
    if (c->calibrated) { /* the two extensions are one function under two names */
        PFN_vkVoidFunction found = get(device, "vkGetCalibratedTimestampsEXT");
        found = found ? found : get(device, "vkGetCalibratedTimestampsKHR");
        driver->calibrate = (PFN_vkGetCalibratedTimestampsEXT)found;
    }
    const bool pool = driver->create_pool && driver->destroy_pool && driver->get_results;
    const bool commands = driver->reset_queries && driver->write_timestamp;
    const bool clocks = driver->calibrate || !c->calibrated;
    return pool && commands && clocks;
}

/** Checks the fields of a configuration. */
static int check_config(const MoTechVulkanPassesConfig *c) {
    if (!c) {
        return MOTECH_ERR_INVALID;
    }
    const int rc = motech_table_check(
        &c->table, MOTECH_TABLE_BYTES_THROUGH(MoTechVulkanPassesConfig, calibrated));
    if (rc != MOTECH_OK) {
        return rc;
    }
    const bool host = c->loader && c->instance;
    const bool device = c->physical_device && c->device;
    const bool sizes = c->frames > 0 && c->passes > 0;
    return host && device && sizes ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** Reserves the names and the results of every pass in flight. */
static bool reserve(MoTechVulkanPasses *p) {
    p->in_flight = (Frame *)calloc(p->frames, sizeof(Frame));
    p->sites = (const MoTechProfileSite **)calloc((size_t)p->frames * p->passes, sizeof *p->sites);
    p->ticks = (uint64_t *)calloc((size_t)p->passes * ENDS, sizeof(uint64_t));
    if (!p->in_flight || !p->sites || !p->ticks) {
        return false;
    }
    for (uint32_t i = 0; i < p->frames; i++) {
        p->in_flight[i].sites = p->sites + (size_t)i * p->passes;
    }
    return true;
}

/** Fills a zeroed timer. */
static int open_timer(MoTechVulkanPasses *p, const MoTechVulkanPassesConfig *c) {
    const uint32_t bits = timestamp_bits(c);
    const PFN_vkGetPhysicalDeviceProperties get =
        (PFN_vkGetPhysicalDeviceProperties)c->loader(c->instance, "vkGetPhysicalDeviceProperties");
    if (!get || !load(&p->driver, c)) {
        return MOTECH_ERR_CONTRACT;
    }
    if (bits == 0) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    VkPhysicalDeviceProperties properties;
    get(c->physical_device, &properties);
    p->device = c->device;
    p->ns_per_tick = (double)properties.limits.timestampPeriod;
    p->tick_mask = UINT64_MAX >> (TICK_BITS - bits);
    p->frames = c->frames;
    p->passes = c->passes;
    if (!reserve(p)) {
        return MOTECH_ERR_NOMEM;
    }
    const VkQueryPoolCreateInfo info = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                        .queryType = VK_QUERY_TYPE_TIMESTAMP,
                                        .queryCount = p->frames * p->passes * ENDS};
    return p->driver.create_pool(p->device, &info, nullptr, &p->pool) == VK_SUCCESS ? MOTECH_OK
                                                                                    : MOTECH_ERR_IO;
}

int motech_vulkan_passes_create(const MoTechVulkanPassesConfig *config, MoTechVulkanPasses **out) {
    int rc = out ? check_config(config) : MOTECH_ERR_INVALID;
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechVulkanPasses *passes = (MoTechVulkanPasses *)calloc(1, sizeof(MoTechVulkanPasses));
    if (!passes) {
        return MOTECH_ERR_NOMEM;
    }
    rc = open_timer(passes, config);
    if (rc != MOTECH_OK) {
        motech_vulkan_passes_destroy(passes);
        return rc;
    }
    *out = passes;
    return MOTECH_OK;
}

void motech_vulkan_passes_destroy(MoTechVulkanPasses *passes) {
    if (!passes) {
        return;
    }
    if (passes->pool) {
        passes->driver.destroy_pool(passes->device, passes->pool, nullptr);
    }
    free(passes->in_flight);
    free((void *)passes->sites);
    free(passes->ticks);
    free(passes);
}

/** Reads the clock of the GPU and the one of the CPU at once. */
static Moment read_clocks(const MoTechVulkanPasses *p) {
    static const VkCalibratedTimestampInfoEXT CLOCKS[] = {
        {.sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT,
         .timeDomain = VK_TIME_DOMAIN_DEVICE_EXT},
        {.sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT,
         .timeDomain = VK_TIME_DOMAIN_CLOCK_MONOTONIC_EXT}};
    constexpr uint32_t count = sizeof CLOCKS / sizeof CLOCKS[0];
    uint64_t times[count] = {0};
    uint64_t deviation = 0;
    const bool known = p->driver.calibrate && p->driver.calibrate(p->device, count, CLOCKS, times,
                                                                  &deviation) == VK_SUCCESS;
    return (Moment){.ticks = times[0], .ns = times[1], .known = known};
}

/** The nanoseconds from one timestamp to a later one, past a wrap of the counter too. */
static uint64_t ns_between(const MoTechVulkanPasses *p, uint64_t from, uint64_t to) {
    return (uint64_t)((double)((to - from) & p->tick_mask) * p->ns_per_tick);
}

/** Sends the passes of a frame to the profiler, and the time from the first start to the last end.
 */
static void report(const MoTechVulkanPasses *p, const Frame *frame) {
    const Moment now = read_clocks(p);
    uint64_t whole_ns = 0;
    for (uint32_t i = 0; i < frame->count; i++) {
        const uint64_t begin = p->ticks[(size_t)i * ENDS];
        const uint64_t end = p->ticks[(size_t)i * ENDS + 1];
        const uint64_t ago_ns = ns_between(p, begin, now.ticks);
        const uint64_t start_ns = now.known && ago_ns < now.ns ? now.ns - ago_ns : 0;
        const uint64_t end_ns = ns_between(p, p->ticks[0], end);
        whole_ns = end_ns > whole_ns ? end_ns : whole_ns;
        motech_profile_gpu_pass(frame->sites[i], start_ns, ns_between(p, begin, end));
    }
    MOTECH_PROFILE_GPU_TIME(whole_ns);
}

/** Reports one frame in flight and forgets its passes. */
static int finish(MoTechVulkanPasses *p, uint32_t which) {
    Frame *frame = &p->in_flight[which];
    if (frame->count == 0) {
        return MOTECH_OK;
    }
    const uint32_t queries = frame->count * ENDS;
    const VkResult got = p->driver.get_results(p->device, p->pool, which * p->passes * ENDS,
                                               queries, queries * sizeof(uint64_t), p->ticks,
                                               sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
    if (got == VK_SUCCESS) {
        report(p, frame);
    }
    frame->count = 0;
    if (got == VK_NOT_READY) {
        return MOTECH_ERR_CONTRACT;
    }
    return got == VK_SUCCESS ? MOTECH_OK : MOTECH_ERR_IO;
}

/** Gives the failure of a call, or the pass that found no room since the last one. */
static int take_lost(MoTechVulkanPasses *p, int rc) {
    const bool lost = p->lost;
    p->lost = false;
    return rc == MOTECH_OK && lost ? MOTECH_ERR_FULL : rc;
}

int motech_vulkan_passes_frame(MoTechVulkanPasses *passes, VkCommandBuffer commands) {
    if (!passes || !commands) {
        return MOTECH_ERR_INVALID;
    }
    passes->frame = (passes->frame + 1) % passes->frames;
    const int rc = finish(passes, passes->frame);
    const uint32_t queries = passes->passes * ENDS;
    passes->driver.reset_queries(commands, passes->pool, passes->frame * queries, queries);
    return take_lost(passes, rc);
}

int motech_vulkan_passes_collect(MoTechVulkanPasses *passes) {
    if (!passes) {
        return MOTECH_ERR_INVALID;
    }
    int first = MOTECH_OK;
    for (uint32_t i = 1; i <= passes->frames; i++) { /* the oldest one first */
        const int rc = finish(passes, (passes->frame + i) % passes->frames);
        first = first == MOTECH_OK ? rc : first;
    }
    return take_lost(passes, first);
}

uint32_t motech_vulkan_pass_begin(MoTechVulkanPasses *passes, VkCommandBuffer commands,
                                  const MoTechProfileSite *site) {
    Frame *frame = &passes->in_flight[passes->frame];
    if (frame->count == passes->passes) {
        passes->lost = true;
        return UINT32_MAX;
    }
    const uint32_t pass = frame->count++;
    frame->sites[pass] = site;
    passes->driver.write_timestamp(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, passes->pool,
                                   (passes->frame * passes->passes + pass) * ENDS);
    return pass;
}

void motech_vulkan_pass_end(MoTechVulkanPasses *passes, VkCommandBuffer commands, uint32_t pass) {
    if (pass < passes->passes) {
        passes->driver.write_timestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, passes->pool,
                                       (passes->frame * passes->passes + pass) * ENDS + 1);
    }
}

uint32_t motech_vulkan_compile_bits(const VkPipelineCreationFeedback *feedback) {
    const VkPipelineCreationFeedbackFlags hit =
        VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT |
        VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT;
    return feedback && (feedback->flags & hit) == hit ? MOTECH_PROFILE_WARM : 0;
}

#endif
