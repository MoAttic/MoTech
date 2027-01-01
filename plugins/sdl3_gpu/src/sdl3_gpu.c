#include "motech_sdl3_gpu.h"

#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "motech/gpu_backend.h"
#include "motech/profiler.h"
#include "motech/text.h"

/*
 * A show is one command buffer: the overlay corners go up in a copy pass, then the picture is drawn
 * into the swapchain image, and into a texture of the same size first when the show has a capture,
 * since a swapchain image cannot be read. The device takes no scene and no mesh commands, so the
 * core refuses them by their names before they get here.
 */

/** Counts and sizes of the device. */
enum {
    VECTOR = 4,
    STRIP_VERTICES = 4,
    FIRST_CORNERS = 1536, /* 256 quads */
    PIXEL_BYTES = 4
};
/** The most corners whose bytes a transfer buffer counts. */
constexpr size_t MOST_CORNERS = UINT32_MAX / sizeof(MoTechGpuCorner);
/** The format of overlay textures and captures, 0xAABBGGRR on every machine that SDL runs on. */
constexpr SDL_GPUTextureFormat PIXELS = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

/** The SDL3 GPU device. */
struct MoTechSdl3Gpu {
    MoTechGpuCore core;
    SDL_GPUDevice *device;
    SDL_Window *window; /* nullptr for captures alone */
    bool lost;          /* forget ran, so no SDL call is made any more */
    bool waits;
    int32_t width, height; /* of an output without a window */
    uint64_t presented;
    SDL_GPUShader *shaders[MOTECH_SDL3_SHADERS];
    MoTechSdl3Pipelines window_pipelines, capture_pipelines;
    SDL_GPUSampler *sampler;
    SDL_GPUTexture *blank; /* bound for a run without a texture, which does not read it */
    SDL_GPUBuffer *corners;
    SDL_GPUTransferBuffer *staging;
    uint32_t room;           /* the corners that both buffers hold */
    SDL_GPUTexture *upright; /* the picture of a turned show before its turn */
    int32_t upright_width, upright_height;
};

/** The uniform block of the show program in std140 layout. */
typedef struct ShowLook {
    int32_t source[VECTOR];
    int32_t dest[VECTOR];
    float look[VECTOR];   /* brightness */
    int32_t view[VECTOR]; /* linear, height of a turned picture */
} ShowLook;

/** An image that a show draws into. */
typedef struct Canvas {
    SDL_GPUTexture *texture;
    int32_t width, height;
    const MoTechSdl3Pipelines *pipelines;
} Canvas;

/** The texture and the buffer of a capture. */
typedef struct Shot {
    SDL_GPUTexture *texture;
    SDL_GPUTransferBuffer *buffer;
} Shot;

/* Errors. */

/** Keeps what failed with the reason that SDL gives. */
static int sdl_fail(MoTechSdl3Gpu *gpu, const char *what) {
    char text[MOTECH_GPU_REASON_BYTES];
    motech_text_message(text, sizeof text, "%s: %s", what, SDL_GetError());
    return motech_gpu_fail(&gpu->core, MOTECH_ERR_IO, text);
}

/** Refuses work after forget. */
static int check_device(MoTechSdl3Gpu *gpu) {
    return gpu->lost ? motech_gpu_fail(&gpu->core, MOTECH_ERR_IO, "the device is gone") : MOTECH_OK;
}

/* Surfaces. */

/** Accepts a list, since a loan and its end need no vertices. */
static int sdl_begin(void *device, [[maybe_unused]] const MoTechGpuList *list) {
    return check_device((MoTechSdl3Gpu *)device);
}

/** Creates a texture of one level. */
static SDL_GPUTexture *new_texture(SDL_GPUDevice *device, int32_t width, int32_t height,
                                   SDL_GPUTextureUsageFlags usage) {
    const SDL_GPUTextureCreateInfo info = {.type = SDL_GPU_TEXTURETYPE_2D,
                                           .format = PIXELS,
                                           .usage = usage,
                                           .width = (uint32_t)width,
                                           .height = (uint32_t)height,
                                           .layer_count_or_depth = 1,
                                           .num_levels = 1,
                                           .sample_count = SDL_GPU_SAMPLECOUNT_1};
    return SDL_CreateGPUTexture(device, &info);
}

/** Creates a transfer buffer. */
static SDL_GPUTransferBuffer *new_transfer(SDL_GPUDevice *device, SDL_GPUTransferBufferUsage usage,
                                           uint32_t bytes) {
    const SDL_GPUTransferBufferCreateInfo info = {.usage = usage, .size = bytes};
    return SDL_CreateGPUTransferBuffer(device, &info);
}

/** Creates the texture of an overlay key. The core fills all of it at once, so nothing zeroes it.
 */
