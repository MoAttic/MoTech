#include "internal.h"

#include "motech/gpu_backend.h"
#include "motech/profiler.h"

/**
 * @module The shaders and pipelines of the SDL3 GPU device. A pipeline belongs to one format of the
 * image it draws into, so the window and a capture each have a set.
 */

/** One format of the shaders and the name of their entry point in it. */
typedef struct FormatRow {
    SDL_GPUShaderFormat format;
    const char *entry;
} FormatRow;

/** The formats in the order of the columns of motech_sdl3_codes. */
static const FormatRow FORMATS[MOTECH_SDL3_FORMATS] = {{SDL_GPU_SHADERFORMAT_SPIRV, "main"},
                                                       {SDL_GPU_SHADERFORMAT_DXIL, "main"},
                                                       {SDL_GPU_SHADERFORMAT_MSL, "main0"}};

/** The stage of a shader and what it reads. */
typedef struct ShaderRow {
    SDL_GPUShaderStage stage;
    uint32_t samplers, uniforms;
} ShaderRow;

/** The shaders in the order of MoTechSdl3Shader. */
static const ShaderRow SHADERS[MOTECH_SDL3_SHADERS] = {
    [MOTECH_SDL3_SHOW_VERT] = {SDL_GPU_SHADERSTAGE_VERTEX, 0, 0},
    [MOTECH_SDL3_SHOW_FRAG] = {SDL_GPU_SHADERSTAGE_FRAGMENT, MOTECH_SDL3_SHOWN_TEXTURES, 1},
    [MOTECH_SDL3_OVERLAY_VERT] = {SDL_GPU_SHADERSTAGE_VERTEX, 0, 1},
    [MOTECH_SDL3_OVERLAY_FRAG] = {SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1}};

/** The column of the first format that the device takes, or MOTECH_SDL3_FORMATS. */
static size_t format_of(SDL_GPUDevice *device) {
    SDL_GPUShaderFormat taken = SDL_GetGPUShaderFormats(device);
    size_t column = 0;
    while (column < MOTECH_SDL3_FORMATS && (taken & FORMATS[column].format) == 0) {
        column++;
    }
    return column;
}

bool motech_sdl3_takes_shaders(SDL_GPUDevice *device) {
    return format_of(device) < MOTECH_SDL3_FORMATS;
}

bool motech_sdl3_make_shaders(SDL_GPUDevice *device, SDL_GPUShader *out[MOTECH_SDL3_SHADERS]) {
    size_t column = format_of(device);
    if (column >= MOTECH_SDL3_FORMATS) {
        return false;
    }
    for (size_t i = 0; i < MOTECH_SDL3_SHADERS; i++) {
        const MoTechSdl3Code *code = &motech_sdl3_codes[i][column];
        SDL_GPUShaderCreateInfo info = {.code_size = code->size,
                                        .code = code->bytes,
                                        .entrypoint = FORMATS[column].entry,
                                        .format = FORMATS[column].format,
                                        .stage = SHADERS[i].stage,
                                        .num_samplers = SHADERS[i].samplers,
                                        .num_uniform_buffers = SHADERS[i].uniforms};
        /* SDL does not say whether a cache of the driver had the code, so it counts as cold */
        MOTECH_PROFILE_COMPILE_BEGIN(shader_zone, "Shader Compile", MOTECH_PROFILE_TAG_GPU);
        out[i] = SDL_CreateGPUShader(device, &info);
        MOTECH_PROFILE_COMPILE_END(shader_zone, MOTECH_PROFILE_SHADER);
        if (!out[i]) {
            return false;
        }
    }
    return true;
}

/** The blend of a run. The output keeps its alpha, so it stays opaque. */
static SDL_GPUColorTargetBlendState blend_of(MoTechSdl3Draw draw) {
    if (draw == MOTECH_SDL3_DRAW_SHOW) {
        return (SDL_GPUColorTargetBlendState){.enable_blend = false};
    }
    bool adds = draw == MOTECH_SDL3_DRAW_ADD;
    return (SDL_GPUColorTargetBlendState){
        .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
        .dst_color_blendfactor =
            adds ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        .color_blend_op = SDL_GPU_BLENDOP_ADD,
        .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,
        .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
        .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
        .color_write_mask =
            SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B,
        .enable_blend = true,
        .enable_color_write_mask = true};
}

