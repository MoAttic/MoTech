#include <math.h>
#include <stdio.h>
#include <string.h>

#include "fake_sdl.h"
#include "motech/config.h"
#include "motech/console.h"
#include "motech/gyro.h"
#include "motech/input.h"
#include "motech_sdl_input.h"

/*
 * The plugin on a fake SDL that counts what the real one forbids. sdl_input_check runs the real SDL
 * with a virtual pad.
 */

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

static int failures;

/* One plugin and its table. */
typedef struct Rig {
    MoTechSdlInput *in;
    const MoTechInputApi *api;
} Rig;

static Rig rig_open(void) {
    Rig r = {0};
    char error[256] = {0};
    CHECK(motech_sdl_input_create(&r.in, error, sizeof error) == MOTECH_OK);
    CHECK(error[0] == 0);
    r.api = motech_input_sensors(motech_sdl_input_plugin(r.in));
    CHECK(r.api != nullptr);
    return r;
}

/* Everything that was opened is closed, and SDL was used as it allows. */
static void rig_close(Rig *r) {
    motech_sdl_input_destroy(r->in);
    for (int i = 0; i < FAKE_PADS; i++) {
        CHECK(g_fake.pads[i].opened == 0);
    }
    for (int i = 0; i < FAKE_SENSORS; i++) {
        CHECK(g_fake.sensors[i].opened == 0);
    }
    CHECK(g_fake.running == 0);
    CHECK(g_fake.lists == 0);
    CHECK(g_fake.misuse == 0);
}

static void feed(const Rig *r, SDL_Event event) {
    CHECK(motech_sdl_input_feed(r->in, &event) == MOTECH_OK);
}

static void expect(const Rig *r, uint32_t type, uint32_t device, uint32_t code, float value) {
    MoTechInputEvent e = {0};
    CHECK(r->api->poll(r->api->self, &e) == 1);
    CHECK(e.type == type && e.device == device && e.code == code);
    CHECK(e.value == value);
}

static void expect_drained(const Rig *r) {
    MoTechInputEvent e;
    MoTechSensorEvent s;
    CHECK(r->api->poll(r->api->self, &e) == 0);
    CHECK(r->api->poll_sensor(r->api->self, &s) == 0);
}

static SDL_Event key(SDL_Keycode code, SDL_Scancode place, bool down) {
    return (SDL_Event){.key = {.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP,
                               .scancode = place,
                               .key = code,
                               .down = down}};
}

static SDL_Event device(uint32_t type, SDL_JoystickID id) {
    return (SDL_Event){.gdevice = {.type = (SDL_EventType)type, .which = id}};
}

static SDL_Event pad_button(SDL_JoystickID id, uint8_t button, bool down) {
    return (SDL_Event){
        .gbutton = {.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP,
                    .which = id,
                    .button = button,
                    .down = down}};
}

static SDL_Event pad_axis(SDL_JoystickID id, uint8_t axis, int16_t value) {
    return (SDL_Event){
        .gaxis = {
            .type = SDL_EVENT_GAMEPAD_AXIS_MOTION, .which = id, .axis = axis, .value = value}};
}

static SDL_Event pad_sensor(SDL_JoystickID id, int sensor, uint64_t at, float y) {
    return (SDL_Event){.gsensor = {.type = SDL_EVENT_GAMEPAD_SENSOR_UPDATE,
                                   .timestamp = 77,
                                   .which = id,
                                   .sensor = sensor,
                                   .data = {1.0f, y, 3.0f},
                                   .sensor_timestamp = at}};
}

static SDL_Event wheel(float x, float y, SDL_MouseWheelDirection way) {
    return (SDL_Event){.wheel = {.type = SDL_EVENT_MOUSE_WHEEL, .x = x, .y = y, .direction = way}};
}

static SDL_Event motion(float dx, float dy, SDL_MouseID which) {
    return (SDL_Event){
        .motion = {.type = SDL_EVENT_MOUSE_MOTION, .which = which, .xrel = dx, .yrel = dy}};
}

static void plug(int place, bool sensors) {
    g_fake.pads[place] = (FakePad){.plugged = true,
                                   .has_gyro = sensors,
                                   .has_accel = sensors,
                                   .rumbles = sensors,
                                   .type = SDL_GAMEPAD_TYPE_STANDARD};
}