static int sdl_make(void *device, MoTechGpuSurface *s, [[maybe_unused]] bool is_target) {
    MoTechSdl3Gpu *gpu = (MoTechSdl3Gpu *)device;
    s->object = new_texture(gpu->device, s->width, s->height, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    return s->object ? MOTECH_OK : sdl_fail(gpu, "an overlay texture is not made");
}

/** Takes the texture of the title. */
static int sdl_borrow(void *device, MoTechGpuSurface *s, const MoTechGpuBorrowCommand *c) {
    MoTechSdl3Gpu *gpu = (MoTechSdl3Gpu *)device;
    if (!c->object || c->gl_texture != 0) {
        return motech_gpu_fail(&gpu->core, MOTECH_ERR_INVALID,
                               "the SDL3 GPU device borrows the SDL_GPUTexture in object alone");
    }
    s->object = c->object;
    return MOTECH_OK;
}

/** Releases the texture of an overlay key. SDL frees it when no picture reads it any more. */
static void sdl_drop(void *device, MoTechGpuSurface *s) {
    const MoTechSdl3Gpu *gpu = (const MoTechSdl3Gpu *)device;
    if (s->object && !gpu->lost) {
        SDL_ReleaseGPUTexture(gpu->device, (SDL_GPUTexture *)s->object);
    }
    s->object = nullptr;
}

/** Records the copy of a filled transfer buffer into a texture and submits it. */
static int send_pixels(MoTechSdl3Gpu *gpu, const MoTechGpuSurface *s,
                       SDL_GPUTransferBuffer *transfer) {
    SDL_GPUCommandBuffer *buffer = SDL_AcquireGPUCommandBuffer(gpu->device);
    if (!buffer) {
        return sdl_fail(gpu, "no command buffer for an overlay texture");
    }
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(buffer);
    if (!pass) {
        int rc = sdl_fail(gpu, "no copy pass for an overlay texture");
        (void)SDL_CancelGPUCommandBuffer(buffer);
        return rc;
    }
    const SDL_GPUTextureTransferInfo from = {.transfer_buffer = transfer,
                                             .pixels_per_row = (uint32_t)s->width,
                                             .rows_per_layer = (uint32_t)s->height};
    const SDL_GPUTextureRegion to = {.texture = (SDL_GPUTexture *)s->object,
                                     .w = (uint32_t)s->width,
                                     .h = (uint32_t)s->height,
                                     .d = 1};
    SDL_UploadToGPUTexture(pass, &from, &to, false);
    SDL_EndGPUCopyPass(pass);
    return SDL_SubmitGPUCommandBuffer(buffer) ? MOTECH_OK
                                              : sdl_fail(gpu, "an overlay texture is not sent");
}

/** Uploads the whole texture of an overlay key. */
static int sdl_upload(void *device, const MoTechGpuSurface *s, const MoTechGpuUploadCommand *up,
                      [[maybe_unused]] bool is_target) {
    MoTechSdl3Gpu *gpu = (MoTechSdl3Gpu *)device;
    uint32_t bytes = (uint32_t)s->width * (uint32_t)s->height * PIXEL_BYTES;
    SDL_GPUTransferBuffer *transfer =
        new_transfer(gpu->device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes);
    if (!transfer) {
        return sdl_fail(gpu, "no transfer buffer for an overlay texture");
    }
    int rc = MOTECH_OK;
    void *mapped = SDL_MapGPUTransferBuffer(gpu->device, transfer, false);
    if (mapped) {
        memcpy(mapped, up->pixels, bytes);
        SDL_UnmapGPUTransferBuffer(gpu->device, transfer);
        rc = send_pixels(gpu, s, transfer);
    } else {
        rc = sdl_fail(gpu, "the texels of an overlay texture are not mapped");
    }
    SDL_ReleaseGPUTransferBuffer(gpu->device, transfer);
    return rc;
}

/* Overlay corners. */

/** The texture of a run, or nullptr for key 0. */
static const MoTechGpuSurface *texture_of(const MoTechSdl3Gpu *gpu,
                                          const MoTechGpuOverlayRun *run) {
    return run->key != 0 ? motech_gpu_find(&gpu->core.overlays, run->key) : nullptr;
}

/** Counts the corners of an overlay, or gives SIZE_MAX for more than one buffer holds. */
static size_t count_corners(const MoTechGpuShow *show) {
    size_t total = 0;
    for (size_t i = 0; i < show->overlay_count; i++) {
        size_t count = motech_gpu_corner_count(&show->overlay[i]);
        if (count > MOST_CORNERS - total) {
            return SIZE_MAX;
        }
        total += count;
    }
    return total;
}

/** Releases the two buffers of the corners. */
static void drop_corners(MoTechSdl3Gpu *gpu) {
    if (gpu->corners) {
        SDL_ReleaseGPUBuffer(gpu->device, gpu->corners);
    }
    if (gpu->staging) {
        SDL_ReleaseGPUTransferBuffer(gpu->device, gpu->staging);
    }
    gpu->corners = nullptr;
    gpu->staging = nullptr;
    gpu->room = 0;
}

/** Makes room for a number of corners. The room doubles, so a growing overlay settles soon. */
static int reserve_corners(MoTechSdl3Gpu *gpu, uint32_t count) {
    if (count <= gpu->room) {
        return MOTECH_OK;
    }
    size_t room = gpu->room > 0 ? gpu->room : FIRST_CORNERS;
    while (room < count) {
        room *= 2;
    }
    room = room < MOST_CORNERS ? room : MOST_CORNERS;
    drop_corners(gpu);
    uint32_t bytes = (uint32_t)(room * sizeof(MoTechGpuCorner));
    const SDL_GPUBufferCreateInfo info = {.usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes};
    gpu->corners = SDL_CreateGPUBuffer(gpu->device, &info);
    if (gpu->corners) {
        gpu->staging = new_transfer(gpu->device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes);
    }
    if (!gpu->staging) {
        int rc = sdl_fail(gpu, "no buffer for the overlay");
        drop_corners(gpu);
        return rc;
    }
    gpu->room = (uint32_t)room;
    return MOTECH_OK;
}

/** Places every run of the overlay into the transfer buffer. */
static int stage_corners(MoTechSdl3Gpu *gpu, const MoTechGpuFrame *f, uint32_t count) {
    int rc = reserve_corners(gpu, count);
    if (rc != MOTECH_OK) {
        return rc;
    }
    /* a cycle takes fresh memory while the picture before still reads the old one */
    MoTechGpuCorner *out =
        (MoTechGpuCorner *)SDL_MapGPUTransferBuffer(gpu->device, gpu->staging, true);
    if (!out) {
        return sdl_fail(gpu, "the overlay is not mapped");
    }
    size_t runs = f->clip.width > 0 ? f->show->overlay_count : 0; /* a flat dest draws none */
    for (size_t i = 0; i < runs; i++) {
        const MoTechGpuOverlayRun *run = &f->show->overlay[i];
        motech_gpu_place_run(f, run, texture_of(gpu, run), out);
        out += motech_gpu_corner_count(run);
    }
    if (f->show->turns != 0) {
        motech_gpu_turn_corners(f, false, out); /* they stand after the overlay */
    }
    SDL_UnmapGPUTransferBuffer(gpu->device, gpu->staging);
    return MOTECH_OK;
}

/** Records the copy of the staged corners into the vertex buffer. */
static int send_corners(MoTechSdl3Gpu *gpu, SDL_GPUCommandBuffer *buffer, uint32_t count) {
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(buffer);
    if (!pass) {
        return sdl_fail(gpu, "no copy pass for the overlay");
    }
    const SDL_GPUTransferBufferLocation from = {.transfer_buffer = gpu->staging};
    const SDL_GPUBufferRegion to = {.buffer = gpu->corners,
                                    .size = count * (uint32_t)sizeof(MoTechGpuCorner)};
    SDL_UploadToGPUBuffer(pass, &from, &to, true);
    SDL_EndGPUCopyPass(pass);
    return MOTECH_OK;
}

/* Drawing. */

/** Limits a place to the range of a pixel. */
static int32_t to_pixel(int64_t at) {
    if (at < INT32_MIN) {
        return INT32_MIN;
    }
    return at < INT32_MAX ? (int32_t)at : INT32_MAX;
}

/** Moves a rectangle of the output onto a canvas. Both have one size, but for the few pictures in
 * which the window has changed and its swapchain has not. */
static MoTechGpuRect on_canvas(const MoTechGpuFrame *f, const Canvas *canvas, MoTechGpuRect r) {
    if (canvas->width == f->width && canvas->height == f->height) {
        return r;
    }
    int64_t left = (int64_t)r.x * canvas->width / f->width;
    int64_t top = (int64_t)r.y * canvas->height / f->height;
    int64_t right = ((int64_t)r.x + r.width) * canvas->width / f->width;
    int64_t bottom = ((int64_t)r.y + r.height) * canvas->height / f->height;
    int64_t width = right > left ? right - left : 1;
    int64_t height = bottom > top ? bottom - top : 1;
    return (MoTechGpuRect){to_pixel(left), to_pixel(top), to_pixel(width), to_pixel(height)};
}

/** Stretches the shown target over dest. The scissor holds the visible part of dest. */
static void draw_shown(const MoTechSdl3Gpu *gpu, SDL_GPUCommandBuffer *buffer,
                       SDL_GPURenderPass *pass, const MoTechGpuFrame *f, const Canvas *canvas) {
    const MoTechGpuShow *show = f->show;
    const MoTechGpuRect *source = &show->source;
    MoTechGpuRect dest = on_canvas(f, canvas, show->dest);
    const MoTechGpuSurface *even = show->parity != 0 ? f->other : f->shown;
    const MoTechGpuSurface *odd = show->parity != 0 ? f->shown : f->other;
    const ShowLook look = {.source = {source->x, source->y, source->width, source->height},
                           .dest = {dest.x, dest.y, dest.width, dest.height},
                           .look = {show->brightness},
                           .view = {show->linear != 0, f->shown->bottom_up ? f->shown->height : 0}};
    const SDL_GPUTextureSamplerBinding textures[MOTECH_SDL3_SHOWN_TEXTURES] = {
        {(SDL_GPUTexture *)even->object, gpu->sampler},
        {(SDL_GPUTexture *)odd->object, gpu->sampler}};
    SDL_BindGPUGraphicsPipeline(pass, canvas->pipelines->draws[MOTECH_SDL3_DRAW_SHOW]);
    SDL_BindGPUFragmentSamplers(pass, MOTECH_SDL3_SLOT, textures, MOTECH_SDL3_SHOWN_TEXTURES);
    SDL_PushGPUFragmentUniformData(buffer, MOTECH_SDL3_SLOT, &look, sizeof look);
    SDL_DrawGPUPrimitives(pass, STRIP_VERTICES, 1, 0, 0);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, STRIP_VERTICES);
}

