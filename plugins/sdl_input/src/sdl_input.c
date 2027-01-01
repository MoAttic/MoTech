#include "motech_sdl_input.h"

#include <SDL3/SDL_init.h>
#include <math.h>
#include <stdlib.h>

#include "motech/input.h"
#include "motech/text.h"

/*
 * SDL events come in through feed and leave through poll and poll_sensor, each from a ring of its
 * own. A game that is busy for a while polls nothing. So motion adds up and an axis keeps its last
 * value in the place where it waits, unless a press came after it.
 */

/** Sizes of the rings and the most events that one SDL event becomes. */
enum { EVENTS = 1024, READINGS = 1024, MOST_FROM_ONE = 32, WHEEL_MOST = 8 };

/** Bits of a press mask. */
constexpr uint32_t MASK_BITS = 32;
static_assert((int)SDL_GAMEPAD_BUTTON_COUNT <= (int)MASK_BITS);
static_assert((int)SDL_GAMEPAD_BUTTON_COUNT + (int)SDL_GAMEPAD_AXIS_COUNT <= MOST_FROM_ONE);

/** The keyboard codes of the engine, see motech/config.h. Below KEY_ASCII_END they are ASCII. */
constexpr uint32_t KEY_ASCII_END = 0x80;
constexpr uint32_t KEY_F1 = 0x121;
/** The buttons of a mouse that the engine names. */
constexpr uint32_t MOUSE_BUTTONS = 8;

constexpr float AXIS_MOST = 32767.0f;
constexpr float RUMBLE_MOST = 65535.0f;

/** One place for a pad. The place keeps its wish for sensors when the pad leaves and comes back. */
typedef struct Pad {
    SDL_Gamepad *handle;
    SDL_JoystickID id;
    uint32_t held;  /* a bit for each button that is down */
    uint32_t moved; /* a bit for each axis away from 0 */
    bool sensing;
} Pad;

/** One sensor of the machine itself. */
typedef struct Sensor {
    SDL_Sensor *handle;
    SDL_SensorID id;
} Sensor;

/** The open devices and the two rings of the plugin. */
struct MoTechSdlInput {
    MoTechInputApi api;
    MoTechPluginInfo info;
    Pad pads[MOTECH_SDL_INPUT_PADS];
    Sensor gyro, accel;
    float wheel_x, wheel_y; /* the part of a notch that is left */
    uint32_t event_first, event_count;
    uint32_t reading_first, reading_count;
    MoTechInputEvent events[EVENTS];
    MoTechSensorEvent readings[READINGS];
};

/* The rings. */

/** Appends an event. The caller has made sure of the room. */
static void push(MoTechSdlInput *in, MoTechInputEvent event) {
    in->events[(in->event_first + in->event_count) % EVENTS] = event;
    in->event_count++;
}

/** Appends a press or a release. */
static void push_button(MoTechSdlInput *in, uint32_t device, uint32_t code, bool down) {
    push(in, (MoTechInputEvent){.type = MOTECH_INPUT_BUTTON,
                                .device = device,
                                .code = code,
                                .value = down ? 1.0f : 0.0f});
}

/** The waiting event of an axis or a motion, or nullptr. A press keeps its place among them. */
static MoTechInputEvent *waiting(MoTechSdlInput *in, MoTechInputSource source) {
    for (uint32_t i = in->event_count; i > 0; i--) {
        MoTechInputEvent *event = &in->events[(in->event_first + i - 1) % EVENTS];
        if (event->type == MOTECH_INPUT_BUTTON) {
            return nullptr;
        }
        bool same = event->type == source.type && event->device == source.device;
        if (same && event->code == source.code) {
            return event;
        }
    }
    return nullptr;
}

/** Hands out the next event. */
static int sdl_poll(void *self, MoTechInputEvent *event) {
    MoTechSdlInput *in = (MoTechSdlInput *)self;
    if (in->event_count == 0) {
        return 0;
    }
    *event = in->events[in->event_first];
    in->event_first = (in->event_first + 1) % EVENTS;
    in->event_count--;
    return 1;
}

/** Hands out the next reading of a sensor. */
static int sdl_poll_sensor(void *self, MoTechSensorEvent *event) {
    MoTechSdlInput *in = (MoTechSdlInput *)self;
    if (in->reading_count == 0) {
        return 0;
    }
    *event = in->readings[in->reading_first];
    in->reading_first = (in->reading_first + 1) % READINGS;
    in->reading_count--;
    return 1;
}

