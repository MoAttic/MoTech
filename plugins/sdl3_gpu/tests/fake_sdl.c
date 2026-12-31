#include "fake_sdl.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FakeSdl g_fake;

/* The objects. Each is an allocation of its own, so the sanitizers see a leak and a late use. */
struct SDL_GPUDevice {
    int unused;
};
struct SDL_Window {
    int unused;
};
struct SDL_GPUShader {
    SDL_GPUShaderStage stage;
};
struct SDL_GPUGraphicsPipeline {
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUColorTargetDescription target;
};
struct SDL_GPUSampler {
    int unused;
};
struct SDL_GPUTexture {
    uint32_t width, height;
    SDL_GPUTextureUsageFlags usage;
};
struct SDL_GPUBuffer {
    uint32_t size;
};
struct SDL_GPUTransferBuffer {
    SDL_GPUTransferBufferUsage usage;
    uint32_t size;
    bool mapped;
    unsigned char *bytes;
};
struct SDL_GPUFence {
    int unused;
};
struct SDL_GPUCommandBuffer {
    bool open, in_pass, has_image;
    unsigned char vertex[FAKE_UNIFORM_BYTES];
    unsigned char fragment[FAKE_UNIFORM_BYTES];
};
struct SDL_GPURenderPass {
    SDL_GPUCommandBuffer *buffer;
    SDL_GPUTexture *into;
    const SDL_GPUGraphicsPipeline *pipeline;
    SDL_Rect scissor;
    SDL_GPUTexture *textures[2];
    uint32_t bound;
    bool has_corners;
};
struct SDL_GPUCopyPass {
    SDL_GPUCommandBuffer *buffer;
};

static SDL_GPUDevice g_device;
static SDL_Window g_window;
static SDL_GPUTexture g_image;
static SDL_GPUCommandBuffer g_buffer;
static SDL_GPURenderPass g_render;
static SDL_GPUCopyPass g_copy;
static void *g_objects[FAKE_OBJECTS];

void fake_reset(void) {
    g_fake = (FakeSdl){.takes = SDL_GPU_SHADERFORMAT_SPIRV,
                       .swapchain = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
                       .window_width = 64,
                       .window_height = 48,
                       .image_width = 64,
                       .image_height = 48};
    g_buffer = (SDL_GPUCommandBuffer){.open = false};
}

SDL_GPUDevice *fake_device(void) {
    return &g_device;
}

SDL_Window *fake_window(void) {
    return &g_window;
}

SDL_GPUTexture *fake_image(void) {
    return &g_image;
}

static void rule(bool kept, const char *what) {
    if (!kept) {
        (void)fprintf(stderr, "SDL forbids: %s\n", what);
        g_fake.misuse++;
    }
}

static bool fails(const char *name) {
    if (!g_fake.fails || strcmp(g_fake.fails, name) != 0) {
        return false;
    }
    return g_fake.fails_after-- <= 0;
}

static void *make(const char *name, size_t bytes) {
    void *object = fails(name) ? nullptr : calloc(1, bytes);
    if (!object) {
        return nullptr;
    }
    size_t at = 0;
    while (at < FAKE_OBJECTS && g_objects[at]) {
        at++;
    }
    rule(at < FAKE_OBJECTS, "more objects than the fake holds");
    if (at < FAKE_OBJECTS) {
        g_objects[at] = object;
    }
    g_fake.live++;
    return object;
}

static void drop(void *object) {
    size_t at = 0;
    while (at < FAKE_OBJECTS && g_objects[at] != object) {
        at++;
    }
    rule(object && at < FAKE_OBJECTS, "the release of what is not there");
    if (object && at < FAKE_OBJECTS) {
        g_objects[at] = nullptr;
        g_fake.live--;
        free(object);
    }
}

void fake_lose(void) {
    for (size_t i = 0; i < FAKE_OBJECTS; i++) {
        free(g_objects[i]);
        g_objects[i] = nullptr;
    }
    g_fake.live = 0;
}

const char *SDL_GetError(void) {
    return "the driver said no";
}

/* Creation. */

SDL_GPUShaderFormat SDL_GetGPUShaderFormats(SDL_GPUDevice *device) {
    rule(device == &g_device, "another device");
    return g_fake.takes;
}