/** Draws every run of the overlay from the vertex buffer. */
static void draw_overlay(const MoTechSdl3Gpu *gpu, SDL_GPUCommandBuffer *buffer,
                         SDL_GPURenderPass *pass, const MoTechGpuFrame *f, const Canvas *canvas) {
    const float size[VECTOR] = {(float)f->width, (float)f->height};
    const SDL_GPUBufferBinding corners = {.buffer = gpu->corners};
    uint32_t first = 0;
    for (size_t i = 0; i < f->show->overlay_count; i++) {
        const MoTechGpuOverlayRun *run = &f->show->overlay[i];
        uint32_t count = (uint32_t)motech_gpu_corner_count(run);
        if (count == 0) {
            continue;
        }
        const MoTechGpuSurface *texture = texture_of(gpu, run);
        bool linear = run->linear != 0 || run->field_spread > 0.0f;
        const int32_t kind[VECTOR] = {texture != nullptr, linear, run->repeat != 0};
        const SDL_GPUTextureSamplerBinding atlas = {
            texture ? (SDL_GPUTexture *)texture->object : gpu->blank, gpu->sampler};
        bool adds = run->blend == MOTECH_GPU_OVERLAY_BLEND_ADDITIVE;
        SDL_BindGPUGraphicsPipeline(
            pass, canvas->pipelines->draws[adds ? MOTECH_SDL3_DRAW_ADD : MOTECH_SDL3_DRAW_OVER]);
        SDL_BindGPUVertexBuffers(pass, MOTECH_SDL3_SLOT, &corners, 1);
        SDL_BindGPUFragmentSamplers(pass, MOTECH_SDL3_SLOT, &atlas, 1);
        SDL_PushGPUVertexUniformData(buffer, MOTECH_SDL3_SLOT, size, sizeof size);
        SDL_PushGPUFragmentUniformData(buffer, MOTECH_SDL3_SLOT, kind, sizeof kind);
        SDL_DrawGPUPrimitives(pass, count, 1, first, 0);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, count);
        first += count;
    }
}

