#ifndef MOTECH_SDL_INPUT_FAKE_SDL_H
#define MOTECH_SDL_INPUT_FAKE_SDL_H

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <stdint.h>

/*
 * An SDL3 without a machine. A test says which pads and sensors exist, and the fake counts what the
 * plugin opens, closes, starts and frees, and every use that the real SDL forbids.
 */

enum { FAKE_PADS = 12, FAKE_SENSORS = 4 };

/* One pad. Its instance is its place plus 1. */
typedef struct FakePad {
    bool plugged, has_gyro, has_accel, rumbles, nameless;
    bool gyro_fails, accel_fails; /* the sensor does not start */
    bool gyro_runs, accel_runs;
    bool open_fails;
    int opened; /* opens minus closes */
    uint16_t vendor, product;
    SDL_GamepadType type;
    uint16_t slow, fast;
    uint32_t milliseconds;
} FakePad;

/* One sensor of the machine. Its instance is its place plus 1. */
typedef struct FakeSensor {
    SDL_SensorType type;
    bool open_fails;
    int opened;
} FakeSensor;

/* The state of the fake. */
typedef struct FakeSdl {
    bool init_fails;
    SDL_InitFlags running;
    FakePad pads[FAKE_PADS];
    FakeSensor sensors[FAKE_SENSORS];
    SDL_DisplayOrientation now, natural;
    int lists;  /* lists handed out and not freed */
    int misuse; /* uses that SDL forbids */
} FakeSdl;

extern FakeSdl g_fake;

/* Starts over with an SDL that works and a machine without pads and sensors. */
void fake_reset(void);

#endif
