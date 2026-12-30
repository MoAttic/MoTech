#ifndef MOTECH_PHYSICS_PARTS_H
#define MOTECH_PHYSICS_PARTS_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module What the bodies of the Physics plugin contract are made of and how they meet: shapes,
 * level meshes, compounds of boxes and hulls, joints between any two bodies, and the contacts of a
 * step. They carry no rule of a vehicle, a crane or a door, so the handling stays with the title.
 * `motech/physics.h` has the calls and includes this header.
 */

typedef uint32_t MoTechBodyId;      /* 0 is invalid */
typedef uint32_t MoTechMeshId;      /* 0 is invalid. Names a level mesh or a compound */
typedef uint32_t MoTechBodyJointId; /* 0 is invalid */

#define MOTECH_COMPOUND_MAX_PARTS 64
#define MOTECH_HULL_MAX_POINTS 256
/* The limits of a hinge that turns freely are minus this and this. */
#define MOTECH_HINGE_FREE 3.14159274f
/* The largest max_contacts of a world. */
#define MOTECH_CONTACTS_MAX 1048576

/**
 * The shape of a body.
 * @behavior Names the shapes a body can take.
 * @invariant A plugin returns MOTECH_ERR_UNSUPPORTED for a shape it cannot simulate.
 */
typedef enum MoTechShape {
    MOTECH_SHAPE_SPHERE = 1,
    MOTECH_SHAPE_BOX,
    MOTECH_SHAPE_CAPSULE,
    MOTECH_SHAPE_MESH,
    MOTECH_SHAPE_COMPOUND
} MoTechShape;
/**
 * A level mesh.
 * @behavior Lists the corners, three indices and one surface number for each triangle.
 * @invariant Counter clockwise triangles face outward. The plugin copies the arrays.
 */
typedef struct MoTechLevelMesh {
    const MoTechVec3 *vertices MOTECH_COUNTED_BY(vertex_count);
    const uint32_t *indices;
    const uint16_t *surfaces MOTECH_COUNTED_BY(triangle_count);
    uint32_t vertex_count;
    uint32_t triangle_count;
} MoTechLevelMesh;
/**
 * The shape of one part of a compound.
 * @behavior `BOX` takes half extents. `HULL` is the smallest convex solid around its points.
 * @invariant 0 is not a kind.
 */
typedef enum MoTechPartKind { MOTECH_PART_BOX = 1, MOTECH_PART_HULL } MoTechPartKind;
/**
 * One part of a compound.
 * @behavior Holds the kind, its size or its points, its place in the body and a surface number that
 * a raycast and a contact report.
 * @invariant A BOX has no points. A HULL has 4 to MOTECH_HULL_MAX_POINTS points that enclose a
 * volume and ignores the size.
 */
typedef struct MoTechCompoundPart {
    uint32_t kind; /* MoTechPartKind */
    uint32_t surface;
    MoTechVec3 size;
    MoTechVec3 position;
    MoTechQuat rotation;
    const MoTechVec3 *points MOTECH_COUNTED_BY(point_count);
    uint32_t point_count;
} MoTechCompoundPart;
/**
 * Describes a compound to create.
 * @behavior Lists 1 to MOTECH_COMPOUND_MAX_PARTS parts that move as one rigid body.
 * @invariant Parts may overlap. The mass spreads evenly over the volume of all parts, so the center
 * of mass need not be the position of the body. The plugin copies the arrays.
 */
typedef struct MoTechCompoundDesc {
    const MoTechCompoundPart *parts MOTECH_COUNTED_BY(part_count);
    size_t part_count;
} MoTechCompoundDesc;

/**
 * The kind of a joint between two bodies.
 * @behavior `FIXED` welds them. `HINGE` turns body b around the x axis of the frames, in radians.
 * `SLIDER` moves body b along that axis, in units, and never turns it.
 * @invariant 0 is not a kind.
 */
typedef enum MoTechBodyJointKind {
    MOTECH_BODY_JOINT_FIXED = 1,
    MOTECH_BODY_JOINT_HINGE,
    MOTECH_BODY_JOINT_SLIDER
} MoTechBodyJointKind;
/**
 * Describes a joint between two bodies.
 * @behavior Each frame is a pose as its body sees it. The place of the joint is 0 where both frames
 * agree, and grows as b turns counter clockwise around the axis or moves along it.
 * @invariant The bodies differ, one is FREE at least and none is a bone. The two never touch each
 * other. min is below 0 or 0, max above 0 or 0, and they differ, but for FIXED, where both are 0.
 */
