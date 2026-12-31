# CRT filter

An optional plugin that draws the lines of an old television over the finished picture. It wraps the table of any GPU device behind `motech/gpu.h`: the software device, the OpenGL device and `plugins/sdl3_gpu`. It adds one overlay run to a show. It has no shader and no pass, and it allocates only when it is created.

## Use

```c
MoTechCrtFilter *filter = nullptr;
MoTechCrtConfig config;
int rc = motech_crt_create(device, 64, &filter);
rc = rc == MOTECH_OK ? motech_crt_preset(MOTECH_CRT_ON, &config) : rc;
rc = rc == MOTECH_OK ? motech_crt_set_config(filter, &config) : rc;
```

Drive the device through `motech_crt_api(filter)`. The number of the create call is the most overlay runs that one show of the game may hold, and 0 fits a game without an overlay.

## Modes

- Off hands every show through untouched. A new filter is Off.
- On draws the lines. The preset has 240 lines and a depth of 35 percent.

A game may set its own values within the bounds of `motech/crt.h`.

## The rule

- Each line gets the same whole number of output rows: the height of dest divided by the lines, rounded, and at least 3. That is 9 rows at 4K and 5 at 1080p with 240 lines.
- A row keeps `1 - depth * (0.5 + 0.5 * cos(2 * pi * (row + 0.5) / rows))` of its light. The middle of a line keeps almost all of it.
- The light is linear. The color of a pixel is multiplied by the share that is kept to the power of 1 / 2.2.

`motech_crt_rows` and `motech_crt_row_light` give both numbers. The filter draws the rule as black with one alpha for each row, so a pixel is within 1 of 255 of it.

## With OLED Care

The filter chains with `plugins/oled_care`. Each has its own mode, and a game may turn on either, both or none.

```c
rc = motech_oled_care_create(device, 64 + 1, 4096 + 1, &care);
rc = rc == MOTECH_OK ? motech_crt_create(motech_oled_care_api(care), 64, &crt) : rc;
const MoTechGpuApi *api = motech_crt_api(crt);
```

- Give OLED Care room for one run and one quad more, which are the lines.
- The lines move with the picture, so no row of the panel stays bright for good.
- The other order gives the same pixels.

## Behavior

- The lines cover the overlay too, menus included. A game that wants its menu without lines turns the filter Off for that show.
- Black bars around dest stay as they are.
- A capture reads the finished output, so it holds the lines. Use Off for a parity capture.
- The device keeps one small texture for each pair of rows and depth that was shown. Its keys start with `MOTECH_CRT_KEY`, which a game leaves free.
- The filter bends no picture and draws no color mask.

## Build

```sh
cmake -S plugins/crt -B build-crt -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-crt
ctest --test-dir build-crt --output-on-failure
```

The test needs no driver. To compare the pixels of the OpenGL driver of a Linux machine with the software device, add `-DMOTECH_CRT_BUILD_CHECK=ON -DMOTECH_CRT_CARE_DIR=/path/to/plugins/oled_care` and run `crt_gl_check`. It takes each filter alone and both together. `sdl3_gpu_check` does the same for SDL3 GPU.