/** Makes the pipeline of one draw for a format. */
static SDL_GPUGraphicsPipeline *make_pipeline(SDL_GPUDevice *device,
                                              SDL_GPUShader *const shaders[MOTECH_SDL3_SHADERS],
                                              SDL_GPUTextureFormat format, MoTechSdl3Draw draw) {
    static const SDL_GPUVertexBufferDescription buffer = {.slot = MOTECH_SDL3_SLOT,
                                                          .pitch = sizeof(MoTechGpuCorner),
                                                          .input_rate =
                                                              SDL_GPU_VERTEXINPUTRATE_VERTEX};
    static const SDL_GPUVertexAttribute attributes[] = {
        {0, MOTECH_SDL3_SLOT, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(MoTechGpuCorner, x)},
        {1, MOTECH_SDL3_SLOT, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(MoTechGpuCorner, u)},
        {2, MOTECH_SDL3_SLOT, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(MoTechGpuCorner, color)},
        {3, MOTECH_SDL3_SLOT, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, offsetof(MoTechGpuCorner, range)}};
    const SDL_GPUColorTargetDescription target = {.format = format, .blend_state = blend_of(draw)};
    SDL_GPUGraphicsPipelineCreateInfo info = {
        .vertex_shader = shaders[MOTECH_SDL3_SHOW_VERT],
        .fragment_shader = shaders[MOTECH_SDL3_SHOW_FRAG],
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP,
        .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL,
                             .cull_mode = SDL_GPU_CULLMODE_NONE,
                             .enable_depth_clip = true},
        .target_info = {.color_target_descriptions = &target, .num_color_targets = 1}};
    if (draw != MOTECH_SDL3_DRAW_SHOW) {
        info.vertex_shader = shaders[MOTECH_SDL3_OVERLAY_VERT];
        info.fragment_shader = shaders[MOTECH_SDL3_OVERLAY_FRAG];
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.vertex_input_state = (SDL_GPUVertexInputState){
            .vertex_buffer_descriptions = &buffer,
            .num_vertex_buffers = 1,
            .vertex_attributes = attributes,
            .num_vertex_attributes = sizeof attributes / sizeof attributes[0]};
    }
    MOTECH_PROFILE_COMPILE_BEGIN(pipeline_zone, "Pipeline Compile", MOTECH_PROFILE_TAG_GPU);
    SDL_GPUGraphicsPipeline *pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    MOTECH_PROFILE_COMPILE_END(pipeline_zone, MOTECH_PROFILE_PIPELINE);
    return pipeline;
}

void motech_sdl3_drop_pipelines(SDL_GPUDevice *device, MoTechSdl3Pipelines *set) {
    for (size_t i = 0; i < MOTECH_SDL3_DRAWS; i++) {
        if (set->draws[i]) {
            SDL_ReleaseGPUGraphicsPipeline(device, set->draws[i]);
        }
    }
    *set = (MoTechSdl3Pipelines){.format = SDL_GPU_TEXTUREFORMAT_INVALID};
}

bool motech_sdl3_make_pipelines(SDL_GPUDevice *device,
                                SDL_GPUShader *const shaders[MOTECH_SDL3_SHADERS],
                                SDL_GPUTextureFormat format, MoTechSdl3Pipelines *set) {
    if (set->format == format) {
        return true;
    }
    motech_sdl3_drop_pipelines(device, set);
    for (uint32_t i = 0; i < MOTECH_SDL3_DRAWS; i++) {
        set->draws[i] = make_pipeline(device, shaders, format, (MoTechSdl3Draw)i);
        if (!set->draws[i]) {
            motech_sdl3_drop_pipelines(device, set);
            return false;
        }
    }
    set->format = format;
    return true;
}