/** Clears a canvas to black and draws the picture and the overlay. */
static int draw_canvas(MoTechSdl3Gpu *gpu, SDL_GPUCommandBuffer *buffer, const MoTechGpuFrame *f,
                       const Canvas *canvas) {
    const SDL_GPUColorTargetInfo target = {.texture = canvas->texture,
                                           .clear_color = {.a = 1.0f},
                                           .load_op = SDL_GPU_LOADOP_CLEAR,
                                           .store_op = SDL_GPU_STOREOP_STORE};
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(buffer, &target, 1, nullptr);
    if (!pass) {
        return sdl_fail(gpu, "no render pass for the show");
    }
    if (f->clip.width > 0) {
        MoTechGpuRect clip = on_canvas(f, canvas, f->clip);
        const SDL_Rect scissor = {clip.x, clip.y, clip.width, clip.height};
        SDL_SetGPUScissor(pass, &scissor);
        if (f->shown) {
            draw_shown(gpu, buffer, pass, f, canvas);
        }
        draw_overlay(gpu, buffer, pass, f, canvas);
    }
    SDL_EndGPURenderPass(pass);
    return MOTECH_OK;
}

/** Makes the texture that holds an upright picture of a size. */
static int reserve_upright(MoTechSdl3Gpu *gpu, int32_t width, int32_t height) {
    if (gpu->upright && gpu->upright_width == width && gpu->upright_height == height) {
        return MOTECH_OK;
    }
    if (gpu->upright) {
        SDL_ReleaseGPUTexture(gpu->device, gpu->upright);
    }
    gpu->upright = new_texture(gpu->device, width, height,
                               SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    gpu->upright_width = width;
    gpu->upright_height = height;
    return gpu->upright ? MOTECH_OK : sdl_fail(gpu, "no texture for the upright picture");
}

/** Draws the upright picture turned over a whole canvas. Its corners follow the overlay. */
static int draw_turned(const MoTechSdl3Gpu *gpu, SDL_GPUCommandBuffer *buffer,
                       const MoTechGpuFrame *f, const Canvas *canvas) {
    const SDL_GPUColorTargetInfo target = {.texture = canvas->texture,
                                           .clear_color = {.a = 1.0f},
                                           .load_op = SDL_GPU_LOADOP_CLEAR,
                                           .store_op = SDL_GPU_STOREOP_STORE};
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(buffer, &target, 1, nullptr);
    if (!pass) {
        return MOTECH_ERR_IO;
    }
    const float size[VECTOR] = {(float)f->glass_width, (float)f->glass_height};
    const int32_t kind[VECTOR] = {1};
    const SDL_GPUBufferBinding corners = {.buffer = gpu->corners};
    const SDL_GPUTextureSamplerBinding upright = {gpu->upright, gpu->sampler};
    uint32_t first = f->clip.width > 0 ? (uint32_t)count_corners(f->show) : 0;
    SDL_BindGPUGraphicsPipeline(pass, canvas->pipelines->draws[MOTECH_SDL3_DRAW_OVER]);
    SDL_BindGPUVertexBuffers(pass, MOTECH_SDL3_SLOT, &corners, 1);
    SDL_BindGPUFragmentSamplers(pass, MOTECH_SDL3_SLOT, &upright, 1);
    SDL_PushGPUVertexUniformData(buffer, MOTECH_SDL3_SLOT, size, sizeof size);
    SDL_PushGPUFragmentUniformData(buffer, MOTECH_SDL3_SLOT, kind, sizeof kind);
    SDL_DrawGPUPrimitives(pass, MOTECH_GPU_TURN_CORNERS, 1, first, 0);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, MOTECH_GPU_TURN_CORNERS);
    SDL_EndGPURenderPass(pass);
    return MOTECH_OK;
}

