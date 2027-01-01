#include <SDL3/SDL.h>
#include <inttypes.h>
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "motech/combiner.h"
#include "motech/shadow.h"

/*
 * Times one kind of draw on the GPU driver of this machine, off screen and with no game. cpu is the
 * processor time over all threads, which is what a software driver takes whatever else runs. wall
 * is what a driver with a GPU goes by.
 *
 *   draw_bench <folder> <case> [picture.ppm]   draws a case of <folder>/cases.txt
 *   draw_bench compare <a.ppm> <b.ppm>         tells how far two pictures differ
 *
 * A line of cases.txt is: name, depth or surface, shader, block, lights, tiles, layers. The folder
 * holds the shaders as SPIR-V and the blocks as text, so a changed shader needs no build of this
 * program, and the shaders of a game run here as well. A block is a list of floats. The word lights
 * stands for the number of lights, the word numbers for 96 floats that count them from 0 and the
 * word combine for two cycles of a combiner: texel times shade, then a blend from the environment
 * color.
 */

enum : uint32_t {
    WIDTH = 1280,
    HEIGHT = 720,
    IMAGE_SIDE = 256,
    ATLAS_SIDE = 2048,
    TILE_SIDE = 256,
    TILES_PER_BODY = 4,
    BODIES = 16,
    BODY_VERTICES = 32 * 24 * 6,
    QUAD_VERTICES = 4,
    MAX_LIGHTS = 96,
    MAX_BLOCK = 512,
    IMAGES = 8,
    TEXEL_BYTES = 4,
    ROUNDS_MIN = 7,
    ROUNDS_MAX = 400,
    LINE = 256,
    NAME = 64
};
constexpr double NS_PER_MS = 1.0e6;
constexpr double TIMED_MS = 600.0;

typedef struct Case {
    char name[NAME], scene[NAME], shader[NAME], block[NAME];
    uint32_t lights, tiles, layers;
} Case;

/* The lights and the tiles as the shaders read them. */
typedef struct Scene {
    MoTechLight lights[MAX_LIGHTS];
    MoTechShadowCaster bodies[BODIES];
    MoTechLightRow rows[MAX_LIGHTS];
    MoTechShadowPlan plan;
} Scene;

typedef struct Bench {
    SDL_GPUDevice *device;
    SDL_GPUTexture *color, *depth, *atlas, *images[IMAGES];
    SDL_GPUSampler *smooth, *exact;
    SDL_GPUBuffer *light_rows, *tile_rows;
    SDL_GPUGraphicsPipeline *surface, *shadow;
    float block[MAX_BLOCK];
    size_t block_count;
    Case what;
    Scene scene;
} Bench;

typedef struct Picture {
    uint32_t width, height;
    size_t size;
    uint8_t *rgb;
} Picture;

[[noreturn]] static void fail(const char *what) {
    (void)fprintf(stderr, "draw_bench: %s: %s\n", what, SDL_GetError());
    exit(1);
}

static void *must(void *made, const char *what) {
    if (!made) {
        fail(what);
    }
    return made;
}

static void hold(bool ok, const char *what) {
    if (!ok) {
        fail(what);
    }
}

static void path_to(char out[LINE], const char *folder, const char *name, const char *end) {
    const int size = snprintf(out, LINE, "%s/%s%s", folder, name, end);
    hold(size > 0 && size < (int)LINE, "a path is too long");
}

/** The processor time of this process over all threads, in nanoseconds. */
static uint64_t cpu_ns(void) {
    struct timespec at = {0};
    hold(clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &at) == 0, "read the processor clock");
    return (uint64_t)at.tv_sec * SDL_NS_PER_SECOND + (uint64_t)at.tv_nsec;
}

/** The memory that this process holds for itself, in KiB. */
static int64_t held_kib(void) {
    (void)malloc_trim(0);
    char line[LINE];
    int64_t kib = 0;
    FILE *file = must(fopen("/proc/self/status", "r"), "open the status of the process");
    while (fgets(line, sizeof line, file)) {
        if (strncmp(line, "RssAnon:", 8) == 0) {
            kib = strtoll(line + 8, nullptr, 10);
        }
    }
    hold(fclose(file) == 0, "close the status");
    return kib;
}

static uint32_t number_of(const char *text) {
    char *end = nullptr;
    const uint64_t value = strtoull(text, &end, 10);
    hold(end != text && *end == 0 && value <= UINT16_MAX, "a case has a bad number");
    return (uint32_t)value;
}