typedef struct MoTechBodyJointDesc {
    uint32_t kind; /* MoTechBodyJointKind */
    MoTechBodyId body_a, body_b;
    MoTechPose frame_a, frame_b;
    float min, max;
    float friction; /* the most force, or torque of a hinge, that slows a joint without a drive */
} MoTechBodyJointDesc;
/**
 * How a joint is driven.
 * @behavior `OFF` leaves it to forces. `PLACE` pulls it to a place like a damped spring. `SPEED`
 * keeps a speed like a motor.
 * @invariant 0 is not a mode. A new joint is OFF.
 */
typedef enum MoTechBodyDriveMode {
    MOTECH_BODY_DRIVE_OFF = 1,
    MOTECH_BODY_DRIVE_PLACE,
    MOTECH_BODY_DRIVE_SPEED
} MoTechBodyDriveMode;
/**
 * Drives a joint until the next call.
 * @behavior Holds the mode, the wanted place or speed and the most force, or torque of a hinge. The
 * hertz and damping_ratio shape the spring of `PLACE`.
 * @invariant OFF ignores every other field and SPEED the spring. The limits of the joint hold
 * against any drive. The drive is part of the saved state.
 */
typedef struct MoTechBodyJointDrive {
    uint32_t mode; /* MoTechBodyDriveMode */
    float target;
    float hertz;
    float damping_ratio;
    float max_force;
} MoTechBodyJointDrive;
/**
 * The state of a joint.
 * @behavior Reports the place and its change per second, in radians or units.
 * @invariant Both are 0 for a FIXED joint. The values are those after the last step.
 */
typedef struct MoTechBodyJointState {
    float place;
    float speed;
} MoTechBodyJointState;

/**
 * Two bodies that touched in a step.
 * @behavior speed is how fast they closed in at the touch, before the step stopped them. impulse is
 * the push along the normal of the whole step, a weight that rests included. The point, the normal
 * and the surfaces are those of the fastest touch.
 * @invariant body_a is below body_b. The normal has unit length and points from a to b. Neither
 * speed nor impulse is negative, and the impulse is 0 when no body is FREE. A surface is 0 for a
 * body that is no MESH or COMPOUND.
 */
typedef struct MoTechContact {
    MoTechBodyId body_a, body_b;
    uint32_t surface_a, surface_b;
    MoTechVec3 point;
    MoTechVec3 normal;
    float speed;
    float impulse;
} MoTechContact;

/**
 * Checks a level mesh.
 * @behavior Checks the arrays, the counts, every index and every corner.
 * @invariant Returns MOTECH_ERR_INVALID on a missing array, fewer than 3 corners, no triangle,
 * an index out of range or a corner that is not finite.
 */
[[nodiscard]] int motech_level_mesh_validate(const MoTechLevelMesh *mesh);
/**
 * Checks a compound.
 * @behavior Checks the counts, the kinds, the sizes, the places and every point.
 * @invariant Returns MOTECH_ERR_INVALID on a value out of range. A plugin refuses a hull without a
 * volume on its own.
 */
[[nodiscard]] int motech_compound_validate(const MoTechCompoundDesc *desc);
/**
 * Checks a joint between two bodies.
 * @behavior Checks the kind, the ids, both frames, the limits and the friction.
 * @invariant Returns MOTECH_ERR_INVALID on a value out of range. Only a plugin knows if the bodies
 * live and move.
 */
[[nodiscard]] int motech_body_joint_validate(const MoTechBodyJointDesc *desc);
/**
 * Checks the drive of a joint and writes it with 0 in every field that its mode ignores.
 * @behavior Checks the mode, the target, the spring and the force. out may be the drive itself.
 * @invariant Returns MOTECH_ERR_INVALID on a value out of range, a null argument, and any mode but
 * OFF for a FIXED joint, and then writes nothing.
 */
[[nodiscard]] int motech_body_joint_drive_read(uint32_t kind, const MoTechBodyJointDrive *drive,
                                               MoTechBodyJointDrive *out);

#endif