static void test_create(void) {
    fake_reset();
    char error[256] = {0};
    MoTechSdlInput *in = nullptr;
    CHECK(motech_sdl_input_create(nullptr, error, sizeof error) == MOTECH_ERR_INVALID);
    g_fake.init_fails = true;
    CHECK(motech_sdl_input_create(&in, error, sizeof error) == MOTECH_ERR_IO);
    CHECK(in == nullptr);
    CHECK(strstr(error, "the fake refuses") != nullptr);
    motech_sdl_input_destroy(nullptr);
    CHECK(motech_sdl_input_plugin(nullptr) == nullptr);

    fake_reset();
    Rig r = rig_open();
    const MoTechPluginInfo *info = motech_sdl_input_plugin(r.in);
    MoTechPluginRegistry *registry = motech_plugin_registry_create();
    CHECK(motech_plugin_register(registry, info) == MOTECH_OK);
    CHECK(motech_input_sensors(motech_plugin_find(registry, MOTECH_PLUGIN_INPUT)) == r.api);
    motech_plugin_registry_destroy(registry);
    const SDL_Event event = {0};
    CHECK(motech_sdl_input_feed(nullptr, &event) == MOTECH_ERR_INVALID);
    CHECK(motech_sdl_input_feed(r.in, nullptr) == MOTECH_ERR_INVALID);
    feed(&r, (SDL_Event){.type = SDL_EVENT_QUIT});
    feed(&r, (SDL_Event){.type = SDL_EVENT_TEXT_INPUT});
    feed(&r, (SDL_Event){.type = SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN});
    expect_drained(&r);
    rig_close(&r);
}

/* A key sends the code that its name has in a bind, so the console key opens the console. */
static void test_keys(void) {
    static const struct {
        SDL_Keycode key;
        const char *name;
    } named[] = {{SDLK_A, "a"},           {SDLK_7, "7"},
                 {SDLK_SPACE, "space"},   {SDLK_RETURN, "enter"},
                 {SDLK_TAB, "tab"},       {SDLK_ESCAPE, "escape"},
                 {SDLK_DELETE, "delete"}, {SDLK_UP, "up"},
                 {SDLK_DOWN, "down"},     {SDLK_LEFT, "left"},
                 {SDLK_RIGHT, "right"},   {SDLK_F1, "f1"},
                 {SDLK_F12, "f12"},       {SDLK_LSHIFT, "lshift"},
                 {SDLK_LCTRL, "lctrl"},   {SDLK_LALT, "lalt"},
                 {SDLK_RSHIFT, "rshift"}, {SDLK_RCTRL, "rctrl"},
                 {SDLK_RALT, "ralt"},     {SDLK_BACKSPACE, "backspace"}};
    fake_reset();
    Rig r = rig_open();
    for (size_t i = 0; i < sizeof named / sizeof named[0]; i++) {
        MoTechInputSource source = {0};
        CHECK(motech_config_key_parse(named[i].name, &source) == MOTECH_OK);
        feed(&r, key(named[i].key, SDL_SCANCODE_UNKNOWN, true));
        feed(&r, key(named[i].key, SDL_SCANCODE_UNKNOWN, false));
        expect(&r, MOTECH_INPUT_BUTTON, source.device, source.code, 1.0f);
        expect(&r, MOTECH_INPUT_BUTTON, source.device, source.code, 0.0f);
    }
    feed(&r, key(SDLK_GRAVE, SDL_SCANCODE_GRAVE, true));
    expect(&r, MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, MOTECH_CONSOLE_TOGGLE_CODE, 1.0f);
    /* a letter with the number of an arrow, a key without a letter and a keypad key */
    static const SDL_Keycode other[] = {0x111u, SDLK_UNKNOWN, SDLK_KP_5};
    for (size_t i = 0; i < sizeof other / sizeof other[0]; i++) {
        feed(&r, key(other[i], SDL_SCANCODE_KP_5, true));
        expect(&r, MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, SDLK_KP_5, 1.0f);
    }
    SDL_Event repeat = key(SDLK_A, SDL_SCANCODE_A, true);
    repeat.key.repeat = true;
    feed(&r, repeat);
    expect_drained(&r);
    rig_close(&r);
}