SDL_GPUShader *SDL_CreateGPUShader(SDL_GPUDevice *device, const SDL_GPUShaderCreateInfo *info) {
    rule(device == &g_device && info->code_size > 0, "a shader without code");
    rule((info->format & g_fake.takes) != 0, "a shader format that the device does not take");
    rule((uintptr_t)info->code % sizeof(uint32_t) == 0, "code that is not whole words");
    g_fake.shader_format = info->format;
    SDL_GPUShader *shader = (SDL_GPUShader *)make(__func__, sizeof *shader);
    if (shader) {
        shader->stage = info->stage;
    }
    return shader;
}

void SDL_ReleaseGPUShader(SDL_GPUDevice *device, SDL_GPUShader *shader) {
    (void)device;
    drop(shader);
}

SDL_GPUGraphicsPipeline *
SDL_CreateGPUGraphicsPipeline(SDL_GPUDevice *device,
                              const SDL_GPUGraphicsPipelineCreateInfo *info) {
    (void)device;
    rule(info->vertex_shader->stage == SDL_GPU_SHADERSTAGE_VERTEX,
         "a vertex stage of another kind");
    rule(info->fragment_shader->stage == SDL_GPU_SHADERSTAGE_FRAGMENT,
         "a fragment stage of another kind");
    rule(info->target_info.num_color_targets == 1, "a pipeline without a color target");
    SDL_GPUGraphicsPipeline *pipeline = (SDL_GPUGraphicsPipeline *)make(__func__, sizeof *pipeline);
    if (pipeline) {
        pipeline->info = *info;
        pipeline->target = info->target_info.color_target_descriptions[0];
    }
    return pipeline;
}

void SDL_ReleaseGPUGraphicsPipeline(SDL_GPUDevice *device, SDL_GPUGraphicsPipeline *pipeline) {
    (void)device;
    drop(pipeline);
}

SDL_GPUSampler *SDL_CreateGPUSampler(SDL_GPUDevice *device, const SDL_GPUSamplerCreateInfo *info) {
    (void)device;
    (void)info;
    return (SDL_GPUSampler *)make(__func__, sizeof(SDL_GPUSampler));
}

void SDL_ReleaseGPUSampler(SDL_GPUDevice *device, SDL_GPUSampler *sampler) {
    (void)device;
    drop(sampler);
}

SDL_GPUTexture *SDL_CreateGPUTexture(SDL_GPUDevice *device, const SDL_GPUTextureCreateInfo *info) {
    (void)device;
    rule(info->width > 0 && info->height > 0, "a texture without a side");
    rule(info->layer_count_or_depth == 1 && info->num_levels == 1, "a texture without a level");
    SDL_GPUTexture *texture = (SDL_GPUTexture *)make(__func__, sizeof *texture);
    if (texture) {
        *texture = (SDL_GPUTexture){info->width, info->height, info->usage};
    }
    return texture;
}

void SDL_ReleaseGPUTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture) {
    (void)device;
    drop(texture);
}

SDL_GPUBuffer *SDL_CreateGPUBuffer(SDL_GPUDevice *device, const SDL_GPUBufferCreateInfo *info) {
    (void)device;
    SDL_GPUBuffer *buffer = (SDL_GPUBuffer *)make(__func__, sizeof *buffer);
    if (buffer) {
        buffer->size = info->size;
    }
    return buffer;
}

void SDL_ReleaseGPUBuffer(SDL_GPUDevice *device, SDL_GPUBuffer *buffer) {
    (void)device;
    drop(buffer);
}

/* Transfer. */

SDL_GPUTransferBuffer *SDL_CreateGPUTransferBuffer(SDL_GPUDevice *device,
                                                   const SDL_GPUTransferBufferCreateInfo *info) {
    (void)device;
    rule(info->size > 0, "a transfer buffer without bytes");
    SDL_GPUTransferBuffer *buffer = (SDL_GPUTransferBuffer *)make(__func__, sizeof *buffer);
    unsigned char *bytes = (unsigned char *)calloc(1, info->size);
    if (!bytes || !buffer) {
        rule(bytes != nullptr, "a test without memory");
        free(bytes);
        return nullptr;
    }
    buffer->usage = info->usage;
    buffer->size = info->size;
    buffer->bytes = bytes;
    return buffer;
}

