#include <math.h>
#include <stdlib.h>

#include "motech/nav.h"
#include "internal.h"

/* A triangle seen from above this thin holds no inside, and places this close are one place. */
static const float FLAT = 1e-9F;
static const float INSIDE = -1e-6F;
static const float SAME_SQUARED = 1e-8F;
/* Sideways distances are compared in millimetres, so rounding noise does not pick the floor. */
static const float MILLI = 1000.0F;

/** The two sides of a funnel, each with the sign of its turn. */
enum { RIGHT, LEFT, SIDES };
/** What a portal end does to its side of the funnel. */
typedef enum Turn { KEEP, NARROW, CROSS } Turn;
/** The search state of one polygon. */
typedef enum State { UNSEEN, OPEN, CLOSED } State;

/** One polygon of the search, entered at a position from a parent, over a link or an edge. */
typedef struct Node {
    MoTechVec3 position;
    float cost, rest;
    int parent, via, next;
    State state;
} Node;

/** One search: the mesh, the query, its node states and the cost of a metre of each area. */
typedef struct Search {
    const MoTechNavMesh *mesh;
    const MoTechNavQuery *query;
    Node *nodes;
    float weight[MOTECH_NAV_AREA_LAST + 1];
    float cheapest;
} Search;

/** The edge a path crosses, as seen in the direction of travel. */
typedef struct Portal {
    MoTechVec3 side[SIDES];
} Portal;

/** The funnel being pulled: its tip, its two sides and the portals they came from. */
typedef struct Funnel {
    MoTechVec3 apex, side[SIDES];
    size_t at[SIDES];
} Funnel;

/** The waypoints being written and the stretch of one area that is still open. */
typedef struct Writer {
    MoTechNavPath *path;
    Portal *portals;
    size_t count;
    MoTechVec3 start;
    MoTechNavArea area;
    bool full;
} Writer;

/** Returns the square of the distance seen from above. */
static float flat_squared(MoTechVec3 a, MoTechVec3 b) {
    return (a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z);
}

/** Returns twice the signed area of a triangle seen from above. */
static float area2(MoTechVec3 a, MoTechVec3 b, MoTechVec3 c) {
    return (c.x - a.x) * (b.z - a.z) - (b.x - a.x) * (c.z - a.z);
}

/** Returns the distance between two places. */
static float distance(MoTechVec3 a, MoTechVec3 b) {
    return motech_vec3_length(motech_vec3_sub(a, b));
}

/** Twice the area, seen from above, that an edge spans with the way from a corner to a point. */
static float edge_area(MoTechVec3 from, MoTechVec3 to, MoTechVec3 way) {
    return (from.z - to.z) * way.x + (to.x - from.x) * way.z;
}

/** Writes the height of a triangle under a point and tells whether the point is over it. */
static bool over_triangle(const MoTechVec3 *t, MoTechVec3 p, float *height) {
    float det = edge_area(t[1], t[2], motech_vec3_sub(t[0], t[2]));
    if (fabsf(det) <= FLAT) {
        return false;
    }
    MoTechVec3 way = motech_vec3_sub(p, t[2]);
    float u = edge_area(t[1], t[2], way) / det;
    float v = edge_area(t[2], t[0], way) / det;
    float w = 1.0F - u - v;
    *height = u * t[0].y + v * t[1].y + w * t[2].y;
    return u >= INSIDE && v >= INSIDE && w >= INSIDE;
}