static void test_mouse(void) {
    fake_reset();
    Rig r = rig_open();
    SDL_Event press = {
        .button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_RIGHT, .down = true}};
    feed(&r, motion(3.0f, -4.0f, 1));
    feed(&r, motion(0.5f, 1.0f, 2));
    feed(&r, press);
    feed(&r, motion(1.0f, 1.0f, 1));
    MoTechInputEvent e = {0};
    CHECK(r.api->poll(r.api->self, &e) == 1); /* counts add up until the press */
    CHECK(e.type == MOTECH_INPUT_MOTION && e.device == MOTECH_DEVICE_MOUSE);
    CHECK(e.dx == 3.5f && e.dy == -3.0f);
    expect(&r, MOTECH_INPUT_BUTTON, MOTECH_DEVICE_MOUSE, SDL_BUTTON_RIGHT, 1.0f);
    CHECK(r.api->poll(r.api->self, &e) == 1);
    CHECK(e.dx == 1.0f && e.dy == 1.0f);
    /* a finger that SDL turns into a mouse, and a button that the engine has no name for */
    feed(&r, motion(9.0f, 9.0f, SDL_TOUCH_MOUSEID));
    press.button.which = SDL_TOUCH_MOUSEID;
    feed(&r, press);
    press.button.which = 1;
    press.button.button = 9;
    feed(&r, press);
    expect_drained(&r);
    rig_close(&r);
}

static void expect_notch(const Rig *r, uint32_t code) {
    expect(r, MOTECH_INPUT_BUTTON, MOTECH_DEVICE_MOUSE, code, 1.0f);
    expect(r, MOTECH_INPUT_BUTTON, MOTECH_DEVICE_MOUSE, code, 0.0f);
}

static void test_wheel(void) {
    fake_reset();
    Rig r = rig_open();
    feed(&r, wheel(0.0f, 2.0f, SDL_MOUSEWHEEL_NORMAL));
    expect_notch(&r, MOTECH_SDL_INPUT_WHEEL_UP);
    expect_notch(&r, MOTECH_SDL_INPUT_WHEEL_UP);
    feed(&r, wheel(1.0f, 1.0f, SDL_MOUSEWHEEL_FLIPPED));
    expect_notch(&r, MOTECH_SDL_INPUT_WHEEL_DOWN);
    expect_notch(&r, MOTECH_SDL_INPUT_WHEEL_LEFT);
    for (int i = 0; i < 3; i++) { /* a smooth wheel makes a notch of its parts */
        feed(&r, wheel(0.25f, 0.0f, SDL_MOUSEWHEEL_NORMAL));
    }
    expect_drained(&r);
    feed(&r, wheel(0.25f, 0.0f, SDL_MOUSEWHEEL_NORMAL));
    expect_notch(&r, MOTECH_SDL_INPUT_WHEEL_RIGHT);
    feed(&r, wheel(NAN, INFINITY, SDL_MOUSEWHEEL_NORMAL));
    expect_drained(&r);
    feed(&r, wheel(1e30f, -1e30f, SDL_MOUSEWHEEL_NORMAL)); /* eight notches are the most */
    MoTechInputEvent e;
    int count = 0;
    while (r.api->poll(r.api->self, &e) == 1) {
        count++;
    }
    CHECK(count == 32);
    rig_close(&r);
}