void SDL_ReleaseGPUTransferBuffer(SDL_GPUDevice *device, SDL_GPUTransferBuffer *buffer) {
    (void)device;
    rule(!buffer->mapped, "the release of a mapped buffer");
    free(buffer->bytes);
    drop(buffer);
}

void *SDL_MapGPUTransferBuffer(SDL_GPUDevice *device, SDL_GPUTransferBuffer *buffer, bool cycle) {
    (void)device;
    (void)cycle;
    rule(!buffer->mapped, "a second map");
    if (fails(__func__)) {
        return nullptr;
    }
    buffer->mapped = true;
    return buffer->bytes;
}

void SDL_UnmapGPUTransferBuffer(SDL_GPUDevice *device, SDL_GPUTransferBuffer *buffer) {
    (void)device;
    rule(buffer->mapped, "an unmap without a map");
    buffer->mapped = false;
}

SDL_GPUCopyPass *SDL_BeginGPUCopyPass(SDL_GPUCommandBuffer *buffer) {
    rule(buffer->open && !buffer->in_pass, "a copy pass inside another pass");
    if (fails(__func__)) {
        return nullptr;
    }
    buffer->in_pass = true;
    g_copy.buffer = buffer;
    return &g_copy;
}

void SDL_EndGPUCopyPass(SDL_GPUCopyPass *pass) {
    pass->buffer->in_pass = false;
}

void SDL_UploadToGPUTexture(SDL_GPUCopyPass *pass, const SDL_GPUTextureTransferInfo *from,
                            const SDL_GPUTextureRegion *to, bool cycle) {
    (void)cycle;
    rule(pass->buffer->in_pass && !from->transfer_buffer->mapped, "an upload of mapped memory");
    rule(to->w == to->texture->width && to->h == to->texture->height && to->d == 1,
         "an upload past its texture");
    rule((uint64_t)to->w * to->h * 4 <= from->transfer_buffer->size, "an upload past its buffer");
    g_fake.uploads++;
}

void SDL_UploadToGPUBuffer(SDL_GPUCopyPass *pass, const SDL_GPUTransferBufferLocation *from,
                           const SDL_GPUBufferRegion *to, bool cycle) {
    (void)cycle;
    rule(pass->buffer->in_pass && !from->transfer_buffer->mapped, "an upload of mapped memory");
    rule(to->size > 0 && to->size <= to->buffer->size, "an upload past its buffer");
    rule(to->size <= from->transfer_buffer->size, "an upload past its memory");
    g_fake.corner_bytes = to->size;
    memcpy(g_fake.corners, from->transfer_buffer->bytes,
           to->size < FAKE_CORNER_BYTES ? to->size : FAKE_CORNER_BYTES);
}

void SDL_DownloadFromGPUTexture(SDL_GPUCopyPass *pass, const SDL_GPUTextureRegion *from,
                                const SDL_GPUTextureTransferInfo *to) {
    rule(pass->buffer->in_pass, "a download outside a pass");
    rule(to->transfer_buffer->usage == SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
         "a download into an upload buffer");
    rule(from->x + from->w <= from->texture->width && from->y + from->h <= from->texture->height,
         "a download past its texture");
    /* each pixel says where it lies on the output */
    for (uint32_t i = 0; i < from->w * from->h && (i + 1) * 4 <= to->transfer_buffer->size; i++) {
        uint32_t pixel = 0xff000000u | (from->y + i / from->w) << 12 | (from->x + i % from->w);
        memcpy(to->transfer_buffer->bytes + (size_t)i * 4, &pixel, sizeof pixel);
    }
}

/* Command buffers. */

SDL_GPUCommandBuffer *SDL_AcquireGPUCommandBuffer(SDL_GPUDevice *device) {
    (void)device;
    rule(!g_buffer.open, "a buffer that was never submitted");
    if (fails(__func__)) {
        return nullptr;
    }
    g_buffer = (SDL_GPUCommandBuffer){.open = true};
    return &g_buffer;
}