/** Draws a show onto a canvas of the output, through the upright texture for a turned one. */
static int draw_output(MoTechSdl3Gpu *gpu, SDL_GPUCommandBuffer *buffer, const MoTechGpuFrame *f,
                       const Canvas *canvas) {
    if (f->show->turns == 0) {
        return draw_canvas(gpu, buffer, f, canvas);
    }
    const Canvas upright = {gpu->upright, f->width, f->height, &gpu->capture_pipelines};
    int rc = draw_canvas(gpu, buffer, f, &upright);
    if (rc == MOTECH_OK && draw_turned(gpu, buffer, f, canvas) != MOTECH_OK) {
        rc = sdl_fail(gpu, "no render pass for the turned show");
    }
    return rc;
}

/* Capture. */

/** Releases what a capture was made with. */
static void drop_shot(const MoTechSdl3Gpu *gpu, Shot *shot) {
    if (shot->texture) {
        SDL_ReleaseGPUTexture(gpu->device, shot->texture);
    }
    if (shot->buffer) {
        SDL_ReleaseGPUTransferBuffer(gpu->device, shot->buffer);
    }
    *shot = (Shot){.texture = nullptr};
}

/** Draws the show into a texture and records the copy of the captured pixels out of it. */
static int record_shot(MoTechSdl3Gpu *gpu, SDL_GPUCommandBuffer *buffer, const MoTechGpuFrame *f,
                       Shot *shot) {
    const MoTechGpuRect *r = &f->show->capture->rect;
    uint32_t bytes = (uint32_t)r->width * (uint32_t)r->height * PIXEL_BYTES;
    shot->texture = new_texture(gpu->device, f->glass_width, f->glass_height,
                                SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    shot->buffer = new_transfer(gpu->device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes);
    if (!shot->texture || !shot->buffer) {
        return sdl_fail(gpu, "no room for the capture");
    }
    const Canvas canvas = {shot->texture, f->glass_width, f->glass_height, &gpu->capture_pipelines};
    int rc = draw_output(gpu, buffer, f, &canvas);
    if (rc != MOTECH_OK) {
        return rc;
    }
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(buffer);
    if (!pass) {
        return sdl_fail(gpu, "no copy pass for the capture");
    }
    const SDL_GPUTextureRegion from = {.texture = shot->texture,
                                       .x = (uint32_t)r->x,
                                       .y = (uint32_t)r->y,
                                       .w = (uint32_t)r->width,
                                       .h = (uint32_t)r->height,
                                       .d = 1};
    const SDL_GPUTextureTransferInfo to = {.transfer_buffer = shot->buffer,
                                           .pixels_per_row = (uint32_t)r->width,
                                           .rows_per_layer = (uint32_t)r->height};
    SDL_DownloadFromGPUTexture(pass, &from, &to);
    SDL_EndGPUCopyPass(pass);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_READBACKS, 1);
    return MOTECH_OK;
}