/** Returns the closest place of a polygon seen from above. */
static MoTechVec3 nearest(const MoTechNavPoly *poly, MoTechVec3 p) {
    for (int i = 2; i < poly->vert_count; i++) {
        const MoTechVec3 t[] = {poly->verts[0], poly->verts[i - 1], poly->verts[i]};
        float height = 0.0F;
        if (over_triangle(t, p, &height)) {
            return motech_vec3(p.x, height, p.z);
        }
    }
    MoTechVec3 best = poly->verts[0];
    float best_squared = INFINITY;
    for (int i = 0; i < poly->vert_count; i++) {
        MoTechVec3 a = poly->verts[i];
        MoTechVec3 d = motech_vec3_sub(poly->verts[(i + 1) % poly->vert_count], a);
        float length = d.x * d.x + d.z * d.z;
        float t = length > 0.0F ? ((p.x - a.x) * d.x + (p.z - a.z) * d.z) / length : 0.0F;
        MoTechVec3 edge = motech_vec3_add(a, motech_vec3_scale(d, fminf(fmaxf(t, 0.0F), 1.0F)));
        float squared = flat_squared(p, edge);
        if (squared < best_squared) {
            best = edge;
            best_squared = squared;
        }
    }
    return best;
}

/** Tells whether a snap names an area and a reach without negative values. */
static bool sound_snap(const MoTechNavSnap *query) {
    const MoTechNavReach *reach = &query->reach;
    bool reachable = reach->side >= 0.0F && reach->down >= 0.0F && reach->up >= 0.0F;
    return (query->areas & (unsigned)MOTECH_NAV_GROUND_AREAS) != 0 && reachable;
}

/** Tells whether a place that lies so far to the side and below is within the reach of a snap. */
static bool in_reach(const MoTechNavReach *reach, float side, float drop) {
    return side <= roundf(reach->side * MILLI) && drop <= reach->down && -drop <= reach->up;
}

int motech_nav_snap(const MoTechNavMesh *mesh, const MoTechNavSnap *query, MoTechNavPoint *out) {
    bool unset = !mesh || !query || !out;
    if (unset || !sound_snap(query)) {
        return MOTECH_ERR_INVALID;
    }
    int status = MOTECH_ERR_NOT_FOUND;
    float best_side = INFINITY;
    float best_drop = INFINITY;
    for (int i = 0; i < mesh->poly_count; i++) {
        const MoTechNavPoly *poly = &mesh->polys[i];
        if ((query->areas & (1U << ((unsigned)poly->area - 1U))) == 0) {
            continue;
        }
        MoTechVec3 at = nearest(poly, query->point);
        float side = roundf(sqrtf(flat_squared(query->point, at)) * MILLI);
        float drop = query->point.y - at.y;
        bool lower = side <= best_side && fabsf(drop) < best_drop;
        bool nearer = side < best_side || lower;
        if (nearer && in_reach(&query->reach, side, drop)) {
            best_side = side;
            best_drop = fabsf(drop);
            *out = (MoTechNavPoint){i, at};
            status = MOTECH_OK;
        }
    }
    return status;
}

/** Finds the edge of a polygon that leads to a neighbour, or -1. */
static int edge_to(const MoTechNavPoly *poly, int neighbour) {
    for (int i = 0; i < poly->vert_count; i++) {
        if (poly->neighbours[i] == neighbour) {
            return i;
        }
    }
    return -1;
}

/** Returns the middle of an edge of a polygon. */
static MoTechVec3 edge_middle(const MoTechNavPoly *poly, int edge) {
    MoTechVec3 sum = motech_vec3_add(poly->verts[edge], poly->verts[(edge + 1) % poly->vert_count]);
    return motech_vec3_scale(sum, 1.0F / 2.0F);
}

/** Tells whether an index names a polygon, which loading proves for every index a mesh holds. */
static bool within(const MoTechNavMesh *mesh, int poly) {
    return poly >= 0 && poly < mesh->poly_count;
}

/** Stops the program when the search meets an index that no loaded mesh holds, in every build. */
static void require(bool sound) {
    if (!sound) {
        abort();
    }
}

/** Offers a polygon a cheaper way in, over an edge or a link. A closed polygon takes none. */
static void offer(const Search *s, int to, const Node *step) {
    require(within(s->mesh, to));
    if (motech_nav_blockers_closed(s->query->blockers, to)) {
        return;
    }
    const MoTechNavPoint *goal = &s->query->to;
    Node *n = &s->nodes[to];
    float cost = step->cost;
    MoTechVec3 position = step->position;
    if (to == goal->poly) {
        cost += distance(position, goal->position) * s->weight[s->mesh->polys[to].area];
        position = goal->position;
    }
    bool cheaper_known = n->state == OPEN && n->cost <= cost;
    if (n->state == CLOSED || cheaper_known) {
        return;
    }
    float rest = distance(position, goal->position) * s->cheapest;
    *n = (Node){position, cost, rest, step->parent, step->via, -1, OPEN};
}

