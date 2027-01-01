#include "motech/orientation.h"

#include <math.h>
#include <string.h>

/** The screenOrientation constants of android.content.pm.ActivityInfo. */
enum {
    REQUEST_NOSENSOR = 5,
    REQUEST_SENSOR_LANDSCAPE = 6,
    REQUEST_FULL_SENSOR = 10,
    REQUEST_FULL_USER = 13
};

/** What one value is. */
typedef struct Choice {
    const char *key, *label;
    uint32_t turns;
    int32_t request;
} Choice;

static const Choice CHOICES[MOTECH_ORIENTATION_COUNT] = {
    [MOTECH_ORIENTATION_AUTO] = {"auto", "AUTO", 0, REQUEST_FULL_SENSOR},
    [MOTECH_ORIENTATION_SYSTEM] = {"system", "SYSTEM", 0, REQUEST_FULL_USER},
    [MOTECH_ORIENTATION_LANDSCAPE] = {"landscape", "LANDSCAPE", 0, REQUEST_SENSOR_LANDSCAPE},
    [MOTECH_ORIENTATION_0] = {"0", "0", 0, REQUEST_NOSENSOR},
    [MOTECH_ORIENTATION_90] = {"90", "90", 1, REQUEST_NOSENSOR},
    [MOTECH_ORIENTATION_180] = {"180", "180", 2, REQUEST_NOSENSOR},
    [MOTECH_ORIENTATION_270] = {"270", "270", 3, REQUEST_NOSENSOR},
};

/** The row of a value, or nullptr outside the setting. */
static const Choice *choice_of(MoTechOrientation value) {
    return value < MOTECH_ORIENTATION_COUNT ? &CHOICES[value] : nullptr;
}

const char *motech_orientation_key(MoTechOrientation value) {
    const Choice *choice = choice_of(value);
    return choice ? choice->key : nullptr;
}

const char *motech_orientation_label(MoTechOrientation value) {
    const Choice *choice = choice_of(value);
    return choice ? choice->label : nullptr;
}

int motech_orientation_parse(const char *text, MoTechOrientation *out) {
    if (!text || !out) {
        return MOTECH_ERR_INVALID;
    }
    for (uint32_t i = 0; i < MOTECH_ORIENTATION_COUNT; i++) {
        if (strcmp(text, CHOICES[i].key) == 0) {
            *out = (MoTechOrientation)i;
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_INVALID;
}

MoTechOrientation motech_orientation_default(MoTechOrientationHost host) {
    return host == MOTECH_ORIENTATION_ANDROID ? MOTECH_ORIENTATION_LANDSCAPE : MOTECH_ORIENTATION_0;
}

int motech_orientation_turns(MoTechOrientation value, uint32_t *turns) {
    const Choice *choice = choice_of(value);
    if (!choice || !turns) {
        return MOTECH_ERR_INVALID;
    }
    *turns = choice->turns;
    return MOTECH_OK;
}

int motech_orientation_android_request(MoTechOrientation value, int32_t *out) {
    const Choice *choice = choice_of(value);
    if (!choice || !out) {
        return MOTECH_ERR_INVALID;
    }
    *out = choice->request;
    return MOTECH_OK;
}

int motech_orientation_size(uint32_t turns, int32_t width, int32_t height, int32_t *out_width,
                            int32_t *out_height) {
    const bool asked = turns < MOTECH_ORIENTATION_TURNS && width >= 0 && height >= 0;
    const bool taken = out_width && out_height;
    if (!asked || !taken) {
        return MOTECH_ERR_INVALID;
    }
    const bool swaps = turns % 2 != 0;
    *out_width = swaps ? height : width;
    *out_height = swaps ? width : height;
    return MOTECH_OK;
}

/** True when both parts of a place are finite. */
static bool finite_point(MoTechOrientationPoint p) {
    return isfinite(p.x) && isfinite(p.y);
}

int motech_orientation_delta(uint32_t turns, MoTechOrientationPoint moved,
                             MoTechOrientationPoint *out) {
    const bool asked = turns < MOTECH_ORIENTATION_TURNS && finite_point(moved);
    if (!asked || !out) {
        return MOTECH_ERR_INVALID;
    }
    const float turned_x[MOTECH_ORIENTATION_TURNS] = {moved.x, moved.y, -moved.x, -moved.y};
    const float turned_y[MOTECH_ORIENTATION_TURNS] = {moved.y, -moved.x, -moved.y, moved.x};
    *out = (MoTechOrientationPoint){turned_x[turns], turned_y[turns]};
    return MOTECH_OK;
}

int motech_orientation_point(uint32_t turns, MoTechOrientationPoint glass,
                             MoTechOrientationPoint place, MoTechOrientationPoint *out) {
    const bool sized = finite_point(glass) && glass.x >= 0.0f && glass.y >= 0.0f;
    const bool asked = turns < MOTECH_ORIENTATION_TURNS && finite_point(place);
    const bool taken = sized && asked;
    if (!taken || !out) {
        return MOTECH_ERR_INVALID;
    }
    const float turned_x[MOTECH_ORIENTATION_TURNS] = {place.x, place.y, glass.x - place.x,
                                                      glass.y - place.y};
    const float turned_y[MOTECH_ORIENTATION_TURNS] = {place.y, glass.x - place.x, glass.y - place.y,
                                                      place.x};
    *out = (MoTechOrientationPoint){turned_x[turns], turned_y[turns]};
    return MOTECH_OK;
}
