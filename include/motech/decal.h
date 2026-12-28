#ifndef MOTECH_DECAL_H
#define MOTECH_DECAL_H

#include <stddef.h>
#include <stdint.h>

#include "motech/physics.h"
#include "motech/safety.h"
#include "motech/scene.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module Decals: marks projected onto the triangles of a level mesh, so that they lie on the
 * surfaces and follow their corners, and the ring that fades the oldest mark out. The triangles
 * come in the same float bits on every processor. The ring is state of the game, so a game that
 * rolls back MUST keep it in its tick state.
 */

/**
 * One mark to project.
 * @behavior Names the hit point, the normal of the surface hit, the direction of the top of the
 * picture, the half size of the picture, how far the box reaches to both sides of the hit plane,
 * the least dot of a face normal with the hit normal, the lift off the surface and the color.
 * @invariant normal and up need not have unit length and are not parallel. The half sizes and the
 * depth are above 0. min_facing is from MOTECH_DECAL_LEAST_FACING to below 1, so a value below 0
 * takes faces at a right angle to the hit. offset is not below 0. No field has a default.
 */
typedef struct MoTechDecal {
    MoTechVec3 center;
    MoTechVec3 normal;
    MoTechVec3 up;
    float half_width;
    float half_height;
    float depth;
    float min_facing;
    float offset;
    float color[MOTECH_VEC4_FLOATS]; /* linear rgb and alpha */
} MoTechDecal;

/* The lowest min_facing. A face that looks further away than this cannot be unfolded. */
constexpr float MOTECH_DECAL_LEAST_FACING = -0.5f;

/* The most vertices that one level triangle gives. */
constexpr size_t MOTECH_DECAL_TRIANGLE_VERTICES = 24;

/**
 * Projects a mark onto a level mesh.
 * @behavior Cuts every triangle of the mesh to the box of the mark and writes the pieces as a list
 * of triangles with no index, with u and v from 0 to 1 and the normal of the face. A face that is
 * turned from the hit plane counts as folded out of it around the line where the two meet, so the
 * picture runs over a corner with no stretch. A turned face that rises above the hit plane counts
 * only when it looks at the hit, and one that drops below it only when it looks away, as the side
 * of a step does. Each vertex is lifted off its face by offset.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument, a mark that breaks its invariant or a
 * mesh that motech_level_mesh_validate refuses, and MOTECH_ERR_FULL when the pieces do not fit. A
 * refused call writes nothing. count times MOTECH_DECAL_TRIANGLE_VERTICES vertices always fit.
 */
[[nodiscard]] int motech_decal_project(const MoTechLevelMesh *mesh, const MoTechDecal *decal,
                                       MoTechSceneVertex *vertices, size_t capacity, size_t *count);

/**
 * One place of a ring.
 * @behavior Holds the tick at which the mark started to fade.
 * @invariant The value is read only for a place that fades.
 */
typedef struct MoTechDecalSlot {
    uint64_t fade_start;
} MoTechDecalSlot;

/**
 * The marks of a level, oldest first.
 * @behavior Holds the places, how many marks stay at full strength, how long a fade takes in ticks
 * and where the next mark goes. The game keeps the triangles of a mark under the number of its
 * place.
 * @invariant Filled by motech_decal_ring_init. It is plain data next to the array of places.
 */
typedef struct MoTechDecalRing {
    MoTechDecalSlot *slots MOTECH_COUNTED_BY(capacity);
    uint32_t capacity;
    uint32_t limit;
    uint32_t next;
    uint32_t used;
    uint32_t fading;
    uint32_t fade_ticks;
} MoTechDecalRing;

/**
 * Starts an empty ring.
 * @behavior Takes the places and empties the ring.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument, a limit of 0 or a capacity below the
 * limit. The places above the limit hold the marks that are fading out.
 */
[[nodiscard]] int motech_decal_ring_init(MoTechDecalRing *ring, MoTechDecalSlot *slots,
                                         uint32_t capacity, uint32_t limit, uint32_t fade_ticks);
/**
 * Takes a place for a new mark.
 * @behavior Writes the number of the place. When limit marks stand at full strength, the oldest of
 * them starts to fade at this tick. When every place is taken, the oldest mark goes at once.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument or a ring that was not started.
 */
[[nodiscard]] int motech_decal_ring_push(MoTechDecalRing *ring, uint64_t tick, uint32_t *slot);
/**
 * How strong a mark is drawn.
 * @behavior Returns 1 for a mark that stays, a share that falls to 0 over fade_ticks for a mark
 * that fades and 0 for a place without a mark.
 * @invariant A null ring and a number past the capacity give 0. The ring is not changed.
 */
[[nodiscard]] float motech_decal_ring_alpha(const MoTechDecalRing *ring, uint32_t slot,
                                            uint64_t tick);

#endif