/** Takes the next word of a line, or ends the program. */
static void word_take(char **at, char *out, size_t capacity) {
    char *from = *at + strspn(*at, " \t\n");
    const size_t size = strcspn(from, " \t\n");
    hold(size > 0 && size < capacity, "a case has too few words");
    memcpy(out, from, size);
    out[size] = 0;
    *at = from + size;
}

static Case case_read(const char *folder, const char *name) {
    char path[LINE], line[LINE], number[NAME];
    path_to(path, folder, "cases", ".txt");
    FILE *file = must(fopen(path, "r"), path);
    Case found = {0};
    while (fgets(line, sizeof line, file)) {
        char *at = line;
        if (line[0] == '#' || line[0] == '\n') {
            continue;
        }
        Case one = {0};
        word_take(&at, one.name, sizeof one.name);
        if (strcmp(one.name, name) != 0) {
            continue;
        }
        word_take(&at, one.scene, sizeof one.scene);
        word_take(&at, one.shader, sizeof one.shader);
        word_take(&at, one.block, sizeof one.block);
        word_take(&at, number, sizeof number);
        one.lights = number_of(number);
        word_take(&at, number, sizeof number);
        one.tiles = number_of(number);
        word_take(&at, number, sizeof number);
        one.layers = number_of(number);
        found = one;
    }
    hold(fclose(file) == 0, "close the cases");
    hold(found.name[0] != 0, "no such case");
    hold(found.lights <= MAX_LIGHTS && found.tiles <= MOTECH_SHADOW_MAX_TILES, "a case is too big");
    return found;
}

static void block_put(Bench *b, float value) {
    hold(b->block_count < MAX_BLOCK, "a block is too long");
    b->block[b->block_count++] = value;
}

/** Puts the forms of two cycles into a block. */
static void combine_put(Bench *b) {
    static const float primary[MOTECH_VEC4_FLOATS] = {0.8f, 0.9f, 1.0f, 1.0f};
    static const float environment[MOTECH_VEC4_FLOATS] = {0.1f, 0.2f, 0.3f, 0.5f};
    static const MoTechCombineCycle cycles[2] = {
        {.color = {MOTECH_COMBINE_TEXEL, MOTECH_COMBINE_ZERO, MOTECH_COMBINE_SHADE,
                   MOTECH_COMBINE_ZERO},
         .alpha = {MOTECH_COMBINE_TEXEL, MOTECH_COMBINE_ZERO, MOTECH_COMBINE_SHADE,
                   MOTECH_COMBINE_ZERO}},
        {.color = {MOTECH_COMBINE_LAST, MOTECH_COMBINE_ENVIRONMENT, MOTECH_COMBINE_PRIMARY,
                   MOTECH_COMBINE_ENVIRONMENT},
         .alpha = {MOTECH_COMBINE_LAST, MOTECH_COMBINE_ZERO, MOTECH_COMBINE_ONE,
                   MOTECH_COMBINE_ZERO}}};
    for (size_t i = 0; i < 2; i++) {
        MoTechCombineForms forms = {0};
        hold(motech_combine_pack(&cycles[i], primary, environment, &forms) == MOTECH_OK,
             "pack a combiner");
        for (size_t at = 0; at < MOTECH_COMBINE_CYCLE_ROWS * MOTECH_VEC4_FLOATS; at++) {
            block_put(b, forms.rows[at / MOTECH_VEC4_FLOATS][at % MOTECH_VEC4_FLOATS]);
        }
    }
}

static void block_read(Bench *b, const char *folder) {
    char path[LINE];
    path_to(path, folder, b->what.block, ".block");
    size_t size = 0;
    char *text = must(SDL_LoadFile(path, &size), path);
    char *rest = nullptr;
    for (char *word = SDL_strtok_r(text, " \t\n", &rest); word;
         word = SDL_strtok_r(nullptr, " \t\n", &rest)) {
        if (strcmp(word, "lights") == 0) {
            block_put(b, (float)b->what.lights);
        } else if (strcmp(word, "combine") == 0) {
            combine_put(b);
        } else if (strcmp(word, "numbers") == 0) {
            for (uint32_t i = 0; i < MAX_LIGHTS; i++) {
                block_put(b, (float)i);
            }
        } else {
            char *end = nullptr;
            const float value = strtof(word, &end);
            hold(end != word && *end == 0, "a block has a bad float");
            block_put(b, value);
        }
    }
    SDL_free(text);
}

