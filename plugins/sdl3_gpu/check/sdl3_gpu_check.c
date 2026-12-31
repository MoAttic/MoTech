#include <SDL3/SDL.h>
#include <gpu_loan.h>
#include <stdio.h>

#include "motech_sdl3_gpu.h"

#if MOTECH_SDL3_GPU_FILTERED
#include <crt_filters.h>
#endif

/*
 * Runs the device on the SDL3 and the GPU driver of this machine and compares its pixels with the
 * software device. Then it fills a window. A missing driver fails the run.
 */

/** The odd sides of the window in pixels, and the counts of the runs. */
enum { WINDOW_WIDTH = 427, WINDOW_HEIGHT = 243, PICTURES = 30, ERROR_BYTES = 256 };

static int g_failures;

/** Counts and prints a failure. */
static bool expect(bool ok, const char *what) {
    if (!ok) {
        (void)fprintf(stderr, "failed: %s (%s)\n", what, SDL_GetError());
        g_failures++;
    }
    return ok;
}

/** Prints a difference that the comparison found. */
static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

/** The textures of the title. */
typedef struct Title {
    SDL_GPUDevice *device;
    GpuLoanScene scene;
    SDL_GPUTexture *textures[GPU_LOAN_FIELDS];
    MoTechGpuBorrowCommand lent[GPU_LOAN_FIELDS];
} Title;

/** Makes the texture of one picture and sends its pixels, as a title without a scene of its own. */
static bool send_picture(Title *title, size_t i) {
    constexpr uint32_t bytes = sizeof title->scene.pixels[0];
    const SDL_GPUTextureCreateInfo info = {.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                           .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER |
                                                    SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                                           .width = GPU_LOAN_WIDTH,
                                           .height = GPU_LOAN_HEIGHT,
                                           .layer_count_or_depth = 1,
                                           .num_levels = 1};
    const SDL_GPUTransferBufferCreateInfo upload = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                                    .size = bytes};
    title->textures[i] = SDL_CreateGPUTexture(title->device, &info);
    SDL_GPUTransferBuffer *transfer = SDL_CreateGPUTransferBuffer(title->device, &upload);
    void *mapped = transfer ? SDL_MapGPUTransferBuffer(title->device, transfer, false) : nullptr;
    if (!title->textures[i] || !mapped) {
        return false;
    }
    memcpy(mapped, title->scene.pixels[i], bytes);
    SDL_UnmapGPUTransferBuffer(title->device, transfer);
    SDL_GPUCommandBuffer *buffer = SDL_AcquireGPUCommandBuffer(title->device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(buffer);
    const SDL_GPUTextureTransferInfo from = {.transfer_buffer = transfer};
    const SDL_GPUTextureRegion to = {
        .texture = title->textures[i], .w = GPU_LOAN_WIDTH, .h = GPU_LOAN_HEIGHT, .d = 1};
    SDL_UploadToGPUTexture(pass, &from, &to, false);
    SDL_EndGPUCopyPass(pass);
    SDL_ReleaseGPUTransferBuffer(title->device, transfer);
    title->lent[i].object = title->textures[i];
    return SDL_SubmitGPUCommandBuffer(buffer);
}

/** Creates the device on the SDL device of the title. */
static MoTechSdl3Gpu *open_device(const Title *title, SDL_Window *window) {
    char error[ERROR_BYTES] = {0};
    MoTechSdl3Gpu *gpu = nullptr;
    const MoTechSdl3GpuHost host = {
        .table = MOTECH_TABLE_HEADER(MoTechSdl3GpuHost), .device = title->device, .window = window};
    int rc = motech_sdl3_gpu_create(&host, &gpu, error, sizeof error);
    (void)expect(rc == MOTECH_OK, error[0] ? error : "the device is created");
    return gpu;
}

/** Sets the output for the comparison. */
static int set_output(void *user, int32_t width, int32_t height) {
    return motech_sdl3_gpu_set_output((MoTechSdl3Gpu *)user, width, height);
}

