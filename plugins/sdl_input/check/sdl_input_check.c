#include <SDL3/SDL_events.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <math.h>
#include <stdio.h>

#include "motech/gyro.h"
#include "motech/input.h"
#include "motech_sdl_input.h"

/*
 * The plugin on the real SDL3. A virtual pad with a gyro and an accelerometer goes through the
 * gamepad layer of SDL like one of glass and plastic, so no hardware is needed.
 */

/** The readings of the quarter turn and the time between two of them. */
enum { READINGS = 250, AXES = 3, ERROR_BYTES = 256 };
constexpr uint64_t STEP_NS = 4000000;
constexpr float QUARTER = 1.57079633f;
constexpr float GRAVITY = 9.80665f;
constexpr double NEAR = 1e-4;
constexpr int16_t HALF_LEFT = -16384;
constexpr uint32_t SHAKE_MS = 100;

static int g_failures;

/** What the virtual pad was told. */
typedef struct Told {
    bool sensors;
    uint16_t slow, fast;
} Told;

/** Prints a claim that does not hold. */
static void expect(bool holds, const char *claim) {
    if (!holds) {
        (void)fprintf(stderr, "sdl_input_check: FAILED: %s\n", claim);
        g_failures++;
    }
}

/** The pad starts or stops its sensors. */
static bool SDLCALL on_sensors(void *user, bool enabled) {
    ((Told *)user)->sensors = enabled;
    return true;
}

/** The pad shakes. */
static bool SDLCALL on_rumble(void *user, uint16_t slow, uint16_t fast) {
    *(Told *)user = (Told){((Told *)user)->sensors, slow, fast};
    return true;
}

/** Plugs a virtual pad in. */
static SDL_JoystickID plug(Told *told) {
    const SDL_VirtualJoystickSensorDesc sensors[] = {{SDL_SENSOR_GYRO, 0.0f},
                                                     {SDL_SENSOR_ACCEL, 0.0f}};
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.nsensors = sizeof sensors / sizeof sensors[0];
    desc.sensors = sensors;
    desc.name = "Virtual Pad";
    desc.userdata = told;
    desc.Rumble = on_rumble;
    desc.SetSensorsEnabled = on_sensors;
    return SDL_AttachVirtualJoystick(&desc);
}

/** Hands every event that SDL has to the plugin, as the loop of a title does. */
static void pump(MoTechSdlInput *in) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        expect(motech_sdl_input_feed(in, &event) == MOTECH_OK, "the plugin takes every event");
    }
}

/** True when a poll gives this event among those that wait. */
static bool polled(const MoTechInputApi *api, uint32_t type, uint32_t code, float value) {
    MoTechInputEvent e;
    bool found = false;
    while (api->poll(api->self, &e) == 1) {
        bool pad = e.type == type && e.device == MOTECH_DEVICE_GAMEPAD;
        bool same = e.code == code && fabsf(e.value - value) < (float)NEAR;
        if (pad && same) {
            found = true;
        }
    }
    return found;
}

/** Presses a button and pushes a stick. */
static void check_controls(MoTechSdlInput *in, const MoTechInputApi *api, SDL_Joystick *stick) {
    (void)SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, true);
    pump(in);
    expect(polled(api, MOTECH_INPUT_BUTTON, SDL_GAMEPAD_BUTTON_SOUTH, 1.0f), "a press arrives");
    (void)SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHTX, HALF_LEFT);
    pump(in);
    expect(polled(api, MOTECH_INPUT_AXIS, SDL_GAMEPAD_AXIS_RIGHTX, -0.5f), "a push arrives");
}