/** Appends a reading. */
static int push_reading(MoTechSdlInput *in, MoTechSensorEvent reading) {
    if (in->reading_count == READINGS) {
        return MOTECH_ERR_FULL;
    }
    in->readings[(in->reading_first + in->reading_count) % READINGS] = reading;
    in->reading_count++;
    return MOTECH_OK;
}

/* Keyboard and mouse. */

/** A key that SDL and the engine number in their own way. */
typedef struct NamedKey {
    SDL_Keycode key;
    uint32_t code;
} NamedKey;

static const NamedKey NAMED_KEYS[] = {
    {SDLK_UP, 0x111},     {SDLK_DOWN, 0x112},  {SDLK_LEFT, 0x113}, {SDLK_RIGHT, 0x114},
    {SDLK_LSHIFT, 0x130}, {SDLK_LCTRL, 0x131}, {SDLK_LALT, 0x132}, {SDLK_RSHIFT, 0x133},
    {SDLK_RCTRL, 0x134},  {SDLK_RALT, 0x135}};

/**
 * The code of a key. A key that the engine has no number for keeps the one that SDL makes of its
 * place on the keyboard. So a letter outside ASCII never takes the number of an arrow.
 */
static uint32_t key_code(const SDL_KeyboardEvent *event) {
    for (size_t i = 0; i < sizeof NAMED_KEYS / sizeof NAMED_KEYS[0]; i++) {
        if (NAMED_KEYS[i].key == event->key) {
            return NAMED_KEYS[i].code;
        }
    }
    if (event->key >= SDLK_F1 && event->key <= SDLK_F12) {
        return KEY_F1 + (event->key - SDLK_F1);
    }
    if (event->key != SDLK_UNKNOWN && event->key < KEY_ASCII_END) {
        return event->key;
    }
    return (uint32_t)event->scancode | SDLK_SCANCODE_MASK;
}

/** Adds raw counts to the motion that waits. */
static void take_motion(MoTechSdlInput *in, const SDL_MouseMotionEvent *event) {
    const MoTechInputSource mouse = {MOTECH_DEVICE_MOUSE, MOTECH_INPUT_MOTION, 0};
    MoTechInputEvent *last = waiting(in, mouse);
    if (last) {
        last->dx += event->xrel;
        last->dy += event->yrel;
        return;
    }
    push(in, (MoTechInputEvent){
                 .type = mouse.type, .device = mouse.device, .dx = event->xrel, .dy = event->yrel});
}

/** Turns the whole notches of one wheel axis into presses and keeps the rest of it. */
static void take_notches(MoTechSdlInput *in, float *left, float moved, const uint32_t codes[2]) {
    *left += moved;
    for (int i = 0; i < WHEEL_MOST && fabsf(*left) >= 1.0f; i++) {
        const uint32_t code = codes[*left > 0.0f ? 0 : 1];
        push_button(in, MOTECH_DEVICE_MOUSE, code, true);
        push_button(in, MOTECH_DEVICE_MOUSE, code, false);
        *left -= copysignf(1.0f, *left);
    }
    *left = fmodf(*left, 1.0f);
}

/** Takes a wheel event in the direction that the hand moved. */
static void take_wheel(MoTechSdlInput *in, const SDL_MouseWheelEvent *event) {
    static const uint32_t TALL[] = {MOTECH_SDL_INPUT_WHEEL_UP, MOTECH_SDL_INPUT_WHEEL_DOWN};
    static const uint32_t WIDE[] = {MOTECH_SDL_INPUT_WHEEL_RIGHT, MOTECH_SDL_INPUT_WHEEL_LEFT};
    if (!isfinite(event->x) || !isfinite(event->y)) {
        return;
    }
    const float way = event->direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
    take_notches(in, &in->wheel_y, event->y * way, TALL);
    take_notches(in, &in->wheel_x, event->x * way, WIDE);
}