/* Two seats press the same button and push the same stick under codes of their own. */
static void test_seats(void) {
    fake_reset();
    plug(0, false);
    Rig r = rig_open();
    feed(&r, device(SDL_EVENT_GAMEPAD_ADDED, 1)); /* SDL reports the open pad once more */
    plug(4, false);
    feed(&r, device(SDL_EVENT_GAMEPAD_ADDED, 5));
    CHECK(g_fake.pads[0].opened == 1 && g_fake.pads[4].opened == 1);
    feed(&r, pad_button(1, SDL_GAMEPAD_BUTTON_SOUTH, true));
    feed(&r, pad_button(5, SDL_GAMEPAD_BUTTON_SOUTH, true));
    feed(&r, pad_button(9, SDL_GAMEPAD_BUTTON_SOUTH, true)); /* never opened */
    feed(&r, pad_button(0, SDL_GAMEPAD_BUTTON_SOUTH, true));
    feed(&r, pad_button(1, 200, true));
    expect(&r, MOTECH_INPUT_BUTTON, MOTECH_DEVICE_GAMEPAD, SDL_GAMEPAD_BUTTON_SOUTH, 1.0f);
    expect(&r, MOTECH_INPUT_BUTTON, MOTECH_DEVICE_GAMEPAD, 1u << 16 | SDL_GAMEPAD_BUTTON_SOUTH,
           1.0f);
    expect_drained(&r);
    feed(&r, pad_axis(1, SDL_GAMEPAD_AXIS_LEFTX, 100));
    feed(&r, pad_axis(5, SDL_GAMEPAD_AXIS_LEFTX, INT16_MAX));
    feed(&r, pad_axis(1, SDL_GAMEPAD_AXIS_LEFTX, INT16_MIN)); /* brings the one that waits up */
    feed(&r, pad_axis(1, 200, 5));
    expect(&r, MOTECH_INPUT_AXIS, MOTECH_DEVICE_GAMEPAD, SDL_GAMEPAD_AXIS_LEFTX, -1.0f);
    expect(&r, MOTECH_INPUT_AXIS, MOTECH_DEVICE_GAMEPAD,
           motech_sdl_input_code(1, SDL_GAMEPAD_AXIS_LEFTX), 1.0f);
    expect_drained(&r);

    /* the first pad leaves and lets go, and the next pad takes its place */
    feed(&r, device(SDL_EVENT_GAMEPAD_REMOVED, 1));
    expect(&r, MOTECH_INPUT_BUTTON, MOTECH_DEVICE_GAMEPAD, SDL_GAMEPAD_BUTTON_SOUTH, 0.0f);
    expect(&r, MOTECH_INPUT_AXIS, MOTECH_DEVICE_GAMEPAD, SDL_GAMEPAD_AXIS_LEFTX, 0.0f);
    expect_drained(&r);
    CHECK(g_fake.pads[0].opened == 0);
    MoTechSdlInputPad pad;
    CHECK(motech_sdl_input_pad(r.in, 0, &pad) == MOTECH_ERR_NOT_FOUND);
    plug(7, false);
    feed(&r, device(SDL_EVENT_GAMEPAD_ADDED, 8));
    CHECK(motech_sdl_input_pad(r.in, 0, &pad) == MOTECH_OK);
    CHECK(pad.joystick == 8);
    CHECK(motech_sdl_input_pad(r.in, 1, &pad) == MOTECH_OK);
    CHECK(pad.joystick == 5);
    rig_close(&r);
}

static void test_plug_refusals(void) {
    fake_reset();
    for (int i = 0; i < 8; i++) {
        plug(i, false);
    }
    g_fake.pads[2].open_fails = true;
    Rig r = rig_open();
    SDL_Event third = device(SDL_EVENT_GAMEPAD_ADDED, 3);
    CHECK(motech_sdl_input_feed(r.in, &third) == MOTECH_ERR_IO);
    g_fake.pads[2].open_fails = false;
    CHECK(motech_sdl_input_feed(r.in, &third) == MOTECH_OK);
    plug(8, false);
    SDL_Event ninth = device(SDL_EVENT_GAMEPAD_ADDED, 9);
    CHECK(motech_sdl_input_feed(r.in, &ninth) == MOTECH_ERR_UNSUPPORTED);
    CHECK(g_fake.pads[8].opened == 0);
    rig_close(&r);
}