/** Turns the pad by a quarter while it leans back, and the view turns by a quarter. */
static void check_gyro(MoTechSdlInput *in, const MoTechInputApi *api, SDL_Joystick *stick) {
    static const MoTechGyroTune TUNE = {
        .mode = MOTECH_GYRO_ALWAYS_ON, .sensitivity = 1.0, .vertical_ratio = 1.0};
    static const MoTechLookTune LOOK = {.pitch_min = -1.0, .pitch_max = 1.0};
    const float lean = sqrtf(0.5f);
    const float up[AXES] = {0.0f, GRAVITY * lean, GRAVITY * lean};
    const float rate[AXES] = {0.0f, QUARTER * lean, QUARTER * lean};
    MoTechGyro gyro = {0};
    MoTechLook look = {0};
    int readings = 0;
    for (uint64_t i = 0; i <= READINGS; i++) {
        const uint64_t at = (i + 1) * STEP_NS;
        (void)SDL_SendJoystickVirtualSensorData(stick, SDL_SENSOR_ACCEL, at, up, AXES);
        (void)SDL_SendJoystickVirtualSensorData(stick, SDL_SENSOR_GYRO, at, rate, AXES);
        pump(in);
        MoTechSensorEvent event;
        while (api->poll_sensor(api->self, &event) == 1) {
            MoTechLookAngles turned;
            expect(event.timestamp_ns == at, "a reading keeps the time of the hardware");
            expect(motech_gyro_integrate(&gyro, &TUNE, &event, (MoTechGyroHold){0}, &turned) ==
                       MOTECH_OK,
                   "the gyro takes the reading");
            expect(motech_look_turn(&look, &LOOK, turned) == MOTECH_OK, "the look turns");
            readings++;
        }
    }
    printf("sdl_input_check: %d readings turned the view by %.6f rad\n", readings, look.yaw);
    expect(readings == 2 * (READINGS + 1), "every reading arrives");
    expect(fabs(look.yaw - (double)QUARTER) < NEAR, "a quarter turn is a quarter turn");
    expect(fabs(look.pitch) < NEAR, "a yaw adds no pitch");
}

/** The pad from its plug to its removal. */
static void check_pad(MoTechSdlInput *in, const MoTechInputApi *api, Told *told) {
    const SDL_JoystickID id = plug(told);
    expect(id != 0, "SDL plugs the virtual pad in");
    pump(in);
    MoTechSdlInputPad pad;
    if (motech_sdl_input_pad(in, 0, &pad) != MOTECH_OK) {
        expect(false, "the virtual pad is device 0");
        return;
    }
    printf("sdl_input_check: %s, gyro %d, accelerometer %d, rumble %d\n", pad.name,
           pad.profile.has_gyro, pad.has_accel, pad.profile.has_rumble);
    expect(pad.joystick == id && pad.profile.has_gyro && pad.has_accel, "the pad has sensors");
    SDL_Joystick *stick = SDL_GetJoystickFromID(id);
    check_controls(in, api, stick);
    expect(!told->sensors, "the sensors are off at the start");
    expect(api->set_sensor_enabled(api->self, 0, true) == MOTECH_OK, "the sensors start");
    expect(told->sensors, "the pad hears the start");
    check_gyro(in, api, stick);
    expect(motech_sdl_input_rumble(in, 0, 1.0f, 0.0f, SHAKE_MS) == MOTECH_OK, "the pad shakes");
    expect(told->slow == UINT16_MAX && told->fast == 0, "the pad hears the shake");
    expect(api->set_sensor_enabled(api->self, 0, false) == MOTECH_OK, "the sensors stop");
    expect(!told->sensors, "the pad hears the stop");
    expect(SDL_DetachVirtualJoystick(id), "SDL pulls the pad out");
    pump(in);
    expect(polled(api, MOTECH_INPUT_BUTTON, SDL_GAMEPAD_BUTTON_SOUTH, 0.0f),
           "a pad that leaves lets go");
    expect(motech_sdl_input_pad(in, 0, &pad) == MOTECH_ERR_NOT_FOUND, "device 0 is free again");
}

/** Runs the check and returns 0 when every claim holds. */
int main(void) {
    char error[ERROR_BYTES] = {0};
    MoTechSdlInput *in = nullptr;
    Told told = {0};
    (void)SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); /* there is no window */
    if (motech_sdl_input_create(&in, error, sizeof error) != MOTECH_OK) {
        (void)fprintf(stderr, "sdl_input_check: %s\n", error);
        return 1;
    }
    const MoTechInputApi *api = motech_input_sensors(motech_sdl_input_plugin(in));
    if (api) {
        check_pad(in, api, &told);
    }
    expect(api != nullptr, "the plugin has sensors");
    motech_sdl_input_destroy(in);
    SDL_Quit();
    printf("sdl_input_check: %s\n", g_failures == 0 ? "passed" : "failed");
    return g_failures == 0 ? 0 : 1;
}