/** Sets lamps in rows over the floor and bodies between them, and plans their shadows. */
static void scene_make(Scene *s, const Case *what) {
    constexpr float ACROSS = 2000.0f, DOWN = 1125.0f, LAMP_HEIGHT = 200.0f, LAMP_RANGE = 750.0f;
    constexpr uint32_t ROW = 8;
    for (uint32_t i = 0; i < what->lights; i++) {
        const uint32_t place = i * 5u % MAX_LIGHTS;
        s->lights[i] = (MoTechLight){
            .type = MOTECH_LIGHT_POINT,
            .position = {((float)(place % ROW) + 0.5f) / (float)ROW * ACROSS - ACROSS / 2.0f,
                         LAMP_HEIGHT, ((float)(place / ROW) + 0.5f) / 12.0f * DOWN - DOWN / 2.0f},
            .color = {1.0f, 0.9f, 0.8f},
            .intensity = 20000.0f,
            .attenuation = motech_attenuation_inverse_square(LAMP_RANGE)};
    }
    for (uint32_t i = 0; i < BODIES; i++) {
        s->bodies[i] = (MoTechShadowCaster){
            .center = {((float)(i % 4u) + 0.4f) / 4.0f * ACROSS - ACROSS / 2.0f, 45.0f,
                       ((float)(i / 4u) + 0.6f) / 4.0f * DOWN - DOWN / 2.0f},
            .radius = 50.0f,
            .id = i};
    }
    if (what->tiles > 0) {
        const MoTechVec3 eye = {0.0f, 400.0f, 0.0f};
        const MoTechShadowRequest request = {
            .lights = s->lights,
            .casters = s->bodies,
            .eyes = &eye,
            .light_count = what->lights,
            .caster_count = BODIES,
            .eye_count = 1,
            .budget = {.atlas_side = ATLAS_SIDE,
                       .tile_side_max = TILE_SIDE,
                       .tile_side_min = TILE_SIDE,
                       .tile_count = what->tiles,
                       .tiles_per_caster = SDL_min(what->tiles, TILES_PER_BODY),
                       .throw_length = 300.0f}};
        hold(motech_shadow_plan(&request, &s->plan) == MOTECH_OK, "plan the shadows");
    }
    for (uint32_t i = 0; i < what->lights; i++) {
        hold(motech_light_pack(&s->lights[i], i, nullptr, &s->plan, &s->rows[i]) == MOTECH_OK,
             "pack a light");
    }
}

static SDL_GPUShader *shader_load(const Bench *b, const char *folder, const char *name,
                                  SDL_GPUShaderStage stage) {
    char path[LINE];
    path_to(path, folder, name, ".spv");
    size_t size = 0;
    uint8_t *code = must(SDL_LoadFile(path, &size), path);
    const bool vertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;
    const SDL_GPUShaderCreateInfo info = {.code_size = size,
                                          .code = code,
                                          .entrypoint = "main",
                                          .format = SDL_GPU_SHADERFORMAT_SPIRV,
                                          .stage = stage,
                                          .num_samplers = vertex ? 0u : IMAGES,
                                          .num_storage_buffers = vertex ? 0u : 2u,
                                          .num_uniform_buffers = 1};
    SDL_GPUShader *made = must(SDL_CreateGPUShader(b->device, &info), name);
    SDL_free(code);
    return made;
}

static SDL_GPUGraphicsPipeline *pipeline_make(const Bench *b, const char *folder,
                                              const char *vertex, const char *fragment,
                                              bool colored) {
    SDL_GPUShader *stages[2] = {shader_load(b, folder, vertex, SDL_GPU_SHADERSTAGE_VERTEX),
                                shader_load(b, folder, fragment, SDL_GPU_SHADERSTAGE_FRAGMENT)};
    const SDL_GPUColorTargetDescription color = {.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM};
    const SDL_GPUGraphicsPipelineCreateInfo info = {
        .vertex_shader = stages[0],
        .fragment_shader = stages[1],
        .primitive_type =
            colored ? SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP : SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {.enable_depth_clip = true},
        .depth_stencil_state = {.compare_op = SDL_GPU_COMPAREOP_LESS,
                                .enable_depth_test = true,
                                .enable_depth_write = true},
        .target_info = {.color_target_descriptions = &color,
                        .num_color_targets = colored ? 1u : 0u,
                        .depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                        .has_depth_stencil_target = true}};
    SDL_GPUGraphicsPipeline *made =
        must(SDL_CreateGPUGraphicsPipeline(b->device, &info), "make a pipeline");
    SDL_ReleaseGPUShader(b->device, stages[0]);
    SDL_ReleaseGPUShader(b->device, stages[1]);
    return made;
}