/* A full queue takes nothing, and the same event goes in after a poll. Motion always fits. */
static void test_full(void) {
    fake_reset();
    plug(0, true);
    Rig r = rig_open();
    const SDL_Event down = pad_button(1, 0, true);
    int taken = 0;
    while (motech_sdl_input_feed(r.in, &down) == MOTECH_OK) {
        taken++;
    }
    CHECK(taken > 900);
    SDL_Event gone = device(SDL_EVENT_GAMEPAD_REMOVED, 1);
    CHECK(motech_sdl_input_feed(r.in, &gone) == MOTECH_ERR_FULL);
    CHECK(g_fake.pads[0].opened == 1);
    MoTechInputEvent e;
    for (int i = 0; i < taken; i++) {
        CHECK(r.api->poll(r.api->self, &e) == 1);
    }
    CHECK(motech_sdl_input_feed(r.in, &gone) == MOTECH_OK);
    expect(&r, MOTECH_INPUT_BUTTON, MOTECH_DEVICE_GAMEPAD, 0, 0.0f);
    for (int i = 0; i < 5000; i++) {
        feed(&r, motion(1.0f, 0.0f, 1));
    }
    CHECK(r.api->poll(r.api->self, &e) == 1);
    CHECK(e.dx == 5000.0f);
    expect_drained(&r);

    feed(&r, device(SDL_EVENT_GAMEPAD_ADDED, 1));
    CHECK(r.api->set_sensor_enabled(r.api->self, 0, true) == MOTECH_OK);
    for (uint64_t i = 1; i <= 1024; i++) {
        feed(&r, pad_sensor(1, SDL_SENSOR_GYRO, i, 0.0f));
    }
    const SDL_Event more = pad_sensor(1, SDL_SENSOR_GYRO, 1025, 0.0f);
    CHECK(motech_sdl_input_feed(r.in, &more) == MOTECH_ERR_FULL);
    MoTechSensorEvent s = {0};
    CHECK(r.api->poll_sensor(r.api->self, &s) == 1 && s.timestamp_ns == 1);
    CHECK(motech_sdl_input_feed(r.in, &more) == MOTECH_OK);
    for (uint64_t i = 2; i <= 1025; i++) {
        CHECK(r.api->poll_sensor(r.api->self, &s) == 1 && s.timestamp_ns == i);
    }
    expect_drained(&r);
    rig_close(&r);
}

/* The sensors of a pad run only when a seat asks, and a reading keeps the time of the hardware. */
static void test_sensor_gate(void) {
    fake_reset();
    plug(0, true);
    plug(1, true);
    plug(2, false);
    Rig r = rig_open();
    CHECK(!g_fake.pads[0].gyro_runs && !g_fake.pads[0].accel_runs);
    feed(&r, pad_sensor(1, SDL_SENSOR_GYRO, 5, 2.0f));
    expect_drained(&r);
    CHECK(r.api->set_sensor_enabled(r.api->self, 1, true) == MOTECH_OK);
    CHECK(g_fake.pads[1].gyro_runs && g_fake.pads[1].accel_runs && !g_fake.pads[0].gyro_runs);
    feed(&r, pad_sensor(1, SDL_SENSOR_GYRO, 5, 2.0f)); /* the other seat is still off */
    feed(&r, pad_sensor(2, SDL_SENSOR_GYRO, 1000, 2.0f));
    feed(&r, pad_sensor(2, SDL_SENSOR_ACCEL, 1001, 9.8f));
    feed(&r, pad_sensor(2, SDL_SENSOR_GYRO_L, 1002, 2.0f));
    MoTechSensorEvent s = {0};
    CHECK(r.api->poll_sensor(r.api->self, &s) == 1);
    CHECK(s.type == MOTECH_INPUT_GYRO && s.device_id == 1 && s.timestamp_ns == 1000);
    CHECK(s.value.x == 1.0f && s.value.y == 2.0f && s.value.z == 3.0f);
    CHECK(r.api->poll_sensor(r.api->self, &s) == 1);
    CHECK(s.type == MOTECH_INPUT_ACCEL && s.timestamp_ns == 1001);
    expect_drained(&r);
    CHECK(r.api->set_sensor_enabled(r.api->self, 1, false) == MOTECH_OK);
    CHECK(!g_fake.pads[1].gyro_runs && !g_fake.pads[1].accel_runs);
    feed(&r, pad_sensor(2, SDL_SENSOR_GYRO, 2000, 2.0f));
    expect_drained(&r);

    CHECK(r.api->set_sensor_enabled(r.api->self, 2, true) == MOTECH_ERR_UNSUPPORTED);
    CHECK(r.api->set_sensor_enabled(r.api->self, 5, true) == MOTECH_ERR_NOT_FOUND);
    CHECK(r.api->set_sensor_enabled(r.api->self, 9, true) == MOTECH_ERR_NOT_FOUND);
    g_fake.pads[0].gyro_fails = true;
    CHECK(r.api->set_sensor_enabled(r.api->self, 0, true) == MOTECH_ERR_IO);
    g_fake.pads[0].gyro_fails = false;
    g_fake.pads[0].accel_fails = true; /* half a start is none */
    CHECK(r.api->set_sensor_enabled(r.api->self, 0, true) == MOTECH_ERR_IO);
    CHECK(!g_fake.pads[0].gyro_runs);
    g_fake.pads[0].has_accel = false; /* a gyro alone is enough */
    CHECK(r.api->set_sensor_enabled(r.api->self, 0, true) == MOTECH_OK);
    rig_close(&r);
}