static void close_buffer(SDL_GPUCommandBuffer *buffer) {
    rule(buffer->open && !buffer->in_pass, "the end of a buffer inside a pass");
    buffer->open = false;
}

bool SDL_SubmitGPUCommandBuffer(SDL_GPUCommandBuffer *buffer) {
    close_buffer(buffer);
    g_fake.submitted++;
    return !fails(__func__);
}

SDL_GPUFence *SDL_SubmitGPUCommandBufferAndAcquireFence(SDL_GPUCommandBuffer *buffer) {
    close_buffer(buffer);
    g_fake.submitted++;
    return (SDL_GPUFence *)make(__func__, sizeof(SDL_GPUFence));
}

bool SDL_CancelGPUCommandBuffer(SDL_GPUCommandBuffer *buffer) {
    rule(!buffer->has_image, "the cancel of a buffer with a swapchain image");
    close_buffer(buffer);
    g_fake.cancelled++;
    return true;
}

bool SDL_WaitForGPUFences(SDL_GPUDevice *device, bool all, SDL_GPUFence *const *fences,
                          Uint32 count) {
    (void)device;
    rule(all && count == 1 && fences[0], "a wait for no fence");
    g_fake.waits_for_fence++;
    return !fails(__func__);
}

void SDL_ReleaseGPUFence(SDL_GPUDevice *device, SDL_GPUFence *fence) {
    (void)device;
    drop(fence);
}

/* Window. */

bool SDL_GetWindowSizeInPixels(SDL_Window *window, int *width, int *height) {
    rule(window == &g_window, "another window");
    if (fails(__func__)) {
        return false;
    }
    *width = g_fake.window_width;
    *height = g_fake.window_height;
    return true;
}

SDL_GPUTextureFormat SDL_GetGPUSwapchainTextureFormat(SDL_GPUDevice *device, SDL_Window *window) {
    (void)device;
    rule(window == &g_window, "another window");
    return g_fake.swapchain;
}

static bool take_image(SDL_GPUCommandBuffer *buffer, SDL_GPUTexture **image, Uint32 *width,
                       Uint32 *height) {
    rule(buffer->open && !buffer->in_pass, "an image inside a pass");
    g_image = (SDL_GPUTexture){g_fake.image_width, g_fake.image_height,
                               SDL_GPU_TEXTUREUSAGE_COLOR_TARGET};
    buffer->has_image = g_fake.image_width > 0;
    *image = buffer->has_image ? &g_image : nullptr;
    *width = g_fake.image_width;
    *height = g_fake.image_height;
    return true;
}

bool SDL_WaitAndAcquireGPUSwapchainTexture(SDL_GPUCommandBuffer *buffer, SDL_Window *window,
                                           SDL_GPUTexture **image, Uint32 *width, Uint32 *height) {
    rule(window == &g_window, "another window");
    g_fake.waited++;
    return !fails(__func__) && take_image(buffer, image, width, height);
}

bool SDL_AcquireGPUSwapchainTexture(SDL_GPUCommandBuffer *buffer, SDL_Window *window,
                                    SDL_GPUTexture **image, Uint32 *width, Uint32 *height) {
    rule(window == &g_window, "another window");
    g_fake.polled++;
    return !fails(__func__) && take_image(buffer, image, width, height);
}

/* Render pass. */

SDL_GPURenderPass *SDL_BeginGPURenderPass(SDL_GPUCommandBuffer *buffer,
                                          const SDL_GPUColorTargetInfo *targets, Uint32 count,
                                          const SDL_GPUDepthStencilTargetInfo *depth) {
    rule(buffer->open && !buffer->in_pass, "a render pass inside another pass");
    rule(count == 1 && !depth && targets->texture, "a render pass without its target");
    rule((targets->texture->usage & SDL_GPU_TEXTUREUSAGE_COLOR_TARGET) != 0,
         "a target without its usage");
    rule(targets->load_op == SDL_GPU_LOADOP_CLEAR && targets->clear_color.a == 1.0f,
         "an output that is not cleared to opaque black");
    if (fails(__func__)) {
        return nullptr;
    }
    buffer->in_pass = true;
    g_render = (SDL_GPURenderPass){
        .buffer = buffer,
        .into = targets->texture,
        .scissor = {0, 0, (int)targets->texture->width, (int)targets->texture->height}};
    return &g_render;
}