/** Takes an event of the keyboard or the mouse. A finger that plays a mouse is no mouse. */
static void feed_desk(MoTechSdlInput *in, const SDL_Event *event) {
    switch (event->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (!event->key.repeat) {
            push_button(in, MOTECH_DEVICE_KEYBOARD, key_code(&event->key), event->key.down);
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event->button.which != SDL_TOUCH_MOUSEID && event->button.button <= MOUSE_BUTTONS) {
            push_button(in, MOTECH_DEVICE_MOUSE, event->button.button, event->button.down);
        }
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (event->motion.which != SDL_TOUCH_MOUSEID) {
            take_motion(in, &event->motion);
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        take_wheel(in, &event->wheel);
        break;
    default:
        break;
    }
}

/* Gamepads. */

/** The place of a pad by its SDL instance, or MOTECH_SDL_INPUT_PADS. Instance 0 is a free place. */
static uint32_t place_of(const MoTechSdlInput *in, SDL_JoystickID id) {
    uint32_t place = 0;
    while (place < MOTECH_SDL_INPUT_PADS && in->pads[place].id != id) {
        place++;
    }
    return place;
}

/** The pad of a device, or nullptr without one. */
static const Pad *pad_at(const MoTechSdlInput *in, uint32_t device_id) {
    bool plugged = device_id < MOTECH_SDL_INPUT_PADS && in->pads[device_id].handle != nullptr;
    return plugged ? &in->pads[device_id] : nullptr;
}

/** Starts or stops the sensors of an open pad, both or none. */
static int switch_pad(const Pad *pad, bool enabled) {
    if (!SDL_GamepadHasSensor(pad->handle, SDL_SENSOR_GYRO)) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    if (!SDL_SetGamepadSensorEnabled(pad->handle, SDL_SENSOR_GYRO, enabled)) {
        return MOTECH_ERR_IO;
    }
    bool whole = !SDL_GamepadHasSensor(pad->handle, SDL_SENSOR_ACCEL) ||
                 SDL_SetGamepadSensorEnabled(pad->handle, SDL_SENSOR_ACCEL, enabled);
    if (!whole && enabled) {
        (void)SDL_SetGamepadSensorEnabled(pad->handle, SDL_SENSOR_GYRO, false);
    }
    return whole ? MOTECH_OK : MOTECH_ERR_IO;
}

/** Opens a pad in the lowest free place. A pad that is open already stays as it is. */
static int open_pad(MoTechSdlInput *in, SDL_JoystickID id) {
    if (place_of(in, id) < MOTECH_SDL_INPUT_PADS) {
        return MOTECH_OK;
    }
    const uint32_t place = place_of(in, 0);
    if (place == MOTECH_SDL_INPUT_PADS) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    SDL_Gamepad *handle = SDL_OpenGamepad(id);
    if (!handle) {
        return MOTECH_ERR_IO;
    }
    Pad *pad = &in->pads[place];
    *pad = (Pad){.handle = handle, .id = id, .sensing = pad->sensing};
    pad->sensing = pad->sensing && switch_pad(pad, true) == MOTECH_OK;
    return MOTECH_OK;
}

/** Brings an axis to a value. */
static void set_axis(MoTechSdlInput *in, uint32_t place, uint32_t axis, float value) {
    const MoTechInputSource source = {MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS,
                                      motech_sdl_input_code(place, axis)};
    const uint32_t bit = UINT32_C(1) << axis;
    Pad *pad = &in->pads[place];
    pad->moved = fabsf(value) > 0.0f ? pad->moved | bit : pad->moved & ~bit;
    MoTechInputEvent *last = waiting(in, source);
    if (last) {
        last->value = value;
        return;
    }
    push(in,
         (MoTechInputEvent){
             .type = source.type, .device = source.device, .code = source.code, .value = value});
}

/** Brings a button up or down. */
static void set_button(MoTechSdlInput *in, uint32_t place, uint32_t button, bool down) {
    const uint32_t bit = UINT32_C(1) << button;
    Pad *pad = &in->pads[place];
    pad->held = down ? pad->held | bit : pad->held & ~bit;
    push_button(in, MOTECH_DEVICE_GAMEPAD, motech_sdl_input_code(place, button), down);
}

/** Closes a pad and lets go of all it held. */
static void drop_pad(MoTechSdlInput *in, uint32_t place) {
    Pad *pad = &in->pads[place];
    for (uint32_t i = 0; i < MASK_BITS; i++) {
        if ((pad->held >> i & 1U) != 0) {
            set_button(in, place, i, false);
        }
        if ((pad->moved >> i & 1U) != 0) {
            set_axis(in, place, i, 0.0f);
        }
    }
    SDL_CloseGamepad(pad->handle);
    *pad = (Pad){.sensing = pad->sensing};
}

/** Takes an event of a pad that is open. */
static void feed_open_pad(MoTechSdlInput *in, const SDL_Event *event, uint32_t place) {
    switch (event->type) {
    case SDL_EVENT_GAMEPAD_REMOVED:
        drop_pad(in, place);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (event->gbutton.button < MASK_BITS) {
            set_button(in, place, event->gbutton.button, event->gbutton.down);
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (event->gaxis.axis < SDL_GAMEPAD_AXIS_COUNT) {
            set_axis(in, place, event->gaxis.axis,
                     fmaxf((float)event->gaxis.value / AXIS_MOST, -1.0f));
        }
        break;
    default:
        break;
    }
}

/** Takes an event of a gamepad. The events of one that is not open change nothing. */
static int feed_pad(MoTechSdlInput *in, const SDL_Event *event) {
    if (event->type == SDL_EVENT_GAMEPAD_ADDED) {
        return open_pad(in, event->gdevice.which);
    }
    /* every gamepad event holds its instance in the same place */
    const uint32_t place = place_of(in, event->gdevice.which);
    if (pad_at(in, place)) {
        feed_open_pad(in, event, place);
    }
    return MOTECH_OK;
}

/* Sensors. */

/** The engine type of a sensor, or 0 for one that nobody reads, such as the left half of a pair. */
static uint32_t sensor_type(int sensor) {
    if (sensor == SDL_SENSOR_GYRO) {
        return MOTECH_INPUT_GYRO;
    }
    return sensor == SDL_SENSOR_ACCEL ? MOTECH_INPUT_ACCEL : 0;
}

/** Takes a reading of a pad whose sensors run. */
static int feed_pad_sensor(MoTechSdlInput *in, const SDL_GamepadSensorEvent *event) {
    const uint32_t place = place_of(in, event->which);
    const uint32_t type = sensor_type(event->sensor);
    const Pad *pad = pad_at(in, place);
    if (!pad || !pad->sensing || type == 0) {
        return MOTECH_OK;
    }
    return push_reading(in, (MoTechSensorEvent){.timestamp_ns = event->sensor_timestamp,
                                                .device_id = place,
                                                .type = type,
                                                .value = motech_vec3(event->data[0], event->data[1],
                                                                     event->data[2])});
}

/** The quarter turns of each display orientation from portrait, counter clockwise. */
static const uint32_t QUARTERS[] = {[SDL_ORIENTATION_UNKNOWN] = 0,
                                    [SDL_ORIENTATION_LANDSCAPE] = 1,
                                    [SDL_ORIENTATION_LANDSCAPE_FLIPPED] = 3,
                                    [SDL_ORIENTATION_PORTRAIT] = 0,
                                    [SDL_ORIENTATION_PORTRAIT_FLIPPED] = 2};

/**
 * Turns a reading of the machine into the axes of the picture. The axes of its sensors are fixed to
 * the case in its natural orientation, and the player holds it as the picture stands.
 */
static MoTechVec3 to_picture(MoTechVec3 value) {
    constexpr uint32_t FULL_TURN = 4;
    const SDL_DisplayID display = SDL_GetPrimaryDisplay();
    const SDL_DisplayOrientation now = SDL_GetCurrentDisplayOrientation(display);
    const SDL_DisplayOrientation natural = SDL_GetNaturalDisplayOrientation(display);
    if (now == SDL_ORIENTATION_UNKNOWN || natural == SDL_ORIENTATION_UNKNOWN) {
        return value;
    }
    const uint32_t turns = (QUARTERS[now] + FULL_TURN - QUARTERS[natural]) % FULL_TURN;
    for (uint32_t i = 0; i < turns; i++) {
        value = motech_vec3(-value.y, value.x, value.z);
    }
    return value;
}

/** Takes a reading of the machine itself. */
static int feed_handheld(MoTechSdlInput *in, const SDL_SensorEvent *event) {
    bool gyro = in->gyro.handle && event->which == in->gyro.id;
    bool accel = in->accel.handle && event->which == in->accel.id;
    if (!gyro && !accel) {
        return MOTECH_OK;
    }
    const MoTechVec3 value = motech_vec3(event->data[0], event->data[1], event->data[2]);
    return push_reading(in,
                        (MoTechSensorEvent){.timestamp_ns = event->sensor_timestamp,
                                            .device_id = MOTECH_SDL_INPUT_HANDHELD,
                                            .type = gyro ? MOTECH_INPUT_GYRO : MOTECH_INPUT_ACCEL,
                                            .value = to_picture(value)});
}

/** The first sensor of a type in this machine, or 0. */
static SDL_SensorID find_sensor(SDL_SensorType type) {
    int count = 0;
    SDL_SensorID found = 0;
    SDL_SensorID *ids = SDL_GetSensors(&count);
    for (int i = 0; ids && i < count && found == 0; i++) {
        found = SDL_GetSensorTypeForID(ids[i]) == type ? ids[i] : 0;
    }
    SDL_free(ids);
    return found;
}

/** Opens a sensor of this machine. False when SDL fails, and true without such a sensor. */
static bool open_sensor(Sensor *sensor, SDL_SensorType type) {
    const SDL_SensorID id = find_sensor(type);
    if (sensor->handle || id == 0) {
        return true;
    }
    *sensor = (Sensor){SDL_OpenSensor(id), id};
    return sensor->handle != nullptr;
}

/** Closes the sensors of this machine. */
static void close_handheld(MoTechSdlInput *in) {
    Sensor *const both[] = {&in->gyro, &in->accel};
    for (size_t i = 0; i < sizeof both / sizeof both[0]; i++) {
        if (both[i]->handle) {
            SDL_CloseSensor(both[i]->handle);
        }
        *both[i] = (Sensor){0};
    }
}

/** Starts or stops the sensors of this machine. */
static int switch_handheld(MoTechSdlInput *in, bool enabled) {
    if (!enabled) {
        close_handheld(in);
    }
    if (!motech_sdl_input_has_handheld()) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (enabled &&
        !(open_sensor(&in->gyro, SDL_SENSOR_GYRO) && open_sensor(&in->accel, SDL_SENSOR_ACCEL))) {
        close_handheld(in);
        return MOTECH_ERR_IO;
    }
    return MOTECH_OK;
}

/** Starts or stops the sensors of a device. */
static int sdl_set_sensor_enabled(void *self, uint32_t device_id, bool enabled) {
    MoTechSdlInput *in = (MoTechSdlInput *)self;
    if (device_id == MOTECH_SDL_INPUT_HANDHELD) {
        return switch_handheld(in, enabled);
    }
    if (device_id > MOTECH_SDL_INPUT_HANDHELD) {
        return MOTECH_ERR_NOT_FOUND;
    }
    Pad *pad = &in->pads[device_id];
    if (!pad->handle) {
        pad->sensing = pad->sensing && enabled; /* a pad that comes back stays off too */
        return MOTECH_ERR_NOT_FOUND;
    }
    const int rc = switch_pad(pad, enabled);
    pad->sensing = enabled && rc == MOTECH_OK;
    return rc;
}

/* The plugin. */

int motech_sdl_input_feed(MoTechSdlInput *input, const SDL_Event *event) {
    if (!input || !event) {
        return MOTECH_ERR_INVALID;
    }
    if (event->type == SDL_EVENT_GAMEPAD_SENSOR_UPDATE) {
        return feed_pad_sensor(input, &event->gsensor);
    }
    if (event->type == SDL_EVENT_SENSOR_UPDATE) {
        return feed_handheld(input, &event->sensor);
    }
    bool desk = event->type >= SDL_EVENT_KEY_DOWN && event->type <= SDL_EVENT_MOUSE_WHEEL;
    bool pad =
        event->type >= SDL_EVENT_GAMEPAD_AXIS_MOTION && event->type <= SDL_EVENT_GAMEPAD_REMOVED;
    if (!desk && !pad) {
        return MOTECH_OK;
    }
    if (EVENTS - input->event_count < MOST_FROM_ONE) {
        return MOTECH_ERR_FULL;
    }
    if (pad) {
        return feed_pad(input, event);
    }
    feed_desk(input, event);
    return MOTECH_OK;
}

/** Opens the pads that SDL knows. SDL reports each again, and the title hears of a failure then. */
static void open_known_pads(MoTechSdlInput *in) {
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    for (int i = 0; ids && i < count; i++) {
        (void)open_pad(in, ids[i]);
    }
    SDL_free(ids);
}

int motech_sdl_input_create(MoTechSdlInput **out, char *error, size_t error_bytes) {
    if (!out) {
        motech_text_message(error, error_bytes, "the plugin has nowhere to go");
        return MOTECH_ERR_INVALID;
    }
    MoTechSdlInput *in = (MoTechSdlInput *)calloc(1, sizeof *in);
    if (!in) {
        motech_text_message(error, error_bytes, "no memory for the input plugin");
        return MOTECH_ERR_NOMEM;
    }
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_SENSOR)) {
        motech_text_message(error, error_bytes, "SDL has no gamepads or sensors: %s",
                            SDL_GetError());
        free(in);
        return MOTECH_ERR_IO;
    }
    in->api = (MoTechInputApi){.self = in,
                               .poll = sdl_poll,
                               .poll_sensor = sdl_poll_sensor,
                               .set_sensor_enabled = sdl_set_sensor_enabled};
    in->info = (MoTechPluginInfo){.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                                  .kind = MOTECH_PLUGIN_INPUT,
                                  .api_size = sizeof in->api,
                                  .name = "sdl_input",
                                  .api = &in->api};
    open_known_pads(in);
    *out = in;
    return MOTECH_OK;
}

