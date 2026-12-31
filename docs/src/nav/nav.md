<!-- motech:generated, do not edit by hand -->
[Prev](../mouse_to_stick/mouse_to_stick.md) | [Up](../../Home.md) | [Next](nav_blockers.md)

# nav

Reads one baked navigation mesh file and answers snap and path queries over its walk and swim polygons, its title areas and its off mesh links. A path waypoint MUST tell a bot how to travel to the next. Units are metres and y is up.

- Module: `nav`
- Header: `include/motech/nav.h`
- Source: `src/nav/nav.c`

## Types

- `MoTechNavArea`: Names walkable floor or a water surface, with the area numbers of the file. A title may give its own ground the numbers MOTECH_NAV_AREA_TITLE to MOTECH_NAV_AREA_LAST.
- `MoTechNavLinkKind`: Names the move a bot makes, with the area numbers of the file. NONE is plain travel.
- `MoTechNavPoly`: Holds the corners and, for the edge from corner i to the next, the polygon behind it.
- `MoTechNavLink`: Holds both ends, the kind and the polygon under each end.
- `MoTechNavMesh`: Holds the decoded polygons and links.
- `MoTechNavAgent`: Holds the radius and the height of the upright cylinder that stands for it.
- `MoTechNavSource`: Holds the navigation file and the collision file it must have been baked for.
- `MoTechNavReach`: Holds the largest move sideways, down to a floor below and up to a floor above.
- `MoTechNavPoint`: Holds a polygon and a position on it.
- `MoTechNavSnap`: Holds the point, the reach and a mask of the areas that may take it.
- `MoTechNavWaypoint`: Holds a position, the area travel starts on there, and the link to the next waypoint.
- `MoTechNavPath`: Holds the buffer, its size and the number of waypoints written.
- `MoTechNavBlockers`: Holds for each polygon whether a path may enter it, such as under a fallen building.
- `MoTechNavAreaCost`: Holds an area number or link kind and its cost. An area that no entry names costs 1.
- `MoTechNavQuery`: Holds both places, the size of the agent, the costs and the closed set. An agent of size 0 fits every mesh, no costs make every area cost 1 and a null set closes nothing.

## Functions

- `motech_nav_load`: Checks the header, the SHA-256 of the collision bytes and the whole tile. Returns MOTECH_ERR_VERSION for another version or header size, MOTECH_ERR_CONTRACT for another collision file, MOTECH_ERR_FORMAT for bytes that are not one sound tile, MOTECH_ERR_NOMEM and MOTECH_ERR_INVALID for a null argument.
- `motech_nav_destroy`: Releases all memory of the mesh.
- `motech_nav_agent`: Returns the radius and height that the file records, or null for a null mesh. A gap too narrow or too low for this agent is not part of the mesh.
- `motech_nav_poly`: Returns the polygon of an index, or null outside 0 to the count.
- `motech_nav_link`: Returns the link of an index, or null outside 0 to the count.
- `motech_nav_snap`: Writes the place nearest sideways, then nearest in height. Returns MOTECH_ERR_NOT_FOUND when no polygon is in reach and MOTECH_ERR_INVALID for a bad argument.
- `motech_nav_find_path`: Writes the waypoints from the first place to the second, both included, pulled tight around corners. Returns MOTECH_ERR_NOT_FOUND when no way exists, MOTECH_ERR_FULL when the buffer is too small, MOTECH_ERR_NOMEM and MOTECH_ERR_INVALID for a bad argument.
- `motech_nav_blockers_create`: Writes a set with every polygon open. Returns MOTECH_ERR_NOMEM and MOTECH_ERR_INVALID for a null argument.
- `motech_nav_blockers_destroy`: Releases all memory of the set.
- `motech_nav_blockers_set`: The next path query with this set sees the change. Returns MOTECH_ERR_INVALID for a null set or an index outside the mesh.
- `motech_nav_blockers_closed`: Returns false for a null set and for an index outside the mesh.
- `motech_nav_blockers_state_part`: Writes a part named nav_blockers that saves, restores and hashes the closed polygons. Returns MOTECH_ERR_INVALID for a null argument.
- `motech_nav_find_path_with`: As motech_nav_find_path, over the costs of the query and never into a closed polygon, though a path may leave a closed polygon it starts in. Returns MOTECH_ERR_CONTRACT when the agent is wider or taller than the mesh was baked for.

---

## Related

- Module: `nav`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [state](../core/state.md)
  - [vfs](../pack/vfs.md)
- Used By:
  - [nav_blockers](nav_blockers.md)
  - [nav_path](nav_path.md)