/** Submits a buffer, waits until the GPU is done and copies the captured pixels out. */
static int submit_shot(MoTechSdl3Gpu *gpu, SDL_GPUCommandBuffer *buffer, const Shot *shot,
                       const MoTechGpuReadback *capture) {
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(buffer);
    if (!fence) {
        return sdl_fail(gpu, "the capture is not submitted");
    }
    MOTECH_PROFILE_BEGIN(fence_zone, "Fence Wait", MOTECH_PROFILE_TAG_GPU, MOTECH_PROFILE_WAIT);
    bool ready = SDL_WaitForGPUFences(gpu->device, true, &fence, 1);
    MOTECH_PROFILE_END(fence_zone);
    SDL_ReleaseGPUFence(gpu->device, fence);
    const void *mapped =
        ready ? SDL_MapGPUTransferBuffer(gpu->device, shot->buffer, false) : nullptr;
    if (!mapped) {
        return sdl_fail(gpu, "the capture is not read");
    }
    memcpy(capture->pixels, mapped, capture->pixel_count * sizeof(uint32_t));
    SDL_UnmapGPUTransferBuffer(gpu->device, shot->buffer);
    return MOTECH_OK;
}

/* Show. */

/** Gives the size of the window in pixels, or the one that the title set. */
static void sdl_output_size(void *device, int32_t *width, int32_t *height) {
    const MoTechSdl3Gpu *gpu = (const MoTechSdl3Gpu *)device;
    *width = gpu->width;
    *height = gpu->height;
    if (gpu->lost || !gpu->window) {
        return;
    }
    int across = 0;
    int down = 0;
    if (SDL_GetWindowSizeInPixels(gpu->window, &across, &down)) {
        *width = across;
        *height = down;
    }
}

/** Makes the pipelines for the format that the swapchain has now. */
static int prepare_window(MoTechSdl3Gpu *gpu) {
    SDL_GPUTextureFormat format = SDL_GetGPUSwapchainTextureFormat(gpu->device, gpu->window);
    if (format == SDL_GPU_TEXTUREFORMAT_INVALID) {
        return motech_gpu_fail(&gpu->core, MOTECH_ERR_INVALID,
                               "the device has not claimed the window");
    }
    if (format != PIXELS && format != SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM) {
        return motech_gpu_fail(&gpu->core, MOTECH_ERR_UNSUPPORTED,
                               "the swapchain is not SDR with 8 bits");
    }
    return motech_sdl3_make_pipelines(gpu->device, gpu->shaders, format, &gpu->window_pipelines)
               ? MOTECH_OK
               : sdl_fail(gpu, "a pipeline of the window is not made");
}

/** Makes what a show draws with, before it takes a command buffer. */
static int prepare(MoTechSdl3Gpu *gpu, const MoTechGpuFrame *f, uint32_t *corners) {
    int rc = gpu->window ? prepare_window(gpu) : MOTECH_OK;
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool turned = f->show->turns != 0;
    bool offscreen = f->show->capture || turned; /* both draw into a texture */
    if (offscreen &&
        !motech_sdl3_make_pipelines(gpu->device, gpu->shaders, PIXELS, &gpu->capture_pipelines)) {
        return sdl_fail(gpu, "a pipeline of the capture is not made");
    }
    rc = turned ? reserve_upright(gpu, f->width, f->height) : MOTECH_OK;
    if (rc != MOTECH_OK) {
        return rc;
    }
    size_t count = f->clip.width > 0 ? count_corners(f->show) : 0;
    if (count > MOST_CORNERS - MOTECH_GPU_TURN_CORNERS) {
        return motech_gpu_fail(&gpu->core, MOTECH_ERR_NOMEM, "one buffer cannot hold the overlay");
    }
    count += turned ? MOTECH_GPU_TURN_CORNERS : 0;
    *corners = (uint32_t)count;
    return count > 0 ? stage_corners(gpu, f, *corners) : MOTECH_OK;
}

