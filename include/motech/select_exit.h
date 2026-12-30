#ifndef MOTECH_SELECT_EXIT_H
#define MOTECH_SELECT_EXIT_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module The way a pack character leaves the character select screen, read from the optional file
 * motech.select-exit/1: the move it plays, the prop that comes along and the path both take. Places
 * are in metres, right handed with y up, and count from where the character stood. It is picture
 * alone and no part of the tick state.
 */

/* The most keys of a path and rolling parts of a prop. */
constexpr size_t MOTECH_SELECT_EXIT_KEYS_MAX = 64;
constexpr size_t MOTECH_SELECT_EXIT_ROLLING_MAX = 8;
/* The bytes of a move name, of a node name and of the path of a model, the NUL included. */
constexpr size_t MOTECH_SELECT_EXIT_NAME_MAX = 64;
constexpr size_t MOTECH_SELECT_EXIT_PATH_MAX = 160;
/* The longest exit in seconds, so a menu always goes on. */
constexpr double MOTECH_SELECT_EXIT_SECONDS_MAX = 20.0;

/**
 * One key of the path.
 * @behavior Says where the character is at a time and which way it faces.
 * @invariant yaw is in degrees about the y axis. A path may pass a full turn, so 370 is not 10.
 */
typedef struct MoTechSelectExitKey {
    float seconds;
    MoTechVec3 position;
    float yaw;
} MoTechSelectExitKey;

/**
 * A part of the prop that rolls, such as a wheel.
 * @behavior Names a node of the model of the prop and its radius in metres.
 * @invariant The radius is above 0.
 */
typedef struct MoTechSelectExitRolling {
    char node[MOTECH_SELECT_EXIT_NAME_MAX];
    float radius;
} MoTechSelectExitRolling;

/**
 * The exit of one character.
 * @behavior Holds what the file says. A character without a prop has an empty prop_model.
 * @invariant key_count is at least 2, the first key is at 0 seconds and the times rise strictly.
 * prop_rotation is a quaternion x, y, z, w of unit length.
 */
typedef struct MoTechSelectExit {
    char move[MOTECH_SELECT_EXIT_NAME_MAX];
    bool loop;
    char prop_model[MOTECH_SELECT_EXIT_PATH_MAX];
    MoTechVec3 prop_position;
    float prop_rotation[MOTECH_VEC4_FLOATS];
    MoTechSelectExitRolling rolling[MOTECH_SELECT_EXIT_ROLLING_MAX];
    size_t rolling_count;
    MoTechSelectExitKey keys[MOTECH_SELECT_EXIT_KEYS_MAX];
    size_t key_count;
} MoTechSelectExit;

/**
 * Where an exit is at one time.
 * @behavior Holds the place, the turn and the way gone since the start in metres.
 * @invariant done is true from the time of the last key on.
 */
typedef struct MoTechSelectExitPose {
    MoTechVec3 position;
    float yaw;
    float distance;
    bool done;
} MoTechSelectExitPose;

/**
 * Reads the file of an exit.
 * @behavior Fills the exit from the bytes of a motech.select-exit/1 document.
 * @invariant Returns MOTECH_ERR_FORMAT for a document that breaks a rule of the format,
 * MOTECH_ERR_VERSION for one of another schema, MOTECH_ERR_NOMEM without memory and
 * MOTECH_ERR_INVALID for a null argument. A refused call leaves the exit as it was.
 */
[[nodiscard]] int motech_select_exit_read(const void *bytes, size_t size, MoTechSelectExit *out);

/**
 * Tells how long an exit takes.
 * @behavior Returns the time of its last key.
 * @invariant The result is above 0 and at most MOTECH_SELECT_EXIT_SECONDS_MAX.
 */
float motech_select_exit_seconds(const MoTechSelectExit *exit);

/**
 * Finds the place of an exit at a time.
 * @behavior Returns the pose between the two keys around the time. Before the start it is the first
 * key, and after the end the last one.
 * @invariant The distance never falls as the time rises.
 */
MoTechSelectExitPose motech_select_exit_at(const MoTechSelectExit *exit, float seconds);

/**
 * Turns the way gone into the turn of a rolling part.
 * @behavior Returns the angle in radians, the distance over the radius.
 * @invariant A longer way gives a larger angle.
 */
float motech_select_exit_roll(const MoTechSelectExitRolling *part, float distance);

#endif
