#ifndef MOTECH_NAV_INTERNAL_H
#define MOTECH_NAV_INTERNAL_H

#include "motech/nav.h"

/** The decoded tile: ground polygons and the off mesh links between them. */
struct MoTechNavMesh {
    MoTechNavPoly *polys;
    MoTechNavLink *links;
    int poly_count;
    int link_count;
    MoTechNavAgent agent;
};

/** Returns the mesh a closed polygon set was made for. */
const MoTechNavMesh *motech_nav_blockers_of(const MoTechNavBlockers *blockers);

#endif