/** Takes the next image of the swapchain, or none when the window shows none. */
static bool acquire_image(const MoTechSdl3Gpu *gpu, SDL_GPUCommandBuffer *buffer, Canvas *canvas) {
    uint32_t width = 0;
    uint32_t height = 0;
    MOTECH_PROFILE_BEGIN(swap_zone, "Picture Swap", MOTECH_PROFILE_TAG_GPU, MOTECH_PROFILE_WAIT);
    bool good = gpu->waits ? SDL_WaitAndAcquireGPUSwapchainTexture(
                                 buffer, gpu->window, &canvas->texture, &width, &height)
                           : SDL_AcquireGPUSwapchainTexture(buffer, gpu->window, &canvas->texture,
                                                            &width, &height);
    MOTECH_PROFILE_END(swap_zone);
    canvas->width = (int32_t)width;
    canvas->height = (int32_t)height;
    return good;
}

/** Records everything of a show but the swapchain image, which cannot be given back. */
static int record_offscreen(MoTechSdl3Gpu *gpu, SDL_GPUCommandBuffer *buffer,
                            const MoTechGpuFrame *f, uint32_t corners, Shot *shot) {
    int rc = corners > 0 ? send_corners(gpu, buffer, corners) : MOTECH_OK;
    if (rc == MOTECH_OK && f->show->capture) {
        rc = record_shot(gpu, buffer, f, shot);
    }
    return rc;
}

/** Records and submits a show. A buffer that holds a swapchain image is always submitted, since SDL
 * takes no cancel after that. */
static int run_show(MoTechSdl3Gpu *gpu, const MoTechGpuFrame *f, uint32_t corners, Shot *shot) {
    SDL_GPUCommandBuffer *buffer = SDL_AcquireGPUCommandBuffer(gpu->device);
    if (!buffer) {
        return sdl_fail(gpu, "no command buffer for the show");
    }
    Canvas canvas = {.pipelines = &gpu->window_pipelines};
    int rc = record_offscreen(gpu, buffer, f, corners, shot);
    if (rc == MOTECH_OK && gpu->window && !acquire_image(gpu, buffer, &canvas)) {
        rc = sdl_fail(gpu, "no image of the swapchain");
    }
    if (rc != MOTECH_OK) {
        (void)SDL_CancelGPUCommandBuffer(buffer);
        return rc;
    }
    int drawn = canvas.texture ? draw_output(gpu, buffer, f, &canvas) : MOTECH_OK;
    if (f->show->capture) {
        rc = submit_shot(gpu, buffer, shot, f->show->capture);
    } else if (!SDL_SubmitGPUCommandBuffer(buffer)) {
        rc = sdl_fail(gpu, "the show is not submitted");
    }
    if (drawn != MOTECH_OK) {
        return drawn;
    }
    gpu->presented += rc == MOTECH_OK && canvas.texture;
    return rc;
}

/** Shows a picture in the window and reads the capture. */
static int sdl_show(void *device, const MoTechGpuFrame *f) {
    MoTechSdl3Gpu *gpu = (MoTechSdl3Gpu *)device;
    int rc = check_device(gpu);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!gpu->window && !f->show->capture) {
        return MOTECH_OK; /* nobody sees this output */
    }
    uint32_t corners = 0;
    rc = prepare(gpu, f, &corners);
    if (rc != MOTECH_OK) {
        return rc;
    }
    Shot shot = {.texture = nullptr};
    rc = run_show(gpu, f, corners, &shot);
    drop_shot(gpu, &shot);
    return rc;
}

/** Says that SDL has no GPU timer. */
static int sdl_gpu_time([[maybe_unused]] void *device, [[maybe_unused]] uint64_t *ns) {
    return MOTECH_ERR_UNSUPPORTED;
}

/** Marks the SDL device as gone. */
static void sdl_forget(void *device) {
    MoTechSdl3Gpu *gpu = (MoTechSdl3Gpu *)device;
    gpu->lost = true;
}

/** The SDL3 GPU backend of the core. */
static const MoTechGpuBackend SDL_BACKEND = {.shows_only = true,
                                             .begin = sdl_begin,
                                             .make = sdl_make,
                                             .borrow = sdl_borrow,
                                             .drop = sdl_drop,
                                             .upload = sdl_upload,
                                             .output_size = sdl_output_size,
                                             .show = sdl_show,
                                             .gpu_time = sdl_gpu_time,
                                             .forget = sdl_forget};

/* Creation. */

