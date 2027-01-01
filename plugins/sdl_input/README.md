# SDL3 input

An optional Input plugin over SDL3 for `motech/input.h`: keyboard, mouse, up to eight gamepads that come and go, rumble, and the gyro and accelerometer of a pad or of a handheld.

## Use

```c
MoTechSdlInput *input = nullptr;
char error[256];
int rc = motech_sdl_input_create(&input, error, sizeof error);
rc = motech_engine_register_plugin(engine, motech_sdl_input_plugin(input));

SDL_Event event; /* the one event loop of the title */
while (SDL_PollEvent(&event)) {
    rc = motech_sdl_input_feed(input, &event);
}
motech_engine_pump_input(engine);
```

Gyro aim reads the sensors through the table and turns the look beside the mouse and the stick:

```c
const MoTechInputApi *api = motech_input_sensors(motech_sdl_input_plugin(input));
rc = api->set_sensor_enabled(api->self, seat_device, tune.mode != MOTECH_GYRO_OFF);

MoTechSensorEvent reading;
MoTechLookAngles turned;
while (api->poll_sensor(api->self, &reading) == 1) { /* route by reading.device_id */
    rc = motech_gyro_integrate(&gyro, &tune, &reading, hold, &turned);
    rc = motech_look_turn(&look, &look_tune, turned);
}
```

## Devices and codes

- A pad takes the lowest free device from 0 to 7 and keeps it until it leaves. A seat that loses its pad gets the next one that is plugged in.
- `motech_sdl_input_code(device, control)` is the code of a button or an axis, so each seat binds its own pad. The codes of device 0 are `SDL_GamepadButton` and `SDL_GamepadAxis`, which the binds `pad0` to `pad31` name.
- Sticks and triggers run from -1 to 1 and from 0 to 1, without a dead zone. A stick pulled down is positive, as in SDL.
- Keys have the codes of `motech/config.h`. Any other key has the keycode that SDL makes of its scancode.
- Mouse buttons are 1 to 8 in the order of SDL. A notch of the wheel is a press and a release of a `MoTechSdlInputWheel`.
- `motech_sdl_input_pad` gives the `MoTechControllerProfile` for prompts and for the menu. Its `has_gyro` and `has_rumble` are what SDL found in that pad.

## Sensors

- They are off until `set_sensor_enabled` starts them, which saves the battery. Start them for a seat whose gyro mode is not off, and stop them while no seat polls.
- A device whose sensors ran senses again when its next pad comes.
- `MOTECH_SDL_INPUT_HANDHELD` is the machine itself. Its readings are turned to the orientation of the picture. A handheld PC that SDL shows as a gamepad is a pad.
- The time of a reading is that of the hardware. Zero the `MoTechGyro` of a seat when its pad changes.

## Rules

- Every call comes from the thread that pumps SDL. To turn the look on that thread and read it on others, use `motech/look_mailbox.h`.
- `motech_sdl_input_feed` returns `MOTECH_ERR_FULL` and takes nothing while a queue is full. Poll, then feed the same event again.
- The plugin opens no window and starts only the gamepads and the sensors of SDL.

## Build

```sh
cmake -S plugins/sdl_input -B build-sdl-input -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-sdl-input
ctest --test-dir build-sdl-input --output-on-failure
```

The library links no SDL. A game that builds SDL3 in its own tree has the target `SDL3::Headers`, and the plugin takes the headers from there. A build alone uses the headers of SDL 3.2.28 in `vendor/SDL3`.

The test runs on a fake SDL. `-DMOTECH_SDL_INPUT_BUILD_CHECK=ON` also builds `sdl_input_check`, which plugs a virtual pad into the installed SDL3 and turns the view with its gyro. It needs no hardware and no display.
