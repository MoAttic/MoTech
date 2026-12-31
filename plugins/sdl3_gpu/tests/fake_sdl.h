#ifndef MOTECH_SDL3_GPU_FAKE_SDL_H
#define MOTECH_SDL3_GPU_FAKE_SDL_H

#include <SDL3/SDL_gpu.h>

/*
 * An SDL3 GPU without a driver. It answers the calls of the device under test, keeps what each draw
 * read, fails one named function on demand and counts every use that the real SDL forbids.
 */

enum { FAKE_DRAWS = 16, FAKE_UNIFORM_BYTES = 64, FAKE_CORNER_BYTES = 4096, FAKE_OBJECTS = 64 };

/* What one draw read. */
typedef struct FakeDraw {
    SDL_GPUTexture *into;
    SDL_GPUTextureFormat format; /* of the pipeline */
    bool strip, blends, adds;
    SDL_Rect scissor;
    SDL_GPUTexture *textures[2];
    uint32_t first, count;
    unsigned char vertex[FAKE_UNIFORM_BYTES];
    unsigned char fragment[FAKE_UNIFORM_BYTES];
} FakeDraw;

/* The state of the fake. A test writes the first part and reads the second. */
typedef struct FakeSdl {
    const char *fails; /* the name of the function that fails, or nullptr */
    int fails_after;   /* the calls of it that still work */
    SDL_GPUShaderFormat takes;
    SDL_GPUTextureFormat swapchain;
    int window_width, window_height;
    uint32_t image_width, image_height; /* 0 for no image */

    int misuse; /* uses that SDL forbids */
    int live;   /* objects made and not released */
    int submitted, cancelled, waited, polled, waits_for_fence;
    int uploads; /* textures that got pixels */
    uint32_t draw_count;
    FakeDraw draws[FAKE_DRAWS];
    SDL_GPUShaderFormat shader_format;
    unsigned char corners[FAKE_CORNER_BYTES]; /* the last bytes sent to a vertex buffer */
    uint32_t corner_bytes;
} FakeSdl;

extern FakeSdl g_fake;

/* Starts over with a driver that works: Vulkan, an SDR swapchain and a window of 64 by 48. */
void fake_reset(void);
/* Frees every object, as the end of the real device does. */
void fake_lose(void);
/* The device and the window of the title. */
SDL_GPUDevice *fake_device(void);
SDL_Window *fake_window(void);
/* The image of the swapchain. */
SDL_GPUTexture *fake_image(void);

#endif