static SDL_GPUTexture *texture_make(const Bench *b, SDL_GPUTextureFormat format,
                                    SDL_GPUTextureUsageFlags usage, uint32_t width,
                                    uint32_t height) {
    const SDL_GPUTextureCreateInfo info = {.type = SDL_GPU_TEXTURETYPE_2D,
                                           .format = format,
                                           .usage = usage,
                                           .width = width,
                                           .height = height,
                                           .layer_count_or_depth = 1,
                                           .num_levels = 1};
    return must(SDL_CreateGPUTexture(b->device, &info), "make a texture");
}

/** The texel of an image: 0 and 5 are pictures, 2 is a bake, 3 a visibility, 4 and 6 are normals.
 */
static void texel_make(uint8_t out[TEXEL_BYTES], uint32_t image, uint32_t x, uint32_t y) {
    const double wave = sin((double)x * 0.2) * sin((double)y * 0.17);
    const uint8_t shade = (uint8_t)(128.0 + 90.0 * wave);
    memset(out, UINT8_MAX, TEXEL_BYTES);
    if (image == 0 || image == 5) {
        out[0] = shade;
        out[1] = (uint8_t)(x ^ y);
        out[3] = (uint8_t)(x % 64u < 8u && y % 64u < 8u ? 0u : UINT8_MAX);
    } else if (image == 2) {
        memset(out, (int)(60u + y / 4u), 3);
    } else if (image == 4 || image == 6) {
        out[0] = (uint8_t)(128.0 + 40.0 * wave);
        out[1] = (uint8_t)(128.0 - 32.0 * wave);
    }
}

static SDL_GPUBuffer *buffer_make(const Bench *b, uint32_t size) {
    const SDL_GPUBufferCreateInfo info = {.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
                                          .size = size};
    return must(SDL_CreateGPUBuffer(b->device, &info), "make a buffer");
}

