#ifndef MOTECH_SEAT_H
#define MOTECH_SEAT_H

#include <stdbool.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module Per seat gamepad tuning: dead zones, response curves, vertical ratio, invert, trigger
 * threshold with hysteresis, vibration level and the semantic face button layout. Pure math with no
 * device calls. Each seat owns one MoTechSeatTuning, so seats never share state. A tuning MUST pass
 * motech_seat_validate before it is used.
 */

/**
 * The shape of the stick dead zone.
 * @behavior Names whether the dead zone works on the vector length or on each axis alone.
 * @invariant RADIAL is 0 and AXIAL is 1.
 */
typedef enum MoTechSeatShape {
    MOTECH_SEAT_SHAPE_RADIAL = 0,
    MOTECH_SEAT_SHAPE_AXIAL = 1
} MoTechSeatShape;

/**
 * The response curve of the look stick.
 * @behavior Names the curve applied to a stick magnitude after the dead zones.
 * @invariant LINEAR is 0, PRECISE is 1 and DYNAMIC is 2.
 */
typedef enum MoTechSeatCurve {
    MOTECH_SEAT_CURVE_LINEAR = 0,
    MOTECH_SEAT_CURVE_PRECISE = 1,
    MOTECH_SEAT_CURVE_DYNAMIC = 2
} MoTechSeatCurve;

/**
 * The stick layout of a seat.
 * @behavior Names which stick moves and which one looks.
 * @invariant DEFAULT is 0 and SOUTHPAW is 1. The math here does not swap sticks, the caller reads
 * this field to route them.
 */
typedef enum MoTechSeatStickLayout {
    MOTECH_SEAT_STICKS_DEFAULT = 0,
    MOTECH_SEAT_STICKS_SOUTHPAW = 1
} MoTechSeatStickLayout;

/**
 * The factory settings and the ends of every range, in the units of the field.
 * @behavior Names the default dead zone and trigger threshold and the limits validation checks.
 * @invariant Every limit is inclusive.
 */
enum {
    MOTECH_SEAT_FACTORY_DEAD_ZONE = 24,
    MOTECH_SEAT_FACTORY_TRIGGER = 50,
    MOTECH_SEAT_FACTORY_SENSITIVITY = 16,
    MOTECH_SEAT_MAX_DEAD_ZONE = 50,
    MOTECH_SEAT_MAX_OUTER_DEAD_ZONE = 20,
    MOTECH_SEAT_MIN_SENSITIVITY = 1,
    MOTECH_SEAT_MAX_SENSITIVITY = 32,
    MOTECH_SEAT_MIN_VERTICAL_RATIO = 25,
    MOTECH_SEAT_MAX_VERTICAL_RATIO = 200,
    MOTECH_SEAT_MIN_TRIGGER = 5,
    MOTECH_SEAT_MAX_TRIGGER = 95,
    MOTECH_SEAT_MAX_VIBRATION = 100
};

/**
 * The tuning of one seat. Every field is an integer in its range.
 * @behavior Holds the rows of the gamepad settings. The move and the look dead zone are 0 to 50
 * percent and the outer one is 0 to 20 percent. The trigger threshold is 5 to 95 percent. The move
 * and the look sensitivity are 1 to 32, where 16 is 1.0x. The look vertical ratio is 25 to 200
 * percent. The look stick and the move stick each invert x and y. The vibration switch is 0 or 1
 * and its strength is 0 to 100 percent. MoTechSeatShape, MoTechSeatCurve and MoTechSeatStickLayout
 * name the other choices. It has no mouse field.
 * @invariant A value is a plain copy. motech_seat_validate tells whether it is in range.
 */
typedef struct MoTechSeatTuning {
    int move_dead_zone;
    int look_dead_zone;
    int outer_dead_zone;
    int shape;
    int curve;
    int trigger_threshold;
    int move_sensitivity;
    int look_sensitivity;
    int look_vertical_ratio;
    int stick_invert_x;
    int stick_invert_y;
    int move_invert_x;
    int move_invert_y;
    int stick_layout;
    int vibration;
    int vibration_strength;
} MoTechSeatTuning;

/**
 * A stick vector.
 * @behavior Holds x and y, each about -1 to 1 for a stick.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechSeatVec {
    float x, y;
} MoTechSeatVec;

/**
 * The button layout of a seat.
 * @behavior Names which of the south and east face buttons confirms.
 * @invariant SOUTH_CONFIRM is 0 and EAST_CONFIRM is 1.
 */
typedef enum MoTechSeatLayout {
    MOTECH_SEAT_SOUTH_CONFIRM = 0,
    MOTECH_SEAT_EAST_CONFIRM = 1
} MoTechSeatLayout;

