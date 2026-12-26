# OLED health filter

An optional plugin that lowers the wear of static elements on an OLED screen. It wraps the table of any GPU device behind `motech/gpu.h` and changes only what a show holds. It adds no shader and no pass, and it allocates only when it is created.

## Use

```c
MoTechOledHealthFilter *filter = nullptr;
MoTechOledCareConfig config;
int rc = motech_oled_care_create(device, 64, 4096, &filter);
rc = rc == MOTECH_OK ? motech_oled_care_preset(MOTECH_OLED_CARE_GENTLE, &config) : rc;
rc = rc == MOTECH_OK ? motech_oled_care_set_config(filter, &config) : rc;
```

Drive the device through `motech_oled_care_api(filter)`. Call `motech_oled_care_set_time` with a monotonic clock before each show. The two numbers of the create call are the most overlay runs and quads that one show may hold. Each quad also gives room for four vertices of overlay triangles.

## Modes

- Off hands every show through untouched. A new filter is Off.
- Gentle moves the picture by up to 2 pixels, one pixel every 30 seconds. It draws the picture at 95 percent and the overlay at 90 percent.
- Strong moves it by up to 4 pixels, one pixel every 15 seconds. It draws the picture at 85 percent and the overlay at 70 percent.

A game may set its own values within the bounds of `motech/oled_care.h`.

## Behavior

- The picture and its overlay move together around a square orbit, so no place is favored over a whole round.
- The radius is at most the short side of dest divided by 64. A very small picture stays put.
- The move leaves a black edge of a few pixels on one side and clips the other.
- The whole overlay is dimmed, menus and fades included.
- A capture reads the finished output, so it holds the move and the dimming. Use Off for a parity capture.
- The same show at the same time gives the same pixels.

## Build

```sh
cmake -S plugins/oled_care -B build-oled-care -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-oled-care
ctest --test-dir build-oled-care --output-on-failure
```
