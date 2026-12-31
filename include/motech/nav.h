#ifndef MOTECH_NAV_H
#define MOTECH_NAV_H

#include <stddef.h>

#include "motech/safety.h"
#include "motech/state.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module Reads one baked navigation mesh file and answers snap and path queries over its walk and
 * swim polygons, its title areas and its off mesh links. A path waypoint MUST tell a bot how to
 * travel to the next. Units are metres and y is up.
 */

/** Corners of the largest polygon of a mesh. */
enum { MOTECH_NAV_MAX_VERTS = 6 };

/**
 * What a polygon is made of.
 * @behavior Names walkable floor or a water surface, with the area numbers of the file. A title may
 * give its own ground the numbers MOTECH_NAV_AREA_TITLE to MOTECH_NAV_AREA_LAST.
 * @invariant The bit of area n in an area mask is bit n - 1. A title area is travelled like floor.
 */
typedef enum MoTechNavArea {
    MOTECH_NAV_WALK = 1,
    MOTECH_NAV_SWIM = 2,
} MoTechNavArea;

/** Area mask that accepts both floor and water, and no title area. */
enum { MOTECH_NAV_ANY_AREA = 3 };

/** The first and last area number of a title, and the mask of every ground area. */
enum { MOTECH_NAV_AREA_TITLE = 8, MOTECH_NAV_AREA_LAST = 16, MOTECH_NAV_GROUND_AREAS = 0xFF83 };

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
 * The size of an agent.
 * @behavior Holds the radius and the height of the upright cylinder that stands for it.
 * @invariant No value is negative.
 */
typedef struct MoTechNavAgent {
    float radius, height;
} MoTechNavAgent;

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
 * Reads the agent size the mesh was baked for.
 * @behavior Returns the radius and height that the file records, or null for a null mesh. A gap too
 * narrow or too low for this agent is not part of the mesh.
 * @invariant The pointer lives as long as the mesh. A size of 0 is one the file does not tell.
 */
MOTECH_NULLABLE(const MoTechNavAgent *)
motech_nav_agent(const MoTechNavMesh *mesh MOTECH_BORROWED);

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

/**
 * The closed polygons of one mesh.
 * @behavior Holds for each polygon whether a path may enter it, such as under a fallen building.
 * @invariant The mesh outlives the set. A new set has no closed polygon.
 */
typedef struct MoTechNavBlockers MoTechNavBlockers;

/**
 * Makes the closed polygon set of a mesh.
 * @behavior Writes a set with every polygon open. Returns MOTECH_ERR_NOMEM and MOTECH_ERR_INVALID
 * for a null argument.
 * @invariant On failure *out is null.
 */
[[nodiscard]] int motech_nav_blockers_create(const MoTechNavMesh *mesh, MoTechNavBlockers **out);

/**
 * Frees a set.
 * @behavior Releases all memory of the set.
 * @invariant A null set is ignored.
 */
void motech_nav_blockers_destroy(MoTechNavBlockers *blockers);

/**
 * Closes or opens one polygon.
 * @behavior The next path query with this set sees the change. Returns MOTECH_ERR_INVALID for a
 * null set or an index outside the mesh.
 * @invariant On failure no polygon changes.
 */
[[nodiscard]] int motech_nav_blockers_set(MoTechNavBlockers *blockers, int poly, bool closed);

/**
 * Tells whether a polygon is closed.
 * @behavior Returns false for a null set and for an index outside the mesh.
 * @invariant The set is not changed.
 */
[[nodiscard]] bool motech_nav_blockers_closed(const MoTechNavBlockers *blockers, int poly);

/**
 * Makes the state part of a set.
 * @behavior Writes a part named nav_blockers that saves, restores and hashes the closed polygons.
 * Returns MOTECH_ERR_INVALID for a null argument.
 * @invariant The set outlives the part. A restore of bytes for another polygon count returns
 * MOTECH_ERR_FORMAT and changes nothing.
 */
[[nodiscard]] int motech_nav_blockers_state_part(MoTechNavBlockers *blockers, MoTechStatePart *out);

/**
 * What a metre over one area or one link kind costs a path.
 * @behavior Holds an area number or link kind and its cost. An area that no entry names costs 1.
 * @invariant The area is 1 to MOTECH_NAV_AREA_LAST and the cost is finite and above 0.
 */
typedef struct MoTechNavAreaCost {
    int area;
    float cost;
} MoTechNavAreaCost;

/**
 * A path query with an agent, costs and closed polygons.
 * @behavior Holds both places, the size of the agent, the costs and the closed set. An agent of
 * size 0 fits every mesh, no costs make every area cost 1 and a null set closes nothing.
 * @invariant No area has two costs. The set is one of the queried mesh.
 */
typedef struct MoTechNavQuery {
    MoTechNavPoint from, to;
    MoTechNavAgent agent;
    const MoTechNavAreaCost *costs MOTECH_COUNTED_BY(cost_count);
    size_t cost_count;
    const MoTechNavBlockers *blockers;
} MoTechNavQuery;

/**
 * Plans the cheapest way for an agent.
 * @behavior As motech_nav_find_path, over the costs of the query and never into a closed polygon,
 * though a path may leave a closed polygon it starts in. Returns MOTECH_ERR_CONTRACT when the agent
 * is wider or taller than the mesh was baked for.
 * @invariant On failure the count is 0. A query with no agent, costs or set gives the path of
 * motech_nav_find_path.
 */
[[nodiscard]] int motech_nav_find_path_with(const MoTechNavMesh *mesh, const MoTechNavQuery *query,
                                            MoTechNavPath *path);

#endif
