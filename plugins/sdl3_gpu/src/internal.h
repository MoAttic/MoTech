#ifndef MOTECH_SDL3_GPU_INTERNAL_H
#define MOTECH_SDL3_GPU_INTERNAL_H

#include <SDL3/SDL_gpu.h>
#include <stddef.h>
#include <stdint.h>

/*
 * The compiled shaders and the pipelines of the device. No title includes this file.
 */

/** The shaders, in the order of cmake/shader_list.cmake. */
typedef enum MoTechSdl3Shader : uint32_t {
    MOTECH_SDL3_SHOW_VERT,
    MOTECH_SDL3_SHOW_FRAG,
    MOTECH_SDL3_OVERLAY_VERT,
    MOTECH_SDL3_OVERLAY_FRAG,
    MOTECH_SDL3_SHADERS
} MoTechSdl3Shader;

/** The number of formats each shader is kept in: SPIR-V, DXIL and Metal source. */
enum { MOTECH_SDL3_FORMATS = 3 };

/** The bytes of one shader in one format. */
typedef struct MoTechSdl3Code {
    const uint8_t *bytes;
    size_t size;
} MoTechSdl3Code;

/** Every shader in every format. The build writes this table from src/shaders. */
extern const MoTechSdl3Code motech_sdl3_codes[MOTECH_SDL3_SHADERS][MOTECH_SDL3_FORMATS];

/** What a pipeline draws: the picture, or a run of the overlay with one of the two blends. */
typedef enum MoTechSdl3Draw : uint32_t {
    MOTECH_SDL3_DRAW_SHOW,
    MOTECH_SDL3_DRAW_OVER,
    MOTECH_SDL3_DRAW_ADD,
    MOTECH_SDL3_DRAWS
} MoTechSdl3Draw;

/** The pipelines for one format of the image that is drawn into. Each is nullptr until made. */
typedef struct MoTechSdl3Pipelines {
    SDL_GPUTextureFormat format;
    SDL_GPUGraphicsPipeline *draws[MOTECH_SDL3_DRAWS];
} MoTechSdl3Pipelines;

/** The slots of the uniform blocks and the samplers. */
enum { MOTECH_SDL3_SLOT = 0, MOTECH_SDL3_SHOWN_TEXTURES = 2 };

/** Makes every shader in a format that the device takes. False when SDL fails, and the ones that
 * were made stay in `out` for the caller to release. */
bool motech_sdl3_make_shaders(SDL_GPUDevice *device, SDL_GPUShader *out[MOTECH_SDL3_SHADERS]);
/** True when the device takes one of the formats that the shaders are kept in. */
bool motech_sdl3_takes_shaders(SDL_GPUDevice *device);
/** Makes the pipelines for a format, unless the set has them. A set of another format is released
 * first. False when SDL fails, and the set then has none. */
bool motech_sdl3_make_pipelines(SDL_GPUDevice *device,
                                SDL_GPUShader *const shaders[MOTECH_SDL3_SHADERS],
                                SDL_GPUTextureFormat format, MoTechSdl3Pipelines *set);
/** Releases the pipelines of a set. */
void motech_sdl3_drop_pipelines(SDL_GPUDevice *device, MoTechSdl3Pipelines *set);

#endif