/** Makes what every case reads and sends its bytes to the GPU. */
static void resources_make(Bench *b) {
    constexpr uint32_t IMAGE_BYTES = IMAGE_SIDE * IMAGE_SIDE * TEXEL_BYTES;
    constexpr uint32_t ROW_BYTES = sizeof b->scene.rows, TILE_BYTES = sizeof b->scene.plan.tiles;
    b->color = texture_make(b, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                            SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, WIDTH, HEIGHT);
    b->depth = texture_make(b, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                            SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, WIDTH, HEIGHT);
    b->atlas =
        texture_make(b, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                     SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
                     ATLAS_SIDE, ATLAS_SIDE);
    const SDL_GPUSamplerCreateInfo smooth = {.min_filter = SDL_GPU_FILTER_LINEAR,
                                             .mag_filter = SDL_GPU_FILTER_LINEAR};
    const SDL_GPUSamplerCreateInfo exact = {
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE};
    b->smooth = must(SDL_CreateGPUSampler(b->device, &smooth), "make a sampler");
    b->exact = must(SDL_CreateGPUSampler(b->device, &exact), "make a sampler");
    b->light_rows = buffer_make(b, ROW_BYTES);
    b->tile_rows = buffer_make(b, TILE_BYTES);
    const SDL_GPUTransferBufferCreateInfo info = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                                  .size = IMAGES * IMAGE_BYTES + ROW_BYTES +
                                                          TILE_BYTES};
    SDL_GPUTransferBuffer *sent = must(SDL_CreateGPUTransferBuffer(b->device, &info), "upload");
    uint8_t *bytes = must(SDL_MapGPUTransferBuffer(b->device, sent, false), "map the upload");
    for (uint32_t i = 0; i < IMAGES * IMAGE_SIDE * IMAGE_SIDE; i++) {
        texel_make(bytes + (size_t)i * TEXEL_BYTES, i / (IMAGE_SIDE * IMAGE_SIDE), i % IMAGE_SIDE,
                   i / IMAGE_SIDE % IMAGE_SIDE);
    }
    memcpy(bytes + (size_t)IMAGES * IMAGE_BYTES, b->scene.rows, ROW_BYTES);
    memcpy(bytes + (size_t)IMAGES * IMAGE_BYTES + ROW_BYTES, b->scene.plan.tiles, TILE_BYTES);
    SDL_UnmapGPUTransferBuffer(b->device, sent);
    SDL_GPUCommandBuffer *list = must(SDL_AcquireGPUCommandBuffer(b->device), "begin the upload");
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(list);
    for (uint32_t i = 0; i < IMAGES; i++) {
        b->images[i] = texture_make(b, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                    SDL_GPU_TEXTUREUSAGE_SAMPLER, IMAGE_SIDE, IMAGE_SIDE);
        const SDL_GPUTextureTransferInfo from = {.transfer_buffer = sent,
                                                 .offset = i * IMAGE_BYTES};
        const SDL_GPUTextureRegion to = {
            .texture = b->images[i], .w = IMAGE_SIDE, .h = IMAGE_SIDE, .d = 1};
        SDL_UploadToGPUTexture(copy, &from, &to, false);
    }
    const SDL_GPUTransferBufferLocation rows = {.transfer_buffer = sent,
                                                .offset = IMAGES * IMAGE_BYTES};
    const SDL_GPUBufferRegion row_place = {.buffer = b->light_rows, .size = ROW_BYTES};
    SDL_UploadToGPUBuffer(copy, &rows, &row_place, false);
    const SDL_GPUTransferBufferLocation tiles = {.transfer_buffer = sent,
                                                 .offset = IMAGES * IMAGE_BYTES + ROW_BYTES};
    const SDL_GPUBufferRegion tile_place = {.buffer = b->tile_rows, .size = TILE_BYTES};
    SDL_UploadToGPUBuffer(copy, &tiles, &tile_place, false);
    SDL_EndGPUCopyPass(copy);
    hold(SDL_SubmitGPUCommandBuffer(list), "send the upload");
    SDL_ReleaseGPUTransferBuffer(b->device, sent);
}

static void images_bind(const Bench *b, SDL_GPURenderPass *pass, bool atlas) {
    SDL_GPUTextureSamplerBinding images[IMAGES];
    for (uint32_t i = 0; i < IMAGES; i++) {
        images[i] = (SDL_GPUTextureSamplerBinding){.texture = b->images[i], .sampler = b->smooth};
    }
    if (atlas) {
        images[1] = (SDL_GPUTextureSamplerBinding){.texture = b->atlas, .sampler = b->exact};
    }
    SDL_GPUBuffer *const rows[2] = {b->light_rows, b->tile_rows};
    SDL_BindGPUFragmentSamplers(pass, 0, images, IMAGES);
    SDL_BindGPUFragmentStorageBuffers(pass, 0, rows, 2);
}