/** Offers every polygon one edge or link away from a polygon. */
static void expand(const Search *s, int from) {
    const Node *here = &s->nodes[from];
    const MoTechNavPoly *poly = &s->mesh->polys[from];
    float weight = s->weight[poly->area];
    for (int i = 0; i < poly->vert_count; i++) {
        if (poly->neighbours[i] >= 0) {
            MoTechVec3 mid = edge_middle(poly, i);
            float cost = here->cost + distance(here->position, mid) * weight;
            Node step = {mid, cost, 0.0F, from, -1, -1, OPEN};
            offer(s, poly->neighbours[i], &step);
        }
    }
    for (int i = 0; i < s->mesh->link_count; i++) {
        const MoTechNavLink *link = &s->mesh->links[i];
        bool forward = link->start_poly == from;
        bool barred = link->end_poly != from || link->kind == MOTECH_NAV_LINK_DROP;
        if (!forward && barred) {
            continue;
        }
        MoTechVec3 near = forward ? link->start : link->end;
        MoTechVec3 far = forward ? link->end : link->start;
        float cost = here->cost + distance(here->position, near) * weight +
                     distance(near, far) * s->weight[link->kind];
        Node step = {far, cost, 0.0F, from, i, -1, OPEN};
        offer(s, forward ? link->end_poly : link->start_poly, &step);
    }
}

/** True when there is no best node yet or this one has the lower estimated total. */
static bool preferred(const Node *nodes, int i, int best) {
    return best < 0 || nodes[i].cost + nodes[i].rest < nodes[best].cost + nodes[best].rest;
}

/** Returns the open polygon with the lowest estimated total, or -1. */
static int cheapest_open(const Search *s) {
    int best = -1;
    for (int i = 0; i < s->mesh->poly_count; i++) {
        if (s->nodes[i].state == OPEN && preferred(s->nodes, i, best)) {
            best = i;
        }
    }
    return best;
}

/** Runs A* over the polygons and threads the next fields from the start to the goal. */
static bool search(const Search *s) {
    const MoTechNavPoint *from = &s->query->from;
    const MoTechNavPoint *to = &s->query->to;
    Node *nodes = s->nodes;
    nodes[from->poly] = (Node){from->position, 0.0F, 0.0F, -1, -1, -1, OPEN};
    for (int best = from->poly; best >= 0 && best != to->poly; best = cheapest_open(s)) {
        nodes[best].state = CLOSED;
        expand(s, best);
    }
    require(within(s->mesh, to->poly));
    if (nodes[to->poly].state == UNSEEN) {
        return false;
    }
    for (int i = to->poly; i != from->poly; i = nodes[i].parent) {
        require(within(s->mesh, i) && within(s->mesh, nodes[i].parent));
        nodes[nodes[i].parent].next = i;
    }
    return true;
}

/** Appends a waypoint, or renews the last one when it stands at the same place without a link. */
static void emit(Writer *w, MoTechVec3 position, MoTechNavLinkKind link, int index) {
    MoTechNavPath *path = w->path;
    require(path->points != nullptr);
    MoTechNavWaypoint *last = path->count > 0 ? &path->points[path->count - 1] : nullptr;
    if (!last || last->link != MOTECH_NAV_LINK_NONE ||
        flat_squared(last->position, position) > SAME_SQUARED) {
        if (path->count == path->capacity) {
            w->full = true;
            return;
        }
        last = &path->points[path->count++];
    }
    *last = (MoTechNavWaypoint){position, w->area, link, index};
}

