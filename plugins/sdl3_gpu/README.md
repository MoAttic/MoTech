# SDL3 GPU device

An optional GPU device behind `motech/gpu.h` for a game that draws its own scene with SDL3 GPU on Vulkan, Direct3D 12 or Metal. The game lends the finished picture as a borrowed target. The device shows it with its overlay, and no pixel passes through the CPU. The filters `plugins/crt` and `plugins/oled_care` wrap the table as they wrap any other device.

## Use

```c
MoTechSdl3GpuHost host = {.table = MOTECH_TABLE_HEADER(MoTechSdl3GpuHost),
                          .device = sdl_device,
                          .window = window}; /* claimed by sdl_device */
MoTechSdl3Gpu *gpu = nullptr;
char error[256];
int rc = motech_sdl3_gpu_create(&host, &gpu, error, sizeof error);
const MoTechGpuApi *api = motech_sdl3_gpu_api(gpu); /* or the table of a filter around it */

MoTechGpuCommand loan = {.kind = MOTECH_GPU_BORROW_TARGET,
                         .as.borrow = {.target = 1, .width = w, .height = h, .object = texture}};
MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), &loan, 1, nullptr, 0};
rc = api->replay(api->self, &list);
```

For each picture the game submits the command buffer of its scene and then calls `show` with target 1.

## Rules

- Lend a texture once and show it as often as it changes. When its size changes, send `DESTROY_TARGET`, make the new texture and lend that.
- The texture needs the usage `SAMPLER`, one sample for each pixel and a format that samples as color. Resolve a multisampled scene first.
- SDL textures have row 0 at the top, so `bottom_up` stays 0 for a scene drawn with SDL.
- The device draws no scene. Any command but `BORROW_TARGET` and `DESTROY_TARGET` returns `MOTECH_ERR_UNSUPPORTED`.
- Every call comes from the thread that made the window, as SDL asks for its swapchain.
- The game sets the present mode and the frames in flight with SDL itself. The swapchain is SDR with 8 bits, and any other one is refused.
- A show waits for a free image unless `motech_sdl3_gpu_set_wait` turns that off. `motech_sdl3_gpu_presented` counts the pictures that reached the window.
- A capture draws the show a second time into a texture and waits for the GPU. It is meant for screenshots and tests.
- Without a window the device only serves captures, at the size of `motech_sdl3_gpu_set_output`.

## Build

```sh
cmake -S plugins/sdl3_gpu -B build-sdl3-gpu -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-sdl3-gpu
ctest --test-dir build-sdl3-gpu --output-on-failure
```

The library links no SDL. A game that builds SDL3 in its own tree has the target `SDL3::Headers`, and the plugin takes the headers from there. A build alone uses the headers of SDL 3.2.28 in `vendor/SDL3`.

The test runs on a fake SDL without a driver. To compare the pixels of a real driver with the software device, add `-DMOTECH_SDL3_GPU_BUILD_CHECK=ON` and run `sdl3_gpu_check`. It needs an installed SDL3. `MOTECH_SDL3_GPU_FILTER_DIR` names the folder that holds `crt` and `oled_care` to check both filters around the device as well.

## Shaders

`src/shaders` holds the GLSL and, beside it, the SPIR-V, the DXIL and the Metal source made from it. After a change run `cmake/compile_shaders.cmake`, which names its tools, and commit the result. The build fails while the two do not match. The Metal source has not run on a Mac yet.