/** Draws every body into its tiles. */
static void shadows_draw(const Bench *b, SDL_GPUCommandBuffer *list) {
    const SDL_GPUDepthStencilTargetInfo depth = {.texture = b->atlas,
                                                 .clear_depth = 1.0f,
                                                 .load_op = SDL_GPU_LOADOP_CLEAR,
                                                 .store_op = SDL_GPU_STOREOP_STORE};
    SDL_GPURenderPass *pass = must(SDL_BeginGPURenderPass(list, nullptr, 0, &depth), "shadow pass");
    SDL_BindGPUGraphicsPipeline(pass, b->shadow);
    images_bind(b, pass, false);
    for (uint32_t i = 0; i < b->scene.plan.tile_count; i++) {
        const MoTechShadowTile *tile = &b->scene.plan.tiles[i];
        const float side = (float)ATLAS_SIDE;
        const SDL_GPUViewport view = {tile->offset[0] * side,
                                      tile->offset[1] * side,
                                      tile->scale * side,
                                      tile->scale * side,
                                      0.0f,
                                      1.0f};
        const SDL_Rect cut = {(int)view.x, (int)view.y, (int)view.w, (int)view.h};
        const MoTechVec3 at = b->scene.bodies[(uint32_t)tile->caster].center;
        float block[MOTECH_MATRIX_FLOATS + 4] = {0};
        memcpy(block, tile->world_to_clip, sizeof tile->world_to_clip);
        block[MOTECH_MATRIX_FLOATS] = at.x;
        block[MOTECH_MATRIX_FLOATS + 2] = at.z;
        SDL_SetGPUViewport(pass, &view);
        SDL_SetGPUScissor(pass, &cut);
        SDL_PushGPUVertexUniformData(list, 0, block, sizeof block);
        SDL_DrawGPUPrimitives(pass, BODY_VERTICES, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
}

/** Draws the layers of the case from the nearest to the farthest. No layers only clear the picture.
 */
static void surface_draw(const Bench *b, SDL_GPUCommandBuffer *list, uint32_t layers) {
    const SDL_GPUColorTargetInfo color = {
        .texture = b->color, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE};
    const SDL_GPUDepthStencilTargetInfo depth = {.texture = b->depth,
                                                 .clear_depth = 1.0f,
                                                 .load_op = SDL_GPU_LOADOP_CLEAR,
                                                 .store_op = SDL_GPU_STOREOP_DONT_CARE};
    SDL_GPURenderPass *pass = must(SDL_BeginGPURenderPass(list, &color, 1, &depth), "surface pass");
    if (layers > 0) {
        SDL_BindGPUGraphicsPipeline(pass, b->surface);
        images_bind(b, pass, true);
        SDL_PushGPUFragmentUniformData(list, 0, b->block,
                                       (uint32_t)(b->block_count * sizeof b->block[0]));
    }
    for (uint32_t i = 0; i < layers; i++) {
        const float layer[4] = {0.1f + 0.8f * (float)i / (float)layers, 8.0f};
        SDL_PushGPUVertexUniformData(list, 0, layer, sizeof layer);
        SDL_DrawGPUPrimitives(pass, QUAD_VERTICES, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
}

static void finish(const Bench *b, SDL_GPUCommandBuffer *list) {
    SDL_GPUFence *fence = must(SDL_SubmitGPUCommandBufferAndAcquireFence(list), "send a picture");
    hold(SDL_WaitForGPUFences(b->device, true, &fence, 1), "wait for a picture");
    SDL_ReleaseGPUFence(b->device, fence);
}

/** What a picture took, in milliseconds. */
typedef struct Took {
    double cpu, wall;
} Took;

/** Draws once what the case times. */
static Took round_time(const Bench *b, bool shadows) {
    SDL_GPUCommandBuffer *list = must(SDL_AcquireGPUCommandBuffer(b->device), "begin a picture");
    const uint64_t start = SDL_GetTicksNS(), cpu = cpu_ns();
    if (shadows) {
        shadows_draw(b, list);
    } else {
        surface_draw(b, list, b->what.layers);
    }
    finish(b, list);
    return (Took){.cpu = (double)(cpu_ns() - cpu) / NS_PER_MS,
                  .wall = (double)(SDL_GetTicksNS() - start) / NS_PER_MS};
}

static int by_size(const void *left, const void *right) {
    const double a = *(const double *)left;
    const double b = *(const double *)right;
    return (a > b) - (a < b);
}

static void picture_write(const Bench *b, const char *path, bool shadows) {
    const uint32_t width = shadows ? ATLAS_SIDE : WIDTH;
    const uint32_t height = shadows ? ATLAS_SIDE : HEIGHT;
    const SDL_GPUTransferBufferCreateInfo info = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                                  .size = width * height * TEXEL_BYTES};
    SDL_GPUTransferBuffer *read = must(SDL_CreateGPUTransferBuffer(b->device, &info), "download");
    SDL_GPUCommandBuffer *list = must(SDL_AcquireGPUCommandBuffer(b->device), "begin a download");
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(list);
    const SDL_GPUTextureRegion from = {
        .texture = shadows ? b->atlas : b->color, .w = width, .h = height, .d = 1};
    const SDL_GPUTextureTransferInfo to = {.transfer_buffer = read};
    SDL_DownloadFromGPUTexture(copy, &from, &to);
    SDL_EndGPUCopyPass(copy);
    finish(b, list);
    const uint8_t *texels = must(SDL_MapGPUTransferBuffer(b->device, read, false), "map it");
    FILE *file = must(fopen(path, "wb"), path);
    (void)fprintf(file, "P6 %u %u 255\n", width, height);
    for (size_t i = 0; i < (size_t)width * height; i++) {
        hold(fwrite(texels + i * TEXEL_BYTES, 3, 1, file) == 1, "write the picture");
    }
    hold(fclose(file) == 0, "close the picture");
    SDL_UnmapGPUTransferBuffer(b->device, read);
    SDL_ReleaseGPUTransferBuffer(b->device, read);
}

static void case_run(Bench *b, const char *folder, const char *picture) {
    const bool shadows = strcmp(b->what.scene, "depth") == 0;
    const uint32_t layers = b->what.layers;
    scene_make(&b->scene, &b->what);
    resources_make(b);
    SDL_GPUCommandBuffer *list = must(SDL_AcquireGPUCommandBuffer(b->device), "begin");
    b->shadow =
        pipeline_make(b, folder, "depth_vert", shadows ? b->what.shader : "depth_solid", false);
    if (!shadows && b->what.tiles > 0) {
        shadows_draw(b, list);
    }
    surface_draw(b, list, 0);
    finish(b, list);
    const int64_t before = held_kib();
    const uint64_t start = SDL_GetTicksNS();
    if (!shadows) {
        b->surface = pipeline_make(b, folder, "stage_vert", b->what.shader, true);
    }
    (void)round_time(b, shadows);
    const double first = (double)(SDL_GetTicksNS() - start) / NS_PER_MS;
    const int64_t taken = held_kib() - before;
    static double cpu[ROUNDS_MAX], wall[ROUNDS_MAX];
    size_t count = 0;
    for (double spent = 0.0; count < ROUNDS_MAX && (count < ROUNDS_MIN || spent < TIMED_MS);
         count++) {
        const Took took = round_time(b, shadows);
        cpu[count] = took.cpu;
        wall[count] = took.wall;
        spent += took.wall;
    }
    qsort(cpu, count, sizeof cpu[0], by_size);
    qsort(wall, count, sizeof wall[0], by_size);
    (void)printf("%-18s lights %2u tiles %2u layers %2u  cpu best %8.2f median %8.2f ms  wall best "
                 "%8.2f ms  "
                 "first %7.1f ms  held %6" PRId64 " KiB\n",
                 b->what.name, b->what.lights, b->scene.plan.tile_count, layers, cpu[0],
                 cpu[count / 2], wall[0], first, taken);
    if (picture) {
        picture_write(b, picture, shadows);
    }
}

static Picture picture_read(const char *path) {
    size_t size = 0;
    char *bytes = must(SDL_LoadFile(path, &size), path);
    char *at = bytes + 2;
    hold(size > 2 && memcmp(bytes, "P6", 2) == 0, "no picture");
    const uint32_t width = (uint32_t)strtoul(at, &at, 10);
    const uint32_t height = (uint32_t)strtoul(at, &at, 10);
    hold(strtoul(at, &at, 10) == UINT8_MAX, "a picture has no bytes");
    at++;
    const size_t texels = (size_t)width * height * 3u;
    hold((size_t)(at - bytes) + texels == size, "a picture is cut short");
    return (Picture){.width = width, .height = height, .size = texels, .rgb = (uint8_t *)at};
}

static int compare(const char *left, const char *right) {
    const Picture a = picture_read(left);
    const Picture b = picture_read(right);
    hold(a.width == b.width && a.height == b.height, "the pictures have two sizes");
    int most = 0;
    size_t off = 0, far = 0;
    for (size_t i = 0; i < a.size; i++) {
        const int gap = abs((int)a.rgb[i] - (int)b.rgb[i]);
        most = gap > most ? gap : most;
        off += gap > 0 ? 1u : 0u;
        far += gap > 2 ? 1u : 0u;
    }
    (void)printf("most %d of 255, %zu of %zu channels differ, %zu by more than 2\n", most, off,
                 a.size, far);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && strcmp(argv[1], "compare") == 0) {
        return compare(argv[2], argv[3]);
    }
    if (argc != 3 && argc != 4) {
        (void)fprintf(stderr, "usage: draw_bench <folder> <case> [picture.ppm]\n"
                              "       draw_bench compare <a.ppm> <b.ppm>\n");
        return 2;
    }
    static Bench bench;
    bench.what = case_read(argv[1], argv[2]);
    block_read(&bench, argv[1]);
    hold(SDL_Init(SDL_INIT_VIDEO), "start SDL");
    bench.device =
        must(SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr), "open a GPU");
    case_run(&bench, argv[1], argc == 4 ? argv[3] : nullptr);
    return 0;
}