void motech_sdl_input_destroy(MoTechSdlInput *input) {
    if (!input) {
        return;
    }
    for (size_t i = 0; i < MOTECH_SDL_INPUT_PADS; i++) {
        if (input->pads[i].handle) {
            SDL_CloseGamepad(input->pads[i].handle);
        }
    }
    close_handheld(input);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_SENSOR);
    free(input);
}

const MoTechPluginInfo *motech_sdl_input_plugin(const MoTechSdlInput *input) {
    return input ? &input->info : nullptr;
}

bool motech_sdl_input_has_handheld(void) {
    return find_sensor(SDL_SENSOR_GYRO) != 0;
}

/* The pad types of SDL and of the engine have the same numbers. A type that SDL adds later is a
 * gamepad like any other. */
static_assert((int)SDL_GAMEPAD_TYPE_UNKNOWN == (int)MOTECH_PAD_UNKNOWN);
static_assert((int)SDL_GAMEPAD_TYPE_STANDARD == (int)MOTECH_PAD_STANDARD);
static_assert((int)SDL_GAMEPAD_TYPE_XBOX360 == (int)MOTECH_PAD_XBOX360);
static_assert((int)SDL_GAMEPAD_TYPE_XBOXONE == (int)MOTECH_PAD_XBOXONE);
static_assert((int)SDL_GAMEPAD_TYPE_PS3 == (int)MOTECH_PAD_PS3);
static_assert((int)SDL_GAMEPAD_TYPE_PS4 == (int)MOTECH_PAD_PS4);
static_assert((int)SDL_GAMEPAD_TYPE_PS5 == (int)MOTECH_PAD_PS5);
static_assert((int)SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO == (int)MOTECH_PAD_NINTENDO_PRO);
static_assert((int)SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT == (int)MOTECH_PAD_JOYCON_LEFT);
static_assert((int)SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT == (int)MOTECH_PAD_JOYCON_RIGHT);
static_assert((int)SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR == (int)MOTECH_PAD_JOYCON_PAIR);

