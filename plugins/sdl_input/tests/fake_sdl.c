#include "fake_sdl.h"

#include <stdlib.h>
#include <string.h>

FakeSdl g_fake;

void fake_reset(void) {
    memset(&g_fake, 0, sizeof g_fake);
}

/* A handle is the address of the record it stands for. */
static FakePad *pad_of(SDL_Gamepad *handle) {
    FakePad *pad = (FakePad *)(void *)handle;
    if (pad == nullptr || pad->opened != 1) {
        g_fake.misuse++;
        return &g_fake.pads[0];
    }
    return pad;
}

const char *SDL_GetError(void) {
    return "the fake refuses";
}

void SDL_free(void *memory) {
    g_fake.lists -= memory ? 1 : 0;
    free(memory);
}

bool SDL_InitSubSystem(SDL_InitFlags flags) {
    if (!g_fake.init_fails) {
        g_fake.running |= flags;
    }
    return !g_fake.init_fails;
}

void SDL_QuitSubSystem(SDL_InitFlags flags) {
    g_fake.misuse += (g_fake.running & flags) == flags ? 0 : 1;
    g_fake.running &= ~flags;
}

/* A list as SDL gives it, which ends with a 0. */
static uint32_t *new_list(size_t room) {
    uint32_t *list = (uint32_t *)calloc(room + 1, sizeof(uint32_t));
    g_fake.lists += list ? 1 : 0;
    return list;
}

SDL_JoystickID *SDL_GetGamepads(int *count) {
    uint32_t *list = new_list(FAKE_PADS);
    *count = 0;
    for (uint32_t i = 0; list && i < FAKE_PADS; i++) {
        if (g_fake.pads[i].plugged) {
            list[(*count)++] = i + 1;
        }
    }
    return list;
}

SDL_Gamepad *SDL_OpenGamepad(SDL_JoystickID id) {
    if (id == 0 || id > FAKE_PADS || g_fake.pads[id - 1].open_fails) {
        return nullptr;
    }
    g_fake.pads[id - 1].opened++;
    return (SDL_Gamepad *)(void *)&g_fake.pads[id - 1];
}

void SDL_CloseGamepad(SDL_Gamepad *handle) {
    FakePad *pad = pad_of(handle);
    pad->opened--;
    pad->gyro_runs = false;
    pad->accel_runs = false;
}

const char *SDL_GetGamepadName(SDL_Gamepad *handle) {
    return pad_of(handle)->nameless ? nullptr : "Fake Pad";
}

SDL_GamepadType SDL_GetGamepadType(SDL_Gamepad *handle) {
    return pad_of(handle)->type;
}

Uint16 SDL_GetGamepadVendor(SDL_Gamepad *handle) {
    return pad_of(handle)->vendor;
}

Uint16 SDL_GetGamepadProduct(SDL_Gamepad *handle) {
    return pad_of(handle)->product;
}

/* The properties of a pad are its instance. */
SDL_PropertiesID SDL_GetGamepadProperties(SDL_Gamepad *handle) {
    return (SDL_PropertiesID)(pad_of(handle) - g_fake.pads) + 1;
}

bool SDL_GetBooleanProperty(SDL_PropertiesID props, const char *name, bool default_value) {
    if (strcmp(name, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN) != 0) {
        g_fake.misuse++;
        return default_value;
    }
    return g_fake.pads[props - 1].rumbles;
}

bool SDL_GamepadHasSensor(SDL_Gamepad *handle, SDL_SensorType type) {
    const FakePad *pad = pad_of(handle);
    return type == SDL_SENSOR_GYRO ? pad->has_gyro : type == SDL_SENSOR_ACCEL && pad->has_accel;
}

bool SDL_SetGamepadSensorEnabled(SDL_Gamepad *handle, SDL_SensorType type, bool enabled) {
    FakePad *pad = pad_of(handle);
    const bool gyro = type == SDL_SENSOR_GYRO;
    g_fake.misuse += SDL_GamepadHasSensor(handle, type) ? 0 : 1;
    if (enabled && (gyro ? pad->gyro_fails : pad->accel_fails)) {
        return false;
    }
    *(gyro ? &pad->gyro_runs : &pad->accel_runs) = enabled;
    return true;
}

bool SDL_RumbleGamepad(SDL_Gamepad *handle, Uint16 slow, Uint16 fast, Uint32 milliseconds) {
    FakePad *pad = pad_of(handle);
    pad->slow = slow;
    pad->fast = fast;
    pad->milliseconds = milliseconds;
    return pad->rumbles;
}

SDL_SensorID *SDL_GetSensors(int *count) {
    uint32_t *list = new_list(FAKE_SENSORS);
    *count = 0;
    for (uint32_t i = 0; list && i < FAKE_SENSORS; i++) {
        if (g_fake.sensors[i].type != SDL_SENSOR_UNKNOWN) {
            list[(*count)++] = i + 1;
        }
    }
    return list;
}

SDL_SensorType SDL_GetSensorTypeForID(SDL_SensorID id) {
    return g_fake.sensors[id - 1].type;
}

SDL_Sensor *SDL_OpenSensor(SDL_SensorID id) {
    if (g_fake.sensors[id - 1].open_fails) {
        return nullptr;
    }
    g_fake.sensors[id - 1].opened++;
    return (SDL_Sensor *)(void *)&g_fake.sensors[id - 1];
}

void SDL_CloseSensor(SDL_Sensor *handle) {
    FakeSensor *sensor = (FakeSensor *)(void *)handle;
    g_fake.misuse += sensor->opened == 1 ? 0 : 1;
    sensor->opened--;
}

SDL_DisplayID SDL_GetPrimaryDisplay(void) {
    return 1;
}

SDL_DisplayOrientation SDL_GetCurrentDisplayOrientation(SDL_DisplayID display) {
    g_fake.misuse += display == 1 ? 0 : 1;
    return g_fake.now;
}

SDL_DisplayOrientation SDL_GetNaturalDisplayOrientation(SDL_DisplayID display) {
    g_fake.misuse += display == 1 ? 0 : 1;
    return g_fake.natural;
}