/** Makes everything that no show changes. */
static int build_device(MoTechSdl3Gpu *gpu) {
    if (!motech_sdl3_takes_shaders(gpu->device)) {
        return motech_gpu_fail(&gpu->core, MOTECH_ERR_UNSUPPORTED,
                               "the SDL device takes no SPIR-V, DXIL or Metal source");
    }
    if (!motech_sdl3_make_shaders(gpu->device, gpu->shaders)) {
        return sdl_fail(gpu, "a shader is not made");
    }
    const SDL_GPUSamplerCreateInfo nearest = {
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE};
    gpu->sampler = SDL_CreateGPUSampler(gpu->device, &nearest);
    gpu->blank = new_texture(gpu->device, 1, 1, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (!gpu->sampler || !gpu->blank) {
        return sdl_fail(gpu, "the sampler or its texture is not made");
    }
    return gpu->window ? prepare_window(gpu) : MOTECH_OK;
}

/** Checks the table of a host. */
static int check_host(const MoTechSdl3GpuHost *host) {
    if (!host) {
        return MOTECH_ERR_INVALID;
    }
    int rc =
        motech_table_check(&host->table, MOTECH_TABLE_BYTES_THROUGH(MoTechSdl3GpuHost, window));
    if (rc != MOTECH_OK) {
        return rc;
    }
    return host->device ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** Writes the reason of a refused creation and returns its status. */
static int refuse(char *error, size_t error_bytes, int status, const char *reason) {
    motech_text_message(error, error_bytes, "%s", reason);
    return status;
}

/** Fills a zeroed device for its host and makes what it draws with. */
static int open_device(MoTechSdl3Gpu *gpu, const MoTechSdl3GpuHost *host) {
    motech_gpu_core_init(&gpu->core, &SDL_BACKEND, gpu);
    gpu->core.surface_side = MOTECH_SDL3_GPU_MOST_SIDE;
    gpu->core.output_side = MOTECH_SDL3_GPU_MOST_SIDE;
    gpu->device = host->device;
    gpu->window = host->window;
    gpu->waits = true;
    return build_device(gpu);
}

int motech_sdl3_gpu_create(const MoTechSdl3GpuHost *host, MoTechSdl3Gpu **out, char *error,
                           size_t error_bytes) {
    int rc = out ? check_host(host) : MOTECH_ERR_INVALID;
    if (rc != MOTECH_OK) {
        return refuse(error, error_bytes, rc, "the host or the place of the device is refused");
    }
    MoTechSdl3Gpu *gpu = (MoTechSdl3Gpu *)calloc(1, sizeof(MoTechSdl3Gpu));
    if (!gpu) {
        return refuse(error, error_bytes, MOTECH_ERR_NOMEM, "no memory for the device");
    }
    rc = open_device(gpu, host);
    if (rc == MOTECH_OK) {
        *out = gpu;
        return rc;
    }
    rc = refuse(error, error_bytes, rc, gpu->core.reason);
    motech_sdl3_gpu_destroy(gpu);
    return rc;
}

/** Releases what the device drew with. */
static void release_objects(MoTechSdl3Gpu *gpu) {
    motech_sdl3_drop_pipelines(gpu->device, &gpu->window_pipelines);
    motech_sdl3_drop_pipelines(gpu->device, &gpu->capture_pipelines);
    for (size_t i = 0; i < MOTECH_SDL3_SHADERS; i++) {
        if (gpu->shaders[i]) {
            SDL_ReleaseGPUShader(gpu->device, gpu->shaders[i]);
        }
    }
    if (gpu->sampler) {
        SDL_ReleaseGPUSampler(gpu->device, gpu->sampler);
    }
    if (gpu->blank) {
        SDL_ReleaseGPUTexture(gpu->device, gpu->blank);
    }
    if (gpu->upright) {
        SDL_ReleaseGPUTexture(gpu->device, gpu->upright);
    }
    drop_corners(gpu);
}

void motech_sdl3_gpu_destroy(MoTechSdl3Gpu *gpu) {
    if (!gpu) {
        return;
    }
    motech_gpu_core_clear(&gpu->core);
    if (!gpu->lost) {
        release_objects(gpu);
    }
    free(gpu);
}

const MoTechGpuApi *motech_sdl3_gpu_api(const MoTechSdl3Gpu *gpu) {
    return gpu ? &gpu->core.api : nullptr;
}

int motech_sdl3_gpu_set_output(MoTechSdl3Gpu *gpu, int32_t width, int32_t height) {
    if (!gpu || gpu->window) {
        return MOTECH_ERR_INVALID;
    }
    if (width < 1 || height < 1) {
        return MOTECH_ERR_INVALID;
    }
    gpu->width = width;
    gpu->height = height;
    return MOTECH_OK;
}

int motech_sdl3_gpu_set_wait(MoTechSdl3Gpu *gpu, bool waits) {
    if (!gpu) {
        return MOTECH_ERR_INVALID;
    }
    gpu->waits = waits;
    return MOTECH_OK;
}

uint64_t motech_sdl3_gpu_presented(const MoTechSdl3Gpu *gpu) {
    return gpu ? gpu->presented : 0;
}