int motech_sdl_input_pad(const MoTechSdlInput *input, uint32_t device_id, MoTechSdlInputPad *out) {
    if (!input || !out) {
        return MOTECH_ERR_INVALID;
    }
    const Pad *pad = pad_at(input, device_id);
    if (!pad) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const SDL_GamepadType reported = SDL_GetGamepadType(pad->handle);
    const bool known = (unsigned)reported < MOTECH_PAD_TYPE_COUNT;
    const char *name = SDL_GetGamepadName(pad->handle);
    MoTechSdlInputPad found = {.name = name ? name : "",
                               .joystick = pad->id,
                               .has_accel = SDL_GamepadHasSensor(pad->handle, SDL_SENSOR_ACCEL),
                               .sensing = pad->sensing};
    const int rc = motech_controller_resolve(
        SDL_GetGamepadVendor(pad->handle), SDL_GetGamepadProduct(pad->handle),
        known ? (int)reported : (int)MOTECH_PAD_STANDARD, &found.profile);
    if (rc != MOTECH_OK) {
        return rc;
    }
    found.profile.has_gyro = SDL_GamepadHasSensor(pad->handle, SDL_SENSOR_GYRO);
    found.profile.has_rumble = SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad->handle),
                                                      SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
    *out = found;
    return MOTECH_OK;
}

/** True for a strength from 0 to 1. */
static bool strength_ok(float strength) {
    return strength >= 0.0f && strength <= 1.0f;
}

int motech_sdl_input_rumble(MoTechSdlInput *input, uint32_t device_id, float slow, float fast,
                            uint32_t milliseconds) {
    if (!input || !strength_ok(slow) || !strength_ok(fast)) {
        return MOTECH_ERR_INVALID;
    }
    const Pad *pad = pad_at(input, device_id);
    if (!pad) {
        return MOTECH_ERR_NOT_FOUND;
    }
    return SDL_RumbleGamepad(pad->handle, (uint16_t)(slow * RUMBLE_MOST),
                             (uint16_t)(fast * RUMBLE_MOST), milliseconds)
               ? MOTECH_OK
               : MOTECH_ERR_UNSUPPORTED;
}