/** Judges one portal end against its side of the funnel. */
static Turn turn(const Funnel *f, int side, MoTechVec3 end) {
    float sign = side == RIGHT ? 1.0F : -1.0F;
    if (sign * area2(f->apex, f->side[side], end) > 0.0F) {
        return KEEP;
    }
    bool narrows = flat_squared(f->apex, f->side[side]) <= SAME_SQUARED ||
                   sign * area2(f->apex, f->side[SIDES - 1 - side], end) > 0.0F;
    return narrows ? NARROW : CROSS;
}

/** Pulls the path tight through the open portals and writes the corners it turns at. */
static void pull(Writer *w, MoTechVec3 end) {
    Funnel f = {w->start, {w->start, w->start}, {0, 0}};
    w->portals[w->count] = (Portal){{end, end}};
    for (size_t i = 0; i <= w->count && !w->full; i++) {
        for (int side = RIGHT; side < SIDES; side++) {
            Turn move = turn(&f, side, w->portals[i].side[side]);
            if (move == NARROW) {
                f.side[side] = w->portals[i].side[side];
                f.at[side] = i;
            } else if (move == CROSS) {
                int other = SIDES - 1 - side;
                f.apex = f.side[other];
                i = f.at[other];
                f.side[side] = f.apex;
                f.at[side] = i;
                emit(w, f.apex, MOTECH_NAV_LINK_NONE, -1);
                break;
            }
        }
    }
}

/** Starts a new stretch of one area at a place. */
static void begin(Writer *w, MoTechVec3 start, MoTechNavArea area) {
    w->start = start;
    w->area = area;
    w->count = 0;
    emit(w, start, MOTECH_NAV_LINK_NONE, -1);
}

/** Crosses the edge into the next polygon, which ends the stretch when the area changes. */
static void cross_edge(Writer *w, const MoTechNavMesh *mesh, int from, int to) {
    const MoTechNavPoly *poly = &mesh->polys[from];
    int edge = edge_to(poly, to);
    require(edge >= 0);
    MoTechVec3 mid = edge_middle(poly, edge);
    if (mesh->polys[to].area != w->area) {
        pull(w, mid);
        begin(w, mid, mesh->polys[to].area);
        return;
    }
    MoTechVec3 centre = {0};
    for (int i = 0; i < poly->vert_count; i++) {
        centre = motech_vec3_add(centre, poly->verts[i]);
    }
    centre = motech_vec3_scale(centre, 1.0F / (float)poly->vert_count);
    MoTechVec3 a = poly->verts[edge];
    MoTechVec3 b = poly->verts[(edge + 1) % poly->vert_count];
    bool a_left = area2(centre, mid, a) < 0.0F;
    Portal portal = {{a, b}};
    if (a_left) {
        portal = (Portal){{b, a}};
    }
    w->portals[w->count++] = portal;
}

/** Takes an off mesh link from the near end to the far one. */
static void take_link(Writer *w, const MoTechNavMesh *mesh, int from, const Node *to, int poly) {
    const MoTechNavLink *link = &mesh->links[to->via];
    bool forward = link->start_poly == from && link->end_poly == poly;
    MoTechVec3 near = forward ? link->start : link->end;
    pull(w, near);
    emit(w, near, link->kind, to->via);
    begin(w, forward ? link->end : link->start, mesh->polys[poly].area);
}

/** Writes the waypoints along the threaded polygons. */
static void write_path(Writer *w, const MoTechNavMesh *mesh, const Node *nodes,
                       const MoTechNavPoint *from, const MoTechNavPoint *to) {
    begin(w, from->position, mesh->polys[from->poly].area);
    for (int p = from->poly; p != to->poly && !w->full; p = nodes[p].next) {
        int q = nodes[p].next;
        require(within(mesh, q));
        if (nodes[q].via >= 0) {
            take_link(w, mesh, p, &nodes[q], q);
        } else {
            cross_edge(w, mesh, p, q);
        }
    }
    pull(w, to->position);
    emit(w, to->position, MOTECH_NAV_LINK_NONE, -1);
}

