#ifndef MOTECH_PLUGIN_SDL3_GPU_H
#define MOTECH_PLUGIN_SDL3_GPU_H

#include <SDL3/SDL_gpu.h>
#include <stddef.h>
#include <stdint.h>

#include "motech/gpu.h"
#include "motech/safety.h"

/**
 * @module The SDL3 GPU device, for Vulkan, Direct3D 12 and Metal. It shares the SDL_GPUDevice of a
 * title that draws its own scene and shows the finished picture with its overlay. Every call MUST
 * come from the thread that made the window, which is a rule of the SDL swapchain.
 */

/* The largest side of a borrowed target, an overlay texture and the output. SDL has no question for
 * the limit of a driver, and Direct3D 12 and every desktop Vulkan driver take this much. */
constexpr int32_t MOTECH_SDL3_GPU_MOST_SIDE = 16384;

/**
 * What the device needs from the title.
 * @behavior device is the SDL GPU device whose textures the title lends. window is the window that
 * a show fills, or nullptr for a device that only serves captures.
 * @invariant The device has claimed the window and outlives the MoTech device, as does the window.
 * The table is copied. The title keeps the present mode and the frames in flight in its own hands.
 */
typedef struct MoTechSdl3GpuHost {
    MoTechTableHeader table;
    SDL_GPUDevice *device;
    MOTECH_NULLABLE(SDL_Window *) window;
} MoTechSdl3GpuHost;

/**
 * The device.
 * @behavior Holds the pipelines, the overlay textures and the names of the borrowed targets.
 */
typedef struct MoTechSdl3Gpu MoTechSdl3Gpu;

/**
 * Creates a device.
 * @behavior Builds the shaders and the pipelines and writes the device.
 * @invariant Returns the refusals of motech_table_check, MOTECH_ERR_INVALID on a bad argument or a
 * window that is not claimed, MOTECH_ERR_UNSUPPORTED without a shader format or an SDR swapchain of
 * 8 bits, MOTECH_ERR_NOMEM without memory and MOTECH_ERR_IO on a failure of SDL. A refusal writes
 * no device, releases what it made and writes the reason.
 */
[[nodiscard]] int motech_sdl3_gpu_create(const MoTechSdl3GpuHost *host, MoTechSdl3Gpu **out,
                                         char *error, size_t error_bytes);
/**
 * Destroys a device.
 * @behavior Releases every SDL object it made, unless forget ran. The SDL device, the window and
 * the borrowed textures stay. A null device is ignored.
 */
void motech_sdl3_gpu_destroy(MoTechSdl3Gpu *gpu);
/**
 * The table of a device.
 * @behavior Returns the table that drives the device, valid until it is destroyed, or nullptr for a
 * null device.
 * @invariant A list may hold BORROW_TARGET and DESTROY_TARGET. Any other command returns
 * MOTECH_ERR_UNSUPPORTED, since the title draws its scene itself. gpu_time returns
 * MOTECH_ERR_UNSUPPORTED, since SDL has no GPU timer. The title submits the command buffer of a
 * scene before the show that reads it. The borrowed object is an SDL_GPUTexture of this device with
 * the usage SAMPLER and a format that samples as color.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechGpuApi *)
    motech_sdl3_gpu_api(const MoTechSdl3Gpu *gpu MOTECH_BORROWED);
/**
 * Sets the output size of a device without a window.
 * @behavior The next captures read an output of this size.
 * @invariant Returns MOTECH_ERR_INVALID for a side below 1 or a device with a window, whose size is
 * the one of the window.
 */
[[nodiscard]] int motech_sdl3_gpu_set_output(MoTechSdl3Gpu *gpu, int32_t width, int32_t height);
/**
 * Says whether a show waits for a free swapchain image.
 * @behavior A new device waits. Without the wait a show that finds no free image shows nothing and
 * returns MOTECH_OK, which a title uses while it warms up.
 * @invariant Returns MOTECH_ERR_INVALID for a null device.
 */
[[nodiscard]] int motech_sdl3_gpu_set_wait(MoTechSdl3Gpu *gpu, bool waits);
/**
 * Counts the pictures that went to the window.
 * @behavior A show of a minimized window or without a free image returns MOTECH_OK and does not
 * count. A null device has shown none.
 */
[[nodiscard]] uint64_t motech_sdl3_gpu_presented(const MoTechSdl3Gpu *gpu);

#endif