/* A pad that comes back senses again. One that was switched off meanwhile does not. */
static void test_sensor_reconnect(void) {
    fake_reset();
    plug(0, true);
    Rig r = rig_open();
    MoTechSdlInputPad pad;
    CHECK(r.api->set_sensor_enabled(r.api->self, 0, true) == MOTECH_OK);
    feed(&r, device(SDL_EVENT_GAMEPAD_REMOVED, 1));
    plug(1, true);
    feed(&r, device(SDL_EVENT_GAMEPAD_ADDED, 2));
    CHECK(g_fake.pads[1].gyro_runs);
    CHECK(motech_sdl_input_pad(r.in, 0, &pad) == MOTECH_OK && pad.sensing);
    feed(&r, device(SDL_EVENT_GAMEPAD_REMOVED, 2));
    CHECK(r.api->set_sensor_enabled(r.api->self, 0, false) == MOTECH_ERR_NOT_FOUND);
    feed(&r, device(SDL_EVENT_GAMEPAD_ADDED, 1));
    CHECK(motech_sdl_input_pad(r.in, 0, &pad) == MOTECH_OK && !pad.sensing);
    CHECK(r.api->set_sensor_enabled(r.api->self, 0, true) == MOTECH_OK);
    feed(&r, device(SDL_EVENT_GAMEPAD_REMOVED, 1));
    plug(2, false); /* the next pad has no gyro, so the wish ends */
    feed(&r, device(SDL_EVENT_GAMEPAD_ADDED, 3));
    CHECK(motech_sdl_input_pad(r.in, 0, &pad) == MOTECH_OK && !pad.sensing);
    rig_close(&r);
}

static SDL_Event handheld_sensor(SDL_SensorID id, float x, float y) {
    return (SDL_Event){.sensor = {.type = SDL_EVENT_SENSOR_UPDATE,
                                  .which = id,
                                  .data = {x, y, 3.0f},
                                  .sensor_timestamp = 42}};
}

