#ifndef MOTECH_PROFILER_VULKAN_H
#define MOTECH_PROFILER_VULKAN_H

#include <stdint.h>

#include <vulkan/vulkan_core.h>

#include "motech/profiler.h"

/**
 * @module The times of the passes of a Vulkan device. A renderer names its passes, the GPU writes a
 * timestamp at both ends of each, and the profiler gets the times some frames later, without a
 * wait. It needs the headers of Vulkan alone, since the host gives the loader. Without
 * MOTECH_PROFILE every macro is an empty expression and the library is empty.
 */

#if MOTECH_PROFILE

/**
 * The device to time.
 * @behavior Names the device, the queue family of the command buffers and how much is in flight.
 * @invariant Every field is required. calibrated says that the device was made with
 * VK_EXT_calibrated_timestamps or VK_KHR_calibrated_timestamps, which puts the passes on the clock
 * of the CPU. Without it a pass has its time but no place in the trace.
 */
typedef struct MoTechVulkanPassesConfig {
    MoTechTableHeader table;
    PFN_vkGetInstanceProcAddr loader;
    VkInstance instance;
    VkPhysicalDevice physical_device;
    VkDevice device;
    uint32_t queue_family;
    uint32_t frames; /* the most frames that the GPU works on at once */
    uint32_t passes; /* the most passes of one frame */
    bool calibrated;
} MoTechVulkanPassesConfig;

/**
 * The timer.
 * @behavior Holds the query pool and the names of the passes in flight.
 * @invariant One thread records at a time.
 */
typedef struct MoTechVulkanPasses MoTechVulkanPasses;

/**
 * Makes a timer.
 * @behavior Makes one query pool with room for every pass in flight.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument or a count of 0, the refusals of
 * motech_table_check, MOTECH_ERR_UNSUPPORTED for a queue family without timestamps,
 * MOTECH_ERR_CONTRACT when the loader lacks a function, MOTECH_ERR_NOMEM and MOTECH_ERR_IO for a
 * refusal of the driver. A refused call leaves out unchanged.
 */
[[nodiscard]] int motech_vulkan_passes_create(const MoTechVulkanPassesConfig *config,
                                              MoTechVulkanPasses **out);
/**
 * Frees a timer. Null is fine.
 * @behavior Destroys the query pool.
 * @invariant The GPU is done with every command buffer that holds a pass.
 */
void motech_vulkan_passes_destroy(MoTechVulkanPasses *passes);
/**
 * Begins the passes of a frame.
 * @behavior Reports the passes of the frame whose place this one takes, and records the reset of
 * its queries.
 * @invariant Runs outside a render pass, once the fence of the frame that is that many frames back
 * is signaled. Returns MOTECH_ERR_INVALID for a null argument, MOTECH_ERR_CONTRACT when the GPU has
 * not finished that frame, whose passes are then lost, MOTECH_ERR_FULL when a pass found no room
 * since the last call and MOTECH_ERR_IO for a refusal of the driver. The frame has begun in every
 * case but the first.
 */
[[nodiscard]] int motech_vulkan_passes_frame(MoTechVulkanPasses *passes, VkCommandBuffer commands);
/**
 * Reports every frame in flight.
 * @behavior Reports the passes that motech_vulkan_passes_frame has not reported yet, as a game does
 * before it ends the run.
 * @invariant The device is idle. Returns what motech_vulkan_passes_frame returns.
 */
[[nodiscard]] int motech_vulkan_passes_collect(MoTechVulkanPasses *passes);
/**
 * Writes the timestamp at the start of a pass.
 * @behavior Returns the number of the pass for its end.
 * @invariant A pass without room returns UINT32_MAX and is lost. The site has static storage.
 */
[[nodiscard]] uint32_t motech_vulkan_pass_begin(MoTechVulkanPasses *passes,
                                                VkCommandBuffer commands,
                                                const MoTechProfileSite *site);
/**
 * Writes the timestamp at the end of a pass.
 * @behavior Takes the number that the begin returned.
 * @invariant Every pass that begins ends in the same frame, or the frame is never finished.
 */
void motech_vulkan_pass_end(MoTechVulkanPasses *passes, VkCommandBuffer commands, uint32_t pass);
/**
 * Tells whether a pipeline cache had a pipeline.
 * @behavior Returns MOTECH_PROFILE_WARM when the driver says that the cache of the application gave
 * the pipeline, and 0 otherwise, for MOTECH_PROFILE_COMPILE_END.
 */
[[nodiscard]] uint32_t motech_vulkan_compile_bits(const VkPipelineCreationFeedback *feedback);

/* Opens the pass `id`. The label is "Noun Verb". Passes may nest. */
#define MOTECH_VULKAN_PASS_BEGIN(passes, commands, id, label)                                      \
    MOTECH_PROFILE_SITE(id, label, MOTECH_PROFILE_TAG_GPU, MOTECH_PROFILE_WALL);                   \
    const uint32_t id##_pass = motech_vulkan_pass_begin((passes), (commands), &(id))
#define MOTECH_VULKAN_PASS_END(passes, commands, id)                                               \
    motech_vulkan_pass_end((passes), (commands), id##_pass)

#else

#define MOTECH_VULKAN_PASS_BEGIN(passes, commands, id, label) ((void)0)
#define MOTECH_VULKAN_PASS_END(passes, commands, id) ((void)0)

#endif

#endif
