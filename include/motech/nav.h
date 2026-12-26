#ifndef MOTECH_NAV_H
#define MOTECH_NAV_H

#include <stddef.h>

#include "motech/safety.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module Reads one baked navigation mesh file and answers snap and path queries over its walk and
 * swim polygons and its off mesh links. A path waypoint MUST tell a bot how to travel to the next.
 * Units are metres and y is up.
 */

/** Corners of the largest polygon of a mesh. */
enum { MOTECH_NAV_MAX_VERTS = 6 };

/**
 * What a polygon is made of.
 * @behavior Names walkable floor or a water surface, with the area numbers of the file.
 * @invariant The bit of area n in an area mask is bit n - 1.
 */
typedef enum MoTechNavArea {
    MOTECH_NAV_WALK = 1,
    MOTECH_NAV_SWIM = 2,
} MoTechNavArea;

/** Area mask that accepts both floor and water. */
enum { MOTECH_NAV_ANY_AREA = 3 };

/**
 * How two places that share no edge are joined.
 * @behavior Names the move a bot makes, with the area numbers of the file. NONE is plain travel.
 * @invariant A drop goes one way, from its first end. Every other link goes both ways.
 */
typedef enum MoTechNavLinkKind {
    MOTECH_NAV_LINK_NONE = 0,
    MOTECH_NAV_LINK_JUMP = 3,
    MOTECH_NAV_LINK_DROP = 4,
    MOTECH_NAV_LINK_SHORE = 5,
    MOTECH_NAV_LINK_LIFT = 6,
    MOTECH_NAV_LINK_DIVE = 7,
} MoTechNavLinkKind;

/**
 * One convex polygon.
 * @behavior Holds the corners and, for the edge from corner i to the next, the polygon behind it.
 * @invariant A neighbour of -1 is a closed edge.
 */
typedef struct MoTechNavPoly {
    MoTechNavArea area;
    int vert_count;
    MoTechVec3 verts[MOTECH_NAV_MAX_VERTS];
    int neighbours[MOTECH_NAV_MAX_VERTS];
} MoTechNavPoly;

/**
 * One off mesh link.
 * @behavior Holds both ends, the kind and the polygon under each end.
 * @invariant Both polygons are valid indices of the mesh.
 */
typedef struct MoTechNavLink {
    MoTechVec3 start, end;
    MoTechNavLinkKind kind;
    int start_poly, end_poly;
} MoTechNavLink;

/**
 * A loaded mesh.
 * @behavior Holds the decoded polygons and links.
 * @invariant No query changes it.
 */
typedef struct MoTechNavMesh MoTechNavMesh;

/**
 * The bytes a mesh is loaded from.
 * @behavior Holds the navigation file and the collision file it must have been baked for.
 * @invariant Loading only reads both buffers and keeps no pointer into them.
 */
typedef struct MoTechNavSource {
    const void *nav MOTECH_SIZED_BY(nav_size);
    size_t nav_size;
    const void *collision MOTECH_SIZED_BY(collision_size);
    size_t collision_size;
} MoTechNavSource;

/**
 * Loads a mesh.
 * @behavior Checks the header, the SHA-256 of the collision bytes and the whole tile. Returns
 * MOTECH_ERR_VERSION for another version or header size, MOTECH_ERR_CONTRACT for another collision
 * file, MOTECH_ERR_FORMAT for bytes that are not one sound tile, MOTECH_ERR_NOMEM and
 * MOTECH_ERR_INVALID for a null argument.
 * @invariant On failure *out is null and nothing is kept.
 */
[[nodiscard]] int motech_nav_load(const MoTechNavSource *source, MoTechNavMesh **out);

/**
 * Frees a mesh.
 * @behavior Releases all memory of the mesh.
 * @invariant A null mesh is ignored.
 */
void motech_nav_destroy(MoTechNavMesh *mesh);

/**
 * Reads one polygon.
 * @behavior Returns the polygon of an index, or null outside 0 to the count.
 * @invariant The pointer lives as long as the mesh.
 */
MOTECH_NULLABLE(const MoTechNavPoly *)
motech_nav_poly(const MoTechNavMesh *mesh MOTECH_BORROWED, int index);

/**
 * Reads one off mesh link.
 * @behavior Returns the link of an index, or null outside 0 to the count.
 * @invariant The pointer lives as long as the mesh.
 */
MOTECH_NULLABLE(const MoTechNavLink *)
motech_nav_link(const MoTechNavMesh *mesh MOTECH_BORROWED, int index);

/**
 * How far a snap may move a point.
 * @behavior Holds the largest move sideways, down to a floor below and up to a floor above.
 * @invariant No value is negative.
 */
typedef struct MoTechNavReach {
    float side, down, up;
} MoTechNavReach;

/**
 * A place on the mesh.
 * @behavior Holds a polygon and a position on it.
 * @invariant A snapped place lies inside or on the edge of its polygon, seen from above.
 */
typedef struct MoTechNavPoint {
    int poly;
    MoTechVec3 position;
} MoTechNavPoint;

/**
 * What a snap looks for.
 * @behavior Holds the point, the reach and a mask of the areas that may take it.
 * @invariant The mask holds at least one area.
 */
typedef struct MoTechNavSnap {
    MoTechVec3 point;
    MoTechNavReach reach;
    unsigned areas;
} MoTechNavSnap;

/**
 * Finds the floor or water under a point.
 * @behavior Writes the place nearest sideways, then nearest in height. Returns MOTECH_ERR_NOT_FOUND
 * when no polygon is in reach and MOTECH_ERR_INVALID for a bad argument.
 * @invariant On failure *out is not changed.
 */
[[nodiscard]] int motech_nav_snap(const MoTechNavMesh *mesh, const MoTechNavSnap *query,
                                  MoTechNavPoint *out);

/**
 * One step of a path.
 * @behavior Holds a position, the area travel starts on there, and the link to the next waypoint.
 * @invariant With a link the next waypoint is its far end and link_index names it. Without one the
 * link index is -1 and the bot walks or swims straight on, as the area says.
 */
typedef struct MoTechNavWaypoint {
    MoTechVec3 position;
    MoTechNavArea area;
    MoTechNavLinkKind link;
    int link_index;
} MoTechNavWaypoint;

/**
 * The waypoint buffer of a caller.
 * @behavior Holds the buffer, its size and the number of waypoints written.
 * @invariant The count never passes the capacity.
 */
typedef struct MoTechNavPath {
    MoTechNavWaypoint *points MOTECH_COUNTED_BY(capacity);
    size_t capacity;
    size_t count;
} MoTechNavPath;

/**
 * Plans a way between two places.
 * @behavior Writes the waypoints from the first place to the second, both included, pulled tight
 * around corners. Returns MOTECH_ERR_NOT_FOUND when no way exists, MOTECH_ERR_FULL when the buffer
 * is too small, MOTECH_ERR_NOMEM and MOTECH_ERR_INVALID for a bad argument.
 * @invariant On failure the count is 0. The same mesh and places give the same path.
 */
[[nodiscard]] int motech_nav_find_path(const MoTechNavMesh *mesh, const MoTechNavPoint *from,
                                       const MoTechNavPoint *to, MoTechNavPath *path);

#endif