#if MOTECH_SDL3_GPU_FILTERED
/** The filters around this device and around the software device. */
static void check_filters(Title *title, MoTechSdl3Gpu *gpu) {
    const MoTechGpuBorrowCommand held[GPU_LOAN_FIELDS] = {{.object = title->scene.pixels[0]},
                                                          {.object = title->scene.pixels[1]}};
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    if (!expect(soft != nullptr, "the software device is created")) {
        return;
    }
    const MoTechConformanceGpu devices[2] = {
        {motech_sdl3_gpu_api(gpu), set_output, gpu},
        {motech_gpu_soft_api(soft), gpu_loan_soft_output, soft}};
    bool lends = gpu_loan_switch(devices[0].api, title->lent, 0, true) == MOTECH_OK &&
                 gpu_loan_switch(devices[1].api, held, 0, true) == MOTECH_OK;
    if (expect(lends, "both devices take the loans")) {
        uint32_t failed = crt_check_filters(devices, print_failure);
        (void)printf("filters: %u differences\n", failed);
        (void)expect(failed == 0, "the filters show as on the software device");
        (void)expect(gpu_loan_switch(devices[0].api, title->lent, 0, false) == MOTECH_OK,
                     "the loans end");
    }
    motech_gpu_soft_destroy(soft);
}
#endif

/** Every case without a window, against the software device. */
static void check_pixels(Title *title) {
    MoTechSdl3Gpu *gpu = open_device(title, nullptr);
    if (!gpu) {
        return;
    }
    const MoTechConformanceGpu stage = {motech_sdl3_gpu_api(gpu), set_output, gpu};
    uint32_t failed = gpu_loan_compare(&stage, &title->scene, title->lent, print_failure);
    (void)printf("loans: %u differences\n", failed);
    (void)expect(failed == 0, "a loan shows as on the software device");
#if MOTECH_SDL3_GPU_FILTERED
    check_filters(title, gpu);
#endif
    motech_sdl3_gpu_destroy(gpu);
}

/** Pictures in a window that changes its size on the way. */
static void check_window(Title *title) {
    SDL_Window *window = SDL_CreateWindow("sdl3_gpu_check", WINDOW_WIDTH, WINDOW_HEIGHT, 0);
    if (!expect(window != nullptr, "a window opens") ||
        !expect(SDL_ClaimWindowForGPUDevice(title->device, window), "the device claims it")) {
        SDL_DestroyWindow(window);
        return;
    }
    MoTechSdl3Gpu *gpu = open_device(title, window);
    if (gpu) {
        const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu);
        (void)expect(gpu_loan_switch(api, title->lent, 0, true) == MOTECH_OK, "the loans start");
        for (uint32_t n = 0; n < PICTURES; n++) {
            if (n == PICTURES / 2) {
                (void)expect(SDL_SetWindowSize(window, WINDOW_HEIGHT, WINDOW_WIDTH) &&
                                 SDL_SyncWindow(window),
                             "the window changes its size");
            }
            SDL_PumpEvents();
            int width = 0;
            int height = 0;
            (void)expect(SDL_GetWindowSizeInPixels(window, &width, &height), "the size is read");
            const MoTechGpuShow show = gpu_loan_show(n, width, height);
            (void)expect(api->show(api->self, &show) == MOTECH_OK, api->error(api->self));
        }
        (void)printf("window: %llu of %d pictures presented by %s\n",
                     (unsigned long long)motech_sdl3_gpu_presented(gpu), PICTURES,
                     SDL_GetCurrentVideoDriver());
        (void)expect(motech_sdl3_gpu_presented(gpu) == PICTURES, "every picture is presented");
        motech_sdl3_gpu_destroy(gpu);
    }
    SDL_ReleaseWindowFromGPUDevice(title->device, window);
    SDL_DestroyWindow(window);
}

/** Runs every check and returns 0 when all of them hold. */
int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    static Title title;
    if (!expect(SDL_Init(SDL_INIT_VIDEO), "SDL starts")) {
        return 1;
    }
    title.device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL |
                                           SDL_GPU_SHADERFORMAT_MSL,
                                       true, nullptr);
    if (expect(title.device != nullptr, "a GPU device opens")) {
        (void)printf("driver: %s\n", SDL_GetGPUDeviceDriver(title.device));
        gpu_loan_paint(&title.scene);
        if (expect(send_picture(&title, 0) && send_picture(&title, 1), "the title has pictures")) {
            check_pixels(&title);
            check_window(&title);
        }
        for (size_t i = 0; i < GPU_LOAN_FIELDS; i++) {
            SDL_ReleaseGPUTexture(title.device, title.textures[i]);
        }
        SDL_DestroyGPUDevice(title.device);
    }
    SDL_Quit();
    return g_failures == 0 ? 0 : 1;
}