/* The sensors of a handheld turn with its picture, whatever its natural orientation is. */
static void test_handheld(void) {
    static const struct {
        SDL_DisplayOrientation natural, now;
        float x, y;
    } turns[] = {
        {SDL_ORIENTATION_PORTRAIT, SDL_ORIENTATION_PORTRAIT, 1.0f, 2.0f},
        {SDL_ORIENTATION_PORTRAIT, SDL_ORIENTATION_LANDSCAPE, -2.0f, 1.0f},
        {SDL_ORIENTATION_PORTRAIT, SDL_ORIENTATION_PORTRAIT_FLIPPED, -1.0f, -2.0f},
        {SDL_ORIENTATION_PORTRAIT, SDL_ORIENTATION_LANDSCAPE_FLIPPED, 2.0f, -1.0f},
        {SDL_ORIENTATION_LANDSCAPE, SDL_ORIENTATION_LANDSCAPE, 1.0f, 2.0f},
        {SDL_ORIENTATION_LANDSCAPE, SDL_ORIENTATION_PORTRAIT, 2.0f, -1.0f},
        {SDL_ORIENTATION_UNKNOWN, SDL_ORIENTATION_LANDSCAPE, 1.0f, 2.0f},
        {SDL_ORIENTATION_PORTRAIT, SDL_ORIENTATION_UNKNOWN, 1.0f, 2.0f},
    };
    fake_reset();
    Rig r = rig_open();
    const uint32_t id = MOTECH_SDL_INPUT_HANDHELD;
    CHECK(!motech_sdl_input_has_handheld());
    CHECK(r.api->set_sensor_enabled(r.api->self, id, true) == MOTECH_ERR_NOT_FOUND);
    g_fake.sensors[1].type = SDL_SENSOR_ACCEL;
    g_fake.sensors[2].type = SDL_SENSOR_GYRO;
    CHECK(motech_sdl_input_has_handheld());
    feed(&r, handheld_sensor(3, 1.0f, 2.0f));
    expect_drained(&r);
    g_fake.sensors[1].open_fails = true;
    CHECK(r.api->set_sensor_enabled(r.api->self, id, true) == MOTECH_ERR_IO);
    CHECK(g_fake.sensors[2].opened == 0);
    g_fake.sensors[1].open_fails = false;
    CHECK(r.api->set_sensor_enabled(r.api->self, id, true) == MOTECH_OK);
    CHECK(r.api->set_sensor_enabled(r.api->self, id, true) == MOTECH_OK);
    CHECK(g_fake.sensors[1].opened == 1 && g_fake.sensors[2].opened == 1);
    MoTechSensorEvent s = {0};
    for (size_t i = 0; i < sizeof turns / sizeof turns[0]; i++) {
        g_fake.natural = turns[i].natural;
        g_fake.now = turns[i].now;
        feed(&r, handheld_sensor(3, 1.0f, 2.0f));
        CHECK(r.api->poll_sensor(r.api->self, &s) == 1);
        CHECK(s.type == MOTECH_INPUT_GYRO && s.device_id == id && s.timestamp_ns == 42);
        CHECK(s.value.x == turns[i].x && s.value.y == turns[i].y && s.value.z == 3.0f);
    }
    feed(&r, handheld_sensor(2, 1.0f, 2.0f));
    CHECK(r.api->poll_sensor(r.api->self, &s) == 1 && s.type == MOTECH_INPUT_ACCEL);
    feed(&r, handheld_sensor(4, 1.0f, 2.0f)); /* a sensor that the plugin did not open */
    CHECK(r.api->set_sensor_enabled(r.api->self, id, false) == MOTECH_OK);
    CHECK(g_fake.sensors[1].opened == 0 && g_fake.sensors[2].opened == 0);
    feed(&r, handheld_sensor(3, 1.0f, 2.0f));
    expect_drained(&r);
    CHECK(r.api->set_sensor_enabled(r.api->self, id, true) == MOTECH_OK); /* destroy closes it */
    rig_close(&r);
}