void SDL_EndGPURenderPass(SDL_GPURenderPass *pass) {
    pass->buffer->in_pass = false;
}

void SDL_BindGPUGraphicsPipeline(SDL_GPURenderPass *pass, SDL_GPUGraphicsPipeline *pipeline) {
    rule(pass->buffer->in_pass, "a pipeline outside a pass");
    pass->pipeline = pipeline;
}

void SDL_SetGPUScissor(SDL_GPURenderPass *pass, const SDL_Rect *scissor) {
    rule(scissor->x >= 0 && scissor->y >= 0 && scissor->w > 0 && scissor->h > 0 &&
             scissor->x + scissor->w <= (int)pass->into->width &&
             scissor->y + scissor->h <= (int)pass->into->height,
         "a scissor past its target");
    pass->scissor = *scissor;
}

void SDL_BindGPUVertexBuffers(SDL_GPURenderPass *pass, Uint32 slot,
                              const SDL_GPUBufferBinding *bindings, Uint32 count) {
    rule(slot == 0 && count == 1 && bindings->buffer, "a draw without its vertex buffer");
    pass->has_corners = true;
}

void SDL_BindGPUFragmentSamplers(SDL_GPURenderPass *pass, Uint32 slot,
                                 const SDL_GPUTextureSamplerBinding *bindings, Uint32 count) {
    rule(slot == 0 && count <= 2, "a sampler past the shader");
    pass->bound = count;
    for (Uint32 i = 0; i < count && i < 2; i++) {
        rule(bindings[i].texture && bindings[i].sampler, "a texture or a sampler that is missing");
        rule((bindings[i].texture->usage & SDL_GPU_TEXTUREUSAGE_SAMPLER) != 0,
             "a texture without its usage");
        pass->textures[i] = bindings[i].texture;
    }
}

static void push(unsigned char *into, Uint32 slot, const void *data, Uint32 length) {
    rule(slot == 0 && length % 16 == 0 && length <= FAKE_UNIFORM_BYTES,
         "a block that is not std140");
    memset(into, 0, FAKE_UNIFORM_BYTES);
    memcpy(into, data, length < FAKE_UNIFORM_BYTES ? length : FAKE_UNIFORM_BYTES);
}

void SDL_PushGPUVertexUniformData(SDL_GPUCommandBuffer *buffer, Uint32 slot, const void *data,
                                  Uint32 length) {
    push(buffer->vertex, slot, data, length);
}

void SDL_PushGPUFragmentUniformData(SDL_GPUCommandBuffer *buffer, Uint32 slot, const void *data,
                                    Uint32 length) {
    push(buffer->fragment, slot, data, length);
}

void SDL_DrawGPUPrimitives(SDL_GPURenderPass *pass, Uint32 count, Uint32 instances, Uint32 first,
                           Uint32 first_instance) {
    rule(pass->buffer->in_pass && pass->pipeline && pass->bound > 0, "a draw without its state");
    rule(instances == 1 && first_instance == 0, "a draw of no instance");
    if (!pass->pipeline) {
        return;
    }
    const SDL_GPUColorTargetBlendState *blend = &pass->pipeline->target.blend_state;
    FakeDraw *draw = &g_fake.draws[g_fake.draw_count % FAKE_DRAWS];
    *draw = (FakeDraw){.into = pass->into,
                       .format = pass->pipeline->target.format,
                       .strip = pass->pipeline->info.primitive_type ==
                                SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP,
                       .blends = blend->enable_blend,
                       .adds = blend->dst_color_blendfactor == SDL_GPU_BLENDFACTOR_ONE,
                       .scissor = pass->scissor,
                       .textures = {pass->textures[0], pass->textures[1]},
                       .first = first,
                       .count = count};
    rule(draw->strip || pass->has_corners, "an overlay without its corners");
    memcpy(draw->vertex, pass->buffer->vertex, sizeof draw->vertex);
    memcpy(draw->fragment, pass->buffer->fragment, sizeof draw->fragment);
    g_fake.draw_count++;
}