/** Tells whether a query names places, a size and a closed set that belong to the mesh. */
static bool sound_query(const MoTechNavMesh *mesh, const MoTechNavQuery *query) {
    const MoTechNavAgent *agent = &query->agent;
    bool sized = agent->radius >= 0.0F && agent->height >= 0.0F;
    bool own = !query->blockers || motech_nav_blockers_of(query->blockers) == mesh;
    bool listed = query->cost_count == 0 || query->costs;
    bool placed = within(mesh, query->from.poly) && within(mesh, query->to.poly);
    bool described = sized && listed;
    return described && own && placed;
}

/** Takes one cost of a query, refusing a bad number, a bad price and a second entry of an area. */
static bool price(Search *s, const MoTechNavAreaCost *entry, uint32_t *named) {
    if (entry->area < 1 || entry->area > MOTECH_NAV_AREA_LAST) {
        return false;
    }
    uint32_t bit = 1U << (unsigned)entry->area;
    if (!isfinite(entry->cost) || entry->cost <= 0.0F || (*named & bit) != 0) {
        return false;
    }
    *named |= bit;
    s->weight[entry->area] = entry->cost;
    s->cheapest = fminf(s->cheapest, entry->cost);
    return true;
}

/** Fills the cost of every area, 1 where the query names none. */
static bool weigh(Search *s) {
    uint32_t named = 0;
    for (size_t i = 0; i <= MOTECH_NAV_AREA_LAST; i++) {
        s->weight[i] = 1.0F;
    }
    s->cheapest = 1.0F;
    for (size_t i = 0; i < s->query->cost_count; i++) {
        if (!price(s, &s->query->costs[i], &named)) {
            return false;
        }
    }
    return true;
}

/** Tells whether the mesh was baked for an agent at least this wide and this tall. */
static bool fits(const MoTechNavMesh *mesh, const MoTechNavAgent *agent) {
    return agent->radius <= mesh->agent.radius && agent->height <= mesh->agent.height;
}

/** Searches a sound query and writes its waypoints. */
static int plan(Search *s, MoTechNavPath *path) {
    size_t count = (size_t)s->mesh->poly_count;
    s->nodes = calloc(count, sizeof(*s->nodes));
    Portal *portals = calloc(count + 1, sizeof(*portals));
    int status = s->nodes && portals ? MOTECH_OK : MOTECH_ERR_NOMEM;
    if (status == MOTECH_OK && !search(s)) {
        status = MOTECH_ERR_NOT_FOUND;
    }
    if (status == MOTECH_OK) {
        Writer w = {path, portals, 0, s->query->from.position, MOTECH_NAV_WALK, false};
        write_path(&w, s->mesh, s->nodes, &s->query->from, &s->query->to);
        if (w.full) {
            path->count = 0;
            status = MOTECH_ERR_FULL;
        }
    }
    free(s->nodes);
    free(portals);
    return status;
}

int motech_nav_find_path_with(const MoTechNavMesh *mesh, const MoTechNavQuery *query,
                              MoTechNavPath *path) {
    if (!path) {
        return MOTECH_ERR_INVALID;
    }
    path->count = 0;
    bool unset = !path->points || !mesh || !query;
    if (unset || !sound_query(mesh, query)) {
        return MOTECH_ERR_INVALID;
    }
    Search s = {.mesh = mesh, .query = query};
    if (!weigh(&s)) {
        return MOTECH_ERR_INVALID;
    }
    return fits(mesh, &query->agent) ? plan(&s, path) : MOTECH_ERR_CONTRACT;
}

int motech_nav_find_path(const MoTechNavMesh *mesh, const MoTechNavPoint *from,
                         const MoTechNavPoint *to, MoTechNavPath *path) {
    if (!from || !to) {
        if (path) {
            path->count = 0;
        }
        return MOTECH_ERR_INVALID;
    }
    const MoTechNavQuery query = {.from = *from, .to = *to};
    return motech_nav_find_path_with(mesh, &query, path);
}
