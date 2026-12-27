<!-- motech:generated, do not edit by hand -->
[Prev](../mouse_to_stick/mouse_to_stick.md) | [Up](../../Home.md) | [Next](nav_path.md)

# nav

Reads one baked navigation mesh file and answers snap and path queries over its walk and swim polygons and its off mesh links. A path waypoint MUST tell a bot how to travel to the next. Units are metres and y is up.

- Module: `nav`
- Header: `include/motech/nav.h`
- Source: `src/nav/nav.c`

## Types

- `MoTechNavArea`: Names walkable floor or a water surface, with the area numbers of the file.
- `MoTechNavLinkKind`: Names the move a bot makes, with the area numbers of the file. NONE is plain travel.
- `MoTechNavPoly`: Holds the corners and, for the edge from corner i to the next, the polygon behind it.
- `MoTechNavLink`: Holds both ends, the kind and the polygon under each end.
- `MoTechNavMesh`: Holds the decoded polygons and links.
- `MoTechNavSource`: Holds the navigation file and the collision file it must have been baked for.
- `MoTechNavReach`: Holds the largest move sideways, down to a floor below and up to a floor above.
- `MoTechNavPoint`: Holds a polygon and a position on it.
- `MoTechNavSnap`: Holds the point, the reach and a mask of the areas that may take it.
- `MoTechNavWaypoint`: Holds a position, the area travel starts on there, and the link to the next waypoint.
- `MoTechNavPath`: Holds the buffer, its size and the number of waypoints written.

## Functions

- `motech_nav_load`: Checks the header, the SHA-256 of the collision bytes and the whole tile. Returns MOTECH_ERR_VERSION for another version or header size, MOTECH_ERR_CONTRACT for another collision file, MOTECH_ERR_FORMAT for bytes that are not one sound tile, MOTECH_ERR_NOMEM and MOTECH_ERR_INVALID for a null argument.
- `motech_nav_destroy`: Releases all memory of the mesh.
- `motech_nav_poly`: Returns the polygon of an index, or null outside 0 to the count.
- `motech_nav_link`: Returns the link of an index, or null outside 0 to the count.
- `motech_nav_snap`: Writes the place nearest sideways, then nearest in height. Returns MOTECH_ERR_NOT_FOUND when no polygon is in reach and MOTECH_ERR_INVALID for a bad argument.
- `motech_nav_find_path`: Writes the waypoints from the first place to the second, both included, pulled tight around corners. Returns MOTECH_ERR_NOT_FOUND when no way exists, MOTECH_ERR_FULL when the buffer is too small, MOTECH_ERR_NOMEM and MOTECH_ERR_INVALID for a bad argument.

---

## Related

- Module: `nav`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [vfs](../pack/vfs.md)
- Used By:
  - [nav_path](nav_path.md)
