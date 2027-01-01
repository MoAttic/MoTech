#ifndef MOTECH_ORIENTATION_H
#define MOTECH_ORIENTATION_H

#include <stdint.h>

#include "motech/status.h"

/**
 * @module The Screen Orientation setting of a game: its values, their stored words and labels, the
 * default of a phone and of a PC, the request an Android Activity makes for each and the turn of
 * the picture and of every pointer for the fixed angles. A turn counts quarter turns clockwise of
 * the picture on the glass. The logical size is the one the game lays out, and the physical size is
 * the one of the glass. A caller MUST check the status of a call before it reads an output.
 */

/** The config variable that keeps the setting of a device. */
#define MOTECH_ORIENTATION_CVAR "r_orientation"
/** The label of the menu row. */
#define MOTECH_ORIENTATION_ROW_LABEL "Screen Orientation"
/** The quarter turns of a full turn. */
#define MOTECH_ORIENTATION_TURNS 4

/**
 * A value of the setting.
 * @behavior Names the three values that leave the picture upright and the four fixed angles.
 * @invariant MOTECH_ORIENTATION_AUTO is 0 and the values stand in menu order.
 */
typedef enum MoTechOrientation : uint32_t {
    MOTECH_ORIENTATION_AUTO = 0,
    MOTECH_ORIENTATION_SYSTEM,
    MOTECH_ORIENTATION_LANDSCAPE,
    MOTECH_ORIENTATION_0,
    MOTECH_ORIENTATION_90,
    MOTECH_ORIENTATION_180,
    MOTECH_ORIENTATION_270,
    MOTECH_ORIENTATION_COUNT
} MoTechOrientation;

/**
 * The kind of device a game runs on.
 * @behavior Names a PC with its monitor and an Android device.
 * @invariant MOTECH_ORIENTATION_PC is 0.
 */
typedef enum MoTechOrientationHost : uint32_t {
    MOTECH_ORIENTATION_PC = 0,
    MOTECH_ORIENTATION_ANDROID
} MoTechOrientationHost;

/**
 * A place or a movement on a surface.
 * @behavior Holds the x and y as floats, measured right and down.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechOrientationPoint {
    float x, y;
} MoTechOrientationPoint;

/**
 * The stored word of a value.
 * @behavior Returns "auto", "system", "landscape", "0", "90", "180" or "270".
 * @invariant Returns nullptr for a value outside the setting.
 */
const char *motech_orientation_key(MoTechOrientation value);
/**
 * The menu text of a value.
 * @behavior Returns "AUTO", "SYSTEM", "LANDSCAPE", "0", "90", "180" or "270".
 * @invariant Returns nullptr for a value outside the setting.
 */
const char *motech_orientation_label(MoTechOrientation value);
/**
 * Reads a stored word.
 * @behavior Writes the value whose word is exactly the text.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for any other text or a null.
 */
[[nodiscard]] int motech_orientation_parse(const char *text, MoTechOrientation *out);
/**
 * The value of a device that has stored none.
 * @behavior A PC starts at 0 degrees and an Android device at landscape.
 * @invariant Every host other than Android is a PC.
 */
MoTechOrientation motech_orientation_default(MoTechOrientationHost host);
/**
 * The turn of the picture of a value.
 * @behavior Writes 1, 2 or 3 for 90, 180 and 270 degrees and 0 for every other value.
 * @invariant Returns MOTECH_ERR_INVALID and leaves turns unchanged for a value outside the setting
 * or a null.
 */
[[nodiscard]] int motech_orientation_turns(MoTechOrientation value, uint32_t *turns);
/**
 * The request of an Android Activity for a value.
 * @behavior Writes the screenOrientation constant: fullSensor for auto, fullUser for system,
 * sensorLandscape for landscape and nosensor for a fixed angle, whose turn the game draws itself.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a value outside the setting or
 * a null.
 */
[[nodiscard]] int motech_orientation_android_request(MoTechOrientation value, int32_t *out);
/**
 * The logical size of a physical one.
 * @behavior Swaps width and height for an odd turn.
 * @invariant Returns MOTECH_ERR_INVALID and leaves both outputs unchanged for turns past 3, a
 * negative side or a null. The same call gives the physical size of a logical one.
 */
[[nodiscard]] int motech_orientation_size(uint32_t turns, int32_t width, int32_t height,
                                          int32_t *out_width, int32_t *out_height);
/**
 * The logical place of a place on the glass.
 * @behavior Takes a place measured from the top left of a physical surface, whose width and height
 * glass holds as x and y, and writes the place measured from the top left of the logical surface.
 * Normalized places take a glass of 1 by 1.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for turns past 3, a value that is
 * not finite, a negative side or a null.
 */
[[nodiscard]] int motech_orientation_point(uint32_t turns, MoTechOrientationPoint glass,
                                           MoTechOrientationPoint place,
                                           MoTechOrientationPoint *out);
/**
 * The logical movement of a movement on the glass, as a relative mouse gives it.
 * @behavior Turns the vector back by the turn of the picture.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for turns past 3, a value that is
 * not finite or a null.
 */
[[nodiscard]] int motech_orientation_delta(uint32_t turns, MoTechOrientationPoint moved,
                                           MoTechOrientationPoint *out);

#endif
