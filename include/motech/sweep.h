#ifndef MOTECH_SWEEP_H
#define MOTECH_SWEEP_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "motech/safety.h"
#include "motech/vec3.h"

/**
 * @module The broadphase of a swept body: the box it can touch on its way, the triangles that box
 * leaves out, and a list of the objects on the way that grows with them. The exact test stays with
 * the caller. What is left out here the exact test would refuse too, so a caller gets the same
 * contact, bit for bit, with or without it.
 */

/**
 * An upright body: spheres of one radius whose centers stand from low to high over the swept point.
 * @behavior slack is how far behind its start the exact test still takes a contact. margin is the
 * length that the rounding of the exact test may move a point, in the units of the level.
 * @invariant margin is above 0. A point that is swept alone has radius, low and high 0.
 */
typedef struct MoTechSweepBody {
    float radius, low, high, slack, margin;
} MoTechSweepBody;

/**
 * The box that holds every point of a triangle the sweep can touch.
 * @behavior motech_sweep_box fills it once for a sweep, and it serves any number of triangles.
 * @invariant margin is that of the body.
 */
typedef struct MoTechSweepBox {
    MoTechVec3 low, high;
    float margin;
} MoTechSweepBox;

/* A sphere meets a plane one radius from its center, and a corner up to the root of two radii from
 * there: 1 + sqrt(2), rounded up. */
#define MOTECH_SWEEP_REACH 2.4143f
/* The rounding of a far coordinate grows with it. Some hundred times the step of a float. */
#define MOTECH_SWEEP_ROUNDING 1e-5f
/* The square of the tilt that rounding gives a normal is at most this share, with room of six. */
#define MOTECH_SWEEP_TILT 1e-11f

/**
 * Gives the box of a sweep.
 * @behavior Covers the way from one point to the other, grown by the body, its slack and its
 * margin.
 * @invariant The inputs are not modified. A number that is not finite gives a box that leaves out
 * nothing on that axis.
 */
[[nodiscard]] static inline MoTechSweepBox motech_sweep_box(MoTechVec3 from, MoTechVec3 to,
                                                            MoTechSweepBody body) {
    const float around = body.radius * MOTECH_SWEEP_REACH + body.slack + body.margin;
    /* both ends count, so a way with an end that is no number grows without bound */
    const MoTechVec3 grown = {around + (fabsf(from.x) + fabsf(to.x)) * MOTECH_SWEEP_ROUNDING,
                              around + (fabsf(from.y) + fabsf(to.y)) * MOTECH_SWEEP_ROUNDING,
                              around + (fabsf(from.z) + fabsf(to.z)) * MOTECH_SWEEP_ROUNDING};
    const MoTechVec3 low = {fminf(from.x, to.x), fminf(from.y, to.y) + fminf(body.low, body.high),
                            fminf(from.z, to.z)};
    const MoTechVec3 high = {fmaxf(from.x, to.x), fmaxf(from.y, to.y) + fmaxf(body.low, body.high),
                             fmaxf(from.z, to.z)};
    const MoTechSweepBox box = {motech_vec3_sub(low, grown), motech_vec3_add(high, grown),
                                body.margin};
    return box;
}

/**
 * Tells whether three numbers lie past one end of a range.
 * @behavior Returns true when all are below low or all are above high.
 * @invariant False when one of the numbers is no number.
 */
[[nodiscard]] static inline bool motech_sweep_past(float low, float high, float a, float b,
                                                   float c) {
    const bool below = a < low && b < low && c < low;
    const bool above = a > high && b > high && c > high;
    return below || above;
}

/**
 * Tells whether a sweep misses a triangle for sure.
 * @behavior Returns true for a triangle that lies past one side of the box. The rounded normal of a
 * sliver tilts, and the exact test can then find a contact beside the triangle, so a sliver is
 * never left out.
 * @invariant False for a corner that is not finite or a triangle without an area.
 */
[[nodiscard]] static inline bool motech_sweep_misses(const MoTechSweepBox *box, MoTechVec3 a,
                                                     MoTechVec3 b, MoTechVec3 c) {
    const bool apart = motech_sweep_past(box->low.x, box->high.x, a.x, b.x, c.x) ||
                       motech_sweep_past(box->low.z, box->high.z, a.z, b.z, c.z) ||
                       motech_sweep_past(box->low.y, box->high.y, a.y, b.y, c.y);
    if (!apart) {
        return false;
    }
    const MoTechVec3 first = motech_vec3_sub(b, a);
    const MoTechVec3 second = motech_vec3_sub(c, b);
    const MoTechVec3 cross = motech_vec3_cross(first, second);
    const float one = motech_vec3_dot(first, first);
    const float two = motech_vec3_dot(second, second);
    const float held = motech_vec3_dot(cross, cross) * box->margin * box->margin;
    return held > one * two * (one + two) * MOTECH_SWEEP_TILT;
}

/**
 * One object on the way of a sweep.
 * @behavior at is the part of the way where the sweep meets it.
 * @invariant The list does not own the object.
 */
typedef struct MoTechSweepHit {
    void *object;
    float at;
} MoTechSweepHit;

/* The hits a list holds before it asks for memory. It is no limit. */
constexpr size_t MOTECH_SWEEP_HITS_INLINE = 64;

/**
 * The objects on the way of one sweep, as many as there are.
 * @behavior Holds the first hits in itself, so a common sweep asks for no memory. items is where
 * all of them stand.
 * @invariant motech_sweep_hits_start comes first and motech_sweep_hits_end last. The list points
 * into itself, so it is never copied.
 */
typedef struct MoTechSweepHits {
    MoTechSweepHit *items;
    size_t count;
    size_t capacity;
    MoTechSweepHit first[MOTECH_SWEEP_HITS_INLINE];
} MoTechSweepHits;

/**
 * Starts an empty list.
 * @behavior Points the list at its own room.
 * @invariant No memory is taken.
 */
static inline void motech_sweep_hits_start(MoTechSweepHits *hits) {
    hits->items = hits->first;
    hits->count = 0;
    hits->capacity = MOTECH_SWEEP_HITS_INLINE;
}

/**
 * Adds an object to the list.
 * @behavior Doubles the room when it is full.
 * @invariant Returns false and leaves the list as it was when no memory is left.
 */
[[nodiscard]] static inline bool motech_sweep_hits_add(MoTechSweepHits *hits, void *object,
                                                       float at) {
    if (hits->count == hits->capacity) {
        if (hits->capacity > SIZE_MAX / 2 / sizeof(MoTechSweepHit)) {
            return false;
        }
        const size_t bytes = hits->count * sizeof(MoTechSweepHit);
        MoTechSweepHit *grown = (MoTechSweepHit *)malloc(bytes * 2);
        if (grown == nullptr) {
            return false;
        }
        memcpy(grown, hits->items, bytes);
        if (hits->items != hits->first) {
            free(hits->items);
        }
        hits->items = grown;
        hits->capacity *= 2;
    }
    hits->items[hits->count].object = object;
    hits->items[hits->count].at = at;
    hits->count++;
    return true;
}

/**
 * Ends a list.
 * @behavior Gives its memory back and leaves it empty and ready for the next sweep.
 * @invariant The objects are untouched.
 */
static inline void motech_sweep_hits_end(MoTechSweepHits *hits) {
    if (hits->items != hits->first) {
        free(hits->items);
    }
    motech_sweep_hits_start(hits);
}

#endif