/* The profile comes from the table of the engine, its gyro and rumble from the pad itself. */
static void test_profile(void) {
    fake_reset();
    plug(0, true);
    g_fake.pads[0].type = SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO;
    plug(1, false);
    g_fake.pads[1].type = SDL_GAMEPAD_TYPE_PS5;
    g_fake.pads[1].nameless = true;
    plug(2, true);
    g_fake.pads[2].type = (SDL_GamepadType)99; /* a type of a later SDL */
    Rig r = rig_open();
    MoTechSdlInputPad pad = {0};
    MoTechControllerProfile known = {0};
    CHECK(motech_sdl_input_pad(r.in, 0, &pad) == MOTECH_OK);
    CHECK(strcmp(pad.name, "Fake Pad") == 0);
    CHECK(motech_controller_resolve(0, 0, MOTECH_PAD_NINTENDO_PRO, &known) == MOTECH_OK);
    CHECK(pad.profile.family == known.family && pad.profile.east_label_a == known.east_label_a);
    CHECK(pad.profile.has_gyro && pad.profile.has_rumble && pad.has_accel && !pad.sensing);
    CHECK(motech_sdl_input_pad(r.in, 1, &pad) == MOTECH_OK);
    CHECK(pad.name[0] == 0);
    CHECK(!pad.profile.has_gyro && !pad.profile.has_rumble && !pad.has_accel);
    CHECK(motech_sdl_input_pad(r.in, 2, &pad) == MOTECH_OK);
    CHECK(motech_controller_resolve(0, 0, MOTECH_PAD_STANDARD, &known) == MOTECH_OK);
    CHECK(pad.profile.family == known.family && pad.profile.has_gyro);
    CHECK(motech_sdl_input_pad(nullptr, 0, &pad) == MOTECH_ERR_INVALID);
    CHECK(motech_sdl_input_pad(r.in, 0, nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_sdl_input_pad(r.in, 8, &pad) == MOTECH_ERR_NOT_FOUND);
    rig_close(&r);
}

static void test_rumble(void) {
    fake_reset();
    plug(0, true);
    plug(1, false);
    Rig r = rig_open();
    CHECK(motech_sdl_input_rumble(r.in, 0, 1.0f, 0.5f, 250) == MOTECH_OK);
    CHECK(g_fake.pads[0].slow == 65535 && g_fake.pads[0].fast == 32767);
    CHECK(g_fake.pads[0].milliseconds == 250);
    CHECK(motech_sdl_input_rumble(r.in, 1, 1.0f, 1.0f, 1) == MOTECH_ERR_UNSUPPORTED);
    CHECK(motech_sdl_input_rumble(r.in, 2, 1.0f, 1.0f, 1) == MOTECH_ERR_NOT_FOUND);
    CHECK(motech_sdl_input_rumble(r.in, 0, 1.5f, 0.0f, 1) == MOTECH_ERR_INVALID);
    CHECK(motech_sdl_input_rumble(r.in, 0, 0.0f, NAN, 1) == MOTECH_ERR_INVALID);
    CHECK(motech_sdl_input_rumble(nullptr, 0, 0.0f, 0.0f, 1) == MOTECH_ERR_INVALID);
    rig_close(&r);
}

/* From the events of SDL to the view: each seat turns by its own pad, stick and gyro together. */
static void test_aim(void) {
    static const MoTechGyroTune GYRO = {
        .mode = MOTECH_GYRO_ALWAYS_ON, .sensitivity = 2.0, .vertical_ratio = 1.0};
    static const MoTechLookTune TUNE = {
        .yaw_per_second = -1.0, .pitch_per_second = -1.0, .pitch_min = -1.5, .pitch_max = 1.5};
    fake_reset();
    plug(0, true);
    plug(1, true);
    Rig r = rig_open();
    MoTechGyro gyro[2] = {0};
    MoTechLook look[2] = {0};
    for (uint32_t seat = 0; seat < 2; seat++) {
        CHECK(r.api->set_sensor_enabled(r.api->self, seat, true) == MOTECH_OK);
    }
    for (uint64_t i = 0; i <= 100; i++) {
        for (uint32_t seat = 0; seat < 2; seat++) {
            SDL_Event turn = pad_sensor(seat + 1, SDL_SENSOR_GYRO, 1 + i * 4000000, 0.0f);
            turn.gsensor.data[0] = 0.0f;
            turn.gsensor.data[1] = seat == 0 ? 0.5f : -1.0f;
            turn.gsensor.data[2] = 0.0f;
            feed(&r, turn);
        }
        MoTechSensorEvent s;
        MoTechLookAngles turned = {0};
        while (r.api->poll_sensor(r.api->self, &s) == 1) {
            CHECK(motech_gyro_integrate(&gyro[s.device_id], &GYRO, &s, (MoTechGyroHold){0},
                                        &turned) == MOTECH_OK);
            CHECK(motech_look_turn(&look[s.device_id], &TUNE, turned) == MOTECH_OK);
        }
    }
    CHECK(motech_look_stick(&look[0], &TUNE, 1.0, 0.0, 0.1) == MOTECH_OK);
    CHECK(fabs(look[0].yaw - (0.5 * 2.0 * 0.4 - 0.1)) < 1e-6);
    CHECK(fabs(look[1].yaw + 1.0 * 2.0 * 0.4) < 1e-6);
    rig_close(&r);
}

int main(void) {
    test_create();
    test_keys();
    test_mouse();
    test_wheel();
    test_seats();
    test_plug_refusals();
    test_full();
    test_sensor_gate();
    test_sensor_reconnect();
    test_handheld();
    test_profile();
    test_rumble();
    test_aim();
    if (failures != 0) {
        (void)fprintf(stderr, "%d check(s) failed\n", failures);
    }
    return failures == 0 ? 0 : 1;
}