/**
 * A physical face button by its place on the pad.
 * @behavior Names the south, east, west or north face button.
 * @invariant The values start at 0.
 */
typedef enum MoTechSeatFace {
    MOTECH_SEAT_FACE_SOUTH = 0,
    MOTECH_SEAT_FACE_EAST,
    MOTECH_SEAT_FACE_WEST,
    MOTECH_SEAT_FACE_NORTH
} MoTechSeatFace;

/**
 * What a face button means to the game.
 * @behavior Names confirm, cancel, option or action.
 * @invariant The values start at 0 and each layout maps the four faces onto the four meanings
 * one to one.
 */
typedef enum MoTechSeatSemantic {
    MOTECH_SEAT_CONFIRM = 0,
    MOTECH_SEAT_CANCEL,
    MOTECH_SEAT_OPTION,
    MOTECH_SEAT_ACTION
} MoTechSeatSemantic;

/**
 * The factory tuning.
 * @behavior Returns dead zones 24, 24 and 0 percent, radial shape, linear curve and trigger 50
 * percent. Sensitivities are 16, the vertical ratio is 100 and nothing is inverted. The sticks are
 * default and vibration is on at 100.
 * @invariant The result passes motech_seat_validate.
 */
[[nodiscard]] MoTechSeatTuning motech_seat_defaults(void);

/**
 * Checks a tuning against every range.
 * @behavior Returns MOTECH_OK when each field is inside its range and each switch and enum field
 * holds a defined value.
 * @invariant Returns MOTECH_ERR_INVALID for a null tuning or any field out of range. Nothing is
 * clamped and the tuning is not changed.
 */
int motech_seat_validate(const MoTechSeatTuning *t);

/**
 * The move stick through its dead zones, shape, sensitivity and invert.
 * @behavior Returns the move vector. The curve is always linear. The gain is sensitivity over 16
 * and the result is cut back to the unit circle. Invert x and y apply last.
 * @invariant The tuning must be non null. The input is not changed. The same tuning and input
 * always give the same vector. An axis that is not a number reads as 0 and an infinite one as
 * full travel, 1 with its sign.
 */
[[nodiscard]] MoTechSeatVec motech_seat_move(MOTECH_NONNULL(const MoTechSeatTuning *) t, float x,
                                             float y);

/**
 * The first look step: dead zones, shape and curve.
 * @behavior Returns the look stick after the look dead zone, the outer dead zone, the shape and
 * the look curve. The sensitivity is a gain the caller applies, between the two look steps.
 * @invariant The tuning must be non null. An axis that is not a number reads as 0 and an infinite
 * one as full travel, 1 with its sign. A radial result keeps the direction of the input as read
 * that way.
 */
[[nodiscard]] MoTechSeatVec motech_seat_look_shape(MOTECH_NONNULL(const MoTechSeatTuning *) t,
                                                   float x, float y);

/**
 * The second look step: vertical ratio and invert.
 * @behavior Multiplies y by the vertical ratio over 100, then negates x for stick invert x and
 * y for stick invert y.
 * @invariant The tuning must be non null. A component that is not a number reads as 0, and one
 * that is infinite or overflows holds at the largest finite float with its sign.
 */
[[nodiscard]] MoTechSeatVec motech_seat_look_scale(MOTECH_NONNULL(const MoTechSeatTuning *) t,
                                                   MoTechSeatVec v);

/**
 * The trigger as a button with hysteresis.
 * @behavior Takes the trigger travel 0 to 1 and whether the button was down. It goes down when
 * the travel reaches the threshold and goes up when the travel falls below the threshold minus
 * one tenth of full travel. Between the two it keeps its previous state.
 * @invariant The tuning must be non null. A trigger at rest (travel 0 or less) is always up, even
 * when the threshold minus one tenth is 0 or less. A travel that is not a number is up.
 */
[[nodiscard]] bool motech_seat_trigger_down(MOTECH_NONNULL(const MoTechSeatTuning *) t,
                                            float travel, bool was_down);

/**
 * The motor level of one seat.
 * @behavior Returns 0 when vibration is off, else the vibration strength over 100.
 * @invariant The tuning must be non null. The level is in 0 to 1 and depends on that seat alone.
 */
[[nodiscard]] float motech_seat_rumble(MOTECH_NONNULL(const MoTechSeatTuning *) t);

/**
 * Maps a physical face button to its meaning.
 * @behavior South confirm: south confirms, east cancels. East confirm: east confirms, south
 * cancels. In both layouts west is action and north is option.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for an unknown layout or face,
 * or a null out.
 */
int motech_seat_semantic(MoTechSeatLayout layout, MoTechSeatFace face, MoTechSeatSemantic *out);

#endif
