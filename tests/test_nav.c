#include <stdint.h>

#include "motech/nav.h"
#include "motech/pack.h"
#include "check.h"

/* A synthetic mesh: square polygons in a row, joined by edges and by one link of each kind. */
enum { POLYS = 9, LINKS = 5, CORNERS = 4, GROUND_VERTS = POLYS * CORNERS };
enum { ALL_POLYS = POLYS + LINKS, ALL_VERTS = GROUND_VERTS + LINKS * 2, SPARE = 3 };
enum { FILE_TILE = 140, TILE_HEADER = 100, POLY = 32, CON = 36, VERT = 12 };
enum { VERTS_AT = FILE_TILE + TILE_HEADER, POLYS_AT = VERTS_AT + ALL_VERTS * VERT };
/* The unread sections between polygons and links: links, details, detail verts, tris and nodes. */
enum { SKIPPED = SPARE * (12 + 12 + 12 + 4 + 16) };
enum { CONS_AT = POLYS_AT + ALL_POLYS * POLY + SKIPPED, BYTES = CONS_AT + LINKS * CON };

/** A square of the fixture and the squares behind its four edges. */
typedef struct Square {
    float x, y, z;
    int area;
    int behind[CORNERS];
} Square;

/** A link of the fixture, from one end to the other. */
typedef struct Join {
    float from_x, from_y, to_x, to_y;
    int kind;
} Join;

static const Square SQUARES[POLYS] = {
    {0, 0, 0, 1, {-1, 1, -1, -1}},   {4, 0, 0, 1, {-1, -1, 2, 0}},
    {4, 0, 4, 1, {1, 3, -1, -1}},    {8, 0, 4, 2, {-1, -1, -1, 2}},
    {14, 2, 4, 2, {-1, -1, -1, -1}}, {20, 2, 4, 1, {-1, -1, -1, -1}},
    {26, 6, 4, 1, {-1, -1, -1, -1}}, {32, 6, 4, 1, {-1, -1, -1, -1}},
    {38, 3, 4, 1, {-1, -1, -1, -1}},
};
static const Join JOINS[LINKS] = {
    {11, 0, 15, 2, 7}, {17, 2, 21, 2, 5}, {23, 2, 27, 6, 6}, {29, 6, 33, 6, 3}, {35, 6, 39, 3, 4},
};
static const char COLLISION[] = "synthetic collision";
static const uint8_t MAGIC[] = {'M', 'T', 'N', 'V'};
static uint8_t g_file[BYTES];

static void put16(size_t at, uint32_t value) {
    g_file[at] = (uint8_t)value;
    g_file[at + 1] = (uint8_t)(value >> 8);
}

static void put32(size_t at, uint32_t value) {
    put16(at, value & 0xFFFFU);
    put16(at + 2, value >> 16);
}

static void put3(size_t at, float x, float y, float z) {
    const float v[] = {x, y, z};
    for (size_t i = 0; i < 3; i++) {
        uint32_t bits = 0;
        memcpy(&bits, &v[i], sizeof(bits));
        put32(at + i * 4, bits);
    }
}

static void put_poly(int index, size_t first_vert, size_t corners, unsigned area, unsigned type) {
    size_t at = POLYS_AT + (size_t)index * POLY;
    for (size_t i = 0; i < corners; i++) {
        put16(at + 4 + i * 2, (uint32_t)(first_vert + i));
    }
    put16(at + 28, 1U << (area - 1U));
    g_file[at + 30] = (uint8_t)corners;
    g_file[at + 31] = (uint8_t)(area | (type << 6U));
}

static void build_square(int index) {
    const Square *s = &SQUARES[index];
    size_t first = (size_t)index * CORNERS;
    const float dx[CORNERS] = {0, 4, 4, 0};
    const float dz[CORNERS] = {0, 0, 4, 4};
    put_poly(index, first, CORNERS, (unsigned)s->area, 0);
    for (size_t i = 0; i < CORNERS; i++) {
        put3(VERTS_AT + (first + i) * VERT, s->x + dx[i], s->y, s->z + dz[i]);
        put16(POLYS_AT + (size_t)index * POLY + 16 + i * 2, (uint32_t)(s->behind[i] + 1));
    }
}

static void build_join(int index) {
    const Join *j = &JOINS[index];
    size_t first = GROUND_VERTS + (size_t)index * 2;
    size_t con = CONS_AT + (size_t)index * CON;
    put_poly(POLYS + index, first, 2, (unsigned)j->kind, 1);
    put3(VERTS_AT + first * VERT, j->from_x, j->from_y, 6);
    put3(VERTS_AT + (first + 1) * VERT, j->to_x, j->to_y, 6);
    put3(con, j->from_x, j->from_y, 6);
    put3(con + VERT, j->to_x, j->to_y, 6);
    put16(con + 28, (uint32_t)(POLYS + index));
    g_file[con + 30] = j->kind == MOTECH_NAV_LINK_DROP ? 0 : 1;
}

static void build(void) {
    const uint32_t counts[] = {ALL_POLYS, ALL_VERTS, SPARE, SPARE, SPARE,
                               SPARE,     SPARE,     LINKS, POLYS};
    memset(g_file, 0, sizeof(g_file));
    memcpy(g_file, MAGIC, sizeof(MAGIC));
    put32(4, 1);
    put32(8, 136);
    MoTechDigest digest;
    motech_pack_sha256(COLLISION, sizeof(COLLISION), &digest);
    memcpy(g_file + 12, digest.bytes, sizeof(digest.bytes));
    put32(132, 1);
    put32(136, BYTES - FILE_TILE);
    put32(FILE_TILE, 0x444E4156);
    put32(FILE_TILE + 4, 7);
    for (size_t i = 0; i < 9; i++) {
        put32(FILE_TILE + 24 + i * 4, counts[i]);
    }
    for (int i = 0; i < POLYS; i++) {
        build_square(i);
    }
    for (int i = 0; i < LINKS; i++) {
        build_join(i);
    }
}

static int load_bytes(size_t size, MoTechNavMesh **mesh) {
    const MoTechNavSource source = {g_file, size, COLLISION, sizeof(COLLISION)};
    return motech_nav_load(&source, mesh);
}

/* Spoils one byte of a sound file and expects the load to name the fault. */
static void refuses(size_t at, uint8_t value, int status) {
    build();
    g_file[at] = value;
    MoTechNavMesh *mesh = nullptr;
    CHECK_EQ(load_bytes(BYTES, &mesh), status);
    CHECK(mesh == nullptr);
}

static void test_refusals(void) {
    refuses(0, 'X', MOTECH_ERR_FORMAT);
    refuses(4, 2, MOTECH_ERR_VERSION);
    refuses(8, 140, MOTECH_ERR_VERSION);
    refuses(12, 0, MOTECH_ERR_CONTRACT);
    refuses(132, 2, MOTECH_ERR_FORMAT);
    refuses(136, 0, MOTECH_ERR_FORMAT);
    refuses(FILE_TILE, 0, MOTECH_ERR_FORMAT);
    refuses(FILE_TILE + 4, 8, MOTECH_ERR_VERSION);
    refuses(FILE_TILE + 24, ALL_POLYS + 1, MOTECH_ERR_FORMAT);
    refuses(POLYS_AT + 4, ALL_VERTS, MOTECH_ERR_FORMAT);
    refuses(POLYS_AT + 16, POLYS + 1, MOTECH_ERR_FORMAT);
    refuses(POLYS_AT + 28, 2, MOTECH_ERR_FORMAT);
    refuses(VERTS_AT + VERT + 3, 0x7F, MOTECH_ERR_FORMAT);
    refuses(CONS_AT + 4 * CON + 30, 1, MOTECH_ERR_FORMAT);
    refuses(CONS_AT + 30, 0, MOTECH_ERR_FORMAT);
    refuses(CONS_AT + 3, 0x44, MOTECH_ERR_FORMAT);
    MoTechNavMesh *mesh = nullptr;
    build();
    CHECK_EQ(load_bytes(BYTES - 4, &mesh), MOTECH_ERR_FORMAT);
    CHECK_EQ(load_bytes(FILE_TILE - 1, &mesh), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_nav_load(nullptr, &mesh), MOTECH_ERR_INVALID);
}

static MoTechNavPoint place(const MoTechNavMesh *mesh, float x, float y, float z) {
    const MoTechNavSnap query = {{x, y, z}, {0.5F, 1.0F, 0.5F}, MOTECH_NAV_ANY_AREA};
    MoTechNavPoint point = {-1, {0, 0, 0}};
    CHECK_EQ(motech_nav_snap(mesh, &query, &point), MOTECH_OK);
    return point;
}

static void test_queries(const MoTechNavMesh *mesh) {
    CHECK(motech_nav_poly(mesh, POLYS) == nullptr && motech_nav_link(mesh, -1) == nullptr);
    const MoTechNavPoly *water = motech_nav_poly(mesh, 3);
    CHECK(water != nullptr && water->area == MOTECH_NAV_SWIM);
    const MoTechNavLink *link = motech_nav_link(mesh, 0);
    CHECK(link != nullptr && link->end_poly == 4);
    CHECK_EQ(place(mesh, 9, 0.8F, 5).poly, 3);
    CHECK_NEAR(place(mesh, -0.3F, 0, 2).position.x, 0, 1e-6);
    MoTechNavSnap query = {{9, 0, 5}, {0.5F, 1.0F, 0.5F}, MOTECH_NAV_WALK};
    MoTechNavPoint point;
    CHECK_EQ(motech_nav_snap(mesh, &query, &point), MOTECH_ERR_NOT_FOUND);
    query.areas = MOTECH_NAV_SWIM;
    query.point.y = -1;
    CHECK_EQ(motech_nav_snap(mesh, &query, &point), MOTECH_ERR_NOT_FOUND);
    query.reach.up = -1;
    CHECK_EQ(motech_nav_snap(mesh, &query, &point), MOTECH_ERR_INVALID);
}

/** A waypoint the long path must write. */
typedef struct Expect {
    float x, y;
    MoTechNavArea area;
    MoTechNavLinkKind link;
} Expect;

/* From the last dry square over water and every link kind to the far end. */
static const Expect LONG_PATH[] = {
    {6, 0, 1, 0},  {8, 0, 2, 0},  {11, 0, 2, 7}, {15, 2, 2, 0}, {17, 2, 2, 5},
    {21, 2, 1, 0}, {23, 2, 1, 6}, {27, 6, 1, 0}, {29, 6, 1, 3}, {33, 6, 1, 0},
    {35, 6, 1, 4}, {39, 3, 1, 0}, {41, 3, 1, 0},
};
enum { LONG_COUNT = sizeof(LONG_PATH) / sizeof(LONG_PATH[0]) };

static void test_links(const MoTechNavMesh *mesh) {
    MoTechNavWaypoint points[LONG_COUNT];
    MoTechNavPath path = {points, LONG_COUNT, 0};
    MoTechNavPoint from = place(mesh, 6, 0, 6);
    MoTechNavPoint to = place(mesh, 41, 3, 6);
    CHECK_EQ(motech_nav_find_path(mesh, &from, &to, &path), MOTECH_OK);
    CHECK_EQ(path.count, (size_t)LONG_COUNT);
    for (size_t i = 0; i < path.count; i++) {
        const Expect *e = &LONG_PATH[i];
        CHECK_NEAR(points[i].position.x, e->x, 1e-5);
        CHECK_NEAR(points[i].position.y, e->y, 1e-5);
        CHECK(points[i].area == e->area && points[i].link == e->link);
        CHECK((points[i].link_index >= 0) == (e->link != MOTECH_NAV_LINK_NONE));
    }
    CHECK_EQ(motech_nav_find_path(mesh, &to, &from, &path), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(path.count, 0U);
    MoTechNavPoint ledge = place(mesh, 33, 6, 6);
    CHECK_EQ(motech_nav_find_path(mesh, &ledge, &from, &path), MOTECH_OK);
    CHECK_EQ(points[0].link, MOTECH_NAV_LINK_JUMP);
    CHECK_NEAR(points[path.count - 1].position.x, 6, 1e-5);
    path.capacity = 3;
    CHECK_EQ(motech_nav_find_path(mesh, &from, &to, &path), MOTECH_ERR_FULL);
    CHECK_EQ(path.count, 0U);
}

/* The way around the inner corner of the three dry squares turns at that corner, both ways. */
static void test_corner(const MoTechNavMesh *mesh) {
    MoTechNavWaypoint points[4];
    MoTechNavPath path = {points, 4, 0};
    MoTechNavPoint ends[] = {place(mesh, 1, 0, 3), place(mesh, 5, 0, 7)};
    for (size_t i = 0; i < 2; i++) {
        CHECK_EQ(motech_nav_find_path(mesh, &ends[i], &ends[1 - i], &path), MOTECH_OK);
        CHECK_EQ(path.count, 3U);
        CHECK_NEAR(points[1].position.x, 4, 1e-5);
        CHECK_NEAR(points[1].position.z, 4, 1e-5);
    }
    MoTechNavPoint near = place(mesh, 3, 0, 1);
    CHECK_EQ(motech_nav_find_path(mesh, &ends[0], &near, &path), MOTECH_OK);
    CHECK_EQ(path.count, 2U);
    near.poly = POLYS;
    CHECK_EQ(motech_nav_find_path(mesh, &ends[0], &near, &path), MOTECH_ERR_INVALID);
}

/* Writes the agent size of the bake facts into the fixture. */
static void put_agent(float radius, float height) {
    uint32_t bits = 0;
    memcpy(&bits, &radius, sizeof(bits));
    put32(104, bits);
    memcpy(&bits, &height, sizeof(bits));
    put32(108, bits);
}

/* Loads the fixture as it now stands, baked for an agent. */
static MoTechNavMesh *baked(float radius, float height) {
    put_agent(radius, height);
    MoTechNavMesh *mesh = nullptr;
    CHECK_EQ(load_bytes(BYTES, &mesh), MOTECH_OK);
    return mesh;
}

static void test_agent(void) {
    build();
    MoTechNavMesh *mesh = baked(0.5F, 2.0F);
    const MoTechNavAgent *agent = motech_nav_agent(mesh);
    CHECK(agent != nullptr && motech_nav_agent(nullptr) == nullptr);
    CHECK_NEAR(agent->radius, 0.5, 0);
    CHECK_NEAR(agent->height, 2, 0);
    motech_nav_destroy(mesh);
    put_agent(-1.0F, 2.0F);
    mesh = nullptr;
    CHECK_EQ(load_bytes(BYTES, &mesh), MOTECH_ERR_FORMAT);
    CHECK(mesh == nullptr);
}

/* The narrow bake joins squares 1 and 2 through a gap. The wide bake has that gap closed. */
static void test_wide_agent(void) {
    MoTechNavWaypoint points[4];
    MoTechNavPath path = {points, 4, 0};
    build();
    MoTechNavMesh *narrow = baked(0.5F, 2.0F);
    MoTechNavQuery query = {.from = place(narrow, 1, 0, 3),
                            .to = place(narrow, 5, 0, 7),
                            .agent = {0.5F, 2.0F}};
    CHECK_EQ(motech_nav_find_path_with(narrow, &query, &path), MOTECH_OK);
    query.agent.radius = 1.5F;
    CHECK_EQ(motech_nav_find_path_with(narrow, &query, &path), MOTECH_ERR_CONTRACT);
    CHECK_EQ(path.count, 0U);
    query.agent = (MoTechNavAgent){0.5F, 3.0F};
    CHECK_EQ(motech_nav_find_path_with(narrow, &query, &path), MOTECH_ERR_CONTRACT);
    motech_nav_destroy(narrow);
    put16(POLYS_AT + POLY + 16 + 2 * 2, 0);
    put16(POLYS_AT + 2 * POLY + 16, 0);
    MoTechNavMesh *wide = baked(1.5F, 2.0F);
    query.agent = (MoTechNavAgent){1.5F, 2.0F};
    CHECK_EQ(motech_nav_find_path_with(wide, &query, &path), MOTECH_ERR_NOT_FOUND);
    motech_nav_destroy(wide);
}

/* Square 2 made a title area: it loads, snaps by its own bit and takes a cost. */
static void test_title_areas(void) {
    build();
    put16(POLYS_AT + 2 * POLY + 28, 1U << 8U);
    g_file[POLYS_AT + 2 * POLY + 31] = 9;
    MoTechNavMesh *mesh = baked(0.0F, 0.0F);
    MoTechNavSnap snap = {{5, 0, 7}, {0.5F, 1.0F, 0.5F}, 1U << 8U};
    MoTechNavPoint to = {-1, {0, 0, 0}};
    CHECK_EQ(motech_nav_snap(mesh, &snap, &to), MOTECH_OK);
    CHECK_EQ(to.poly, 2);
    snap.areas = MOTECH_NAV_ANY_AREA;
    CHECK_EQ(motech_nav_snap(mesh, &snap, &to), MOTECH_ERR_NOT_FOUND);
    MoTechNavWaypoint points[6];
    MoTechNavPath path = {points, 6, 0};
    MoTechNavAreaCost costs[] = {{9, 4.0F}, {9, 2.0F}};
    MoTechNavQuery query = {.from = place(mesh, 1, 0, 3), .to = to, .costs = costs, .cost_count = 1};
    CHECK_EQ(motech_nav_find_path_with(mesh, &query, &path), MOTECH_OK);
    CHECK(path.count > 0 && points[path.count - 1].area == 9);
    query.cost_count = 2;
    CHECK_EQ(motech_nav_find_path_with(mesh, &query, &path), MOTECH_ERR_INVALID);
    query.cost_count = 1;
    costs[0].cost = 0.0F;
    CHECK_EQ(motech_nav_find_path_with(mesh, &query, &path), MOTECH_ERR_INVALID);
    motech_nav_destroy(mesh);
}

/* A lift link laid from the dry side to the goal: the cost of a link kind picks which way is cheaper. */
static void test_costs(void) {
    build();
    put3(CONS_AT + 2 * CON, 11, 0, 6);
    put3(CONS_AT + 2 * CON + VERT, 21, 2, 6);
    MoTechNavMesh *mesh = baked(0.0F, 0.0F);
    MoTechNavWaypoint points[LONG_COUNT];
    MoTechNavPath path = {points, LONG_COUNT, 0};
    MoTechNavAreaCost costs[] = {{MOTECH_NAV_LINK_LIFT, 10.0F}};
    MoTechNavQuery query = {.from = place(mesh, 6, 0, 6), .to = place(mesh, 21, 2, 6)};
    CHECK_EQ(motech_nav_find_path_with(mesh, &query, &path), MOTECH_OK);
    CHECK(path.count > 2 && points[2].link == MOTECH_NAV_LINK_LIFT);
    query.costs = costs;
    query.cost_count = 1;
    CHECK_EQ(motech_nav_find_path_with(mesh, &query, &path), MOTECH_OK);
    CHECK(path.count > 2 && points[2].link == MOTECH_NAV_LINK_DIVE);
    motech_nav_destroy(mesh);
}

/* A default query writes the waypoints that motech_nav_find_path writes. */
static void test_default_query(const MoTechNavMesh *mesh) {
    MoTechNavWaypoint old_points[LONG_COUNT];
    MoTechNavWaypoint new_points[LONG_COUNT];
    MoTechNavPath old_path = {old_points, LONG_COUNT, 0};
    MoTechNavPath new_path = {new_points, LONG_COUNT, 0};
    const MoTechNavQuery query = {.from = place(mesh, 6, 0, 6), .to = place(mesh, 41, 3, 6)};
    CHECK_EQ(motech_nav_find_path(mesh, &query.from, &query.to, &old_path), MOTECH_OK);
    CHECK_EQ(motech_nav_find_path_with(mesh, &query, &new_path), MOTECH_OK);
    CHECK_EQ(new_path.count, old_path.count);
    for (size_t i = 0; i < old_path.count; i++) {
        CHECK_NEAR(new_points[i].position.x, old_points[i].position.x, 0);
        CHECK_NEAR(new_points[i].position.z, old_points[i].position.z, 0);
        CHECK(old_points[i].area == new_points[i].area && old_points[i].link == new_points[i].link);
        CHECK_EQ(old_points[i].link_index, new_points[i].link_index);
    }
}

/* Closing square 1 cuts the way, and a restore of the state opens it again. */
static void test_blockers(const MoTechNavMesh *mesh) {
    MoTechNavWaypoint points[4];
    MoTechNavPath path = {points, 4, 0};
    MoTechNavBlockers *blockers = nullptr;
    CHECK_EQ(motech_nav_blockers_create(mesh, &blockers), MOTECH_OK);
    MoTechStatePart part;
    CHECK_EQ(motech_nav_blockers_state_part(blockers, &part), MOTECH_OK);
    const MoTechStateSet set = {&part, 1, 0};
    uint8_t saved[128];
    size_t size = 0;
    MoTechStateHash before;
    MoTechStateHash after;
    CHECK_EQ(motech_state_save(&set, saved, sizeof(saved), &size), MOTECH_OK);
    CHECK_EQ(motech_state_hash(&set, &before), MOTECH_OK);
    MoTechNavQuery query = {
        .from = place(mesh, 1, 0, 3), .to = place(mesh, 5, 0, 7), .blockers = blockers};
    CHECK_EQ(motech_nav_find_path_with(mesh, &query, &path), MOTECH_OK);
    CHECK_EQ(motech_nav_blockers_set(blockers, 1, true), MOTECH_OK);
    CHECK(motech_nav_blockers_closed(blockers, 1));
    CHECK_EQ(motech_state_hash(&set, &after), MOTECH_OK);
    CHECK(after.total != before.total);
    CHECK_EQ(motech_nav_find_path_with(mesh, &query, &path), MOTECH_ERR_NOT_FOUND);
    query.from = place(mesh, 5, 0, 1);
    CHECK_EQ(motech_nav_find_path_with(mesh, &query, &path), MOTECH_OK);
    query.from = place(mesh, 1, 0, 3);
    CHECK_EQ(motech_state_restore(&set, saved, size), MOTECH_OK);
    CHECK(!motech_nav_blockers_closed(blockers, 1));
    CHECK_EQ(motech_nav_find_path_with(mesh, &query, &path), MOTECH_OK);
    CHECK_EQ(part.restore(part.self, saved, 1), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_nav_blockers_set(blockers, POLYS, true), MOTECH_ERR_INVALID);
    build();
    MoTechNavMesh *other = baked(0.0F, 0.0F);
    CHECK_EQ(motech_nav_find_path_with(other, &query, &path), MOTECH_ERR_INVALID);
    motech_nav_destroy(other);
    motech_nav_blockers_destroy(blockers);
    motech_nav_blockers_destroy(nullptr);
}

int main(void) {
    test_begin();
    test_refusals();
    build();
    MoTechNavMesh *mesh = nullptr;
    CHECK_EQ(load_bytes(BYTES, &mesh), MOTECH_OK);
    if (mesh) {
        test_queries(mesh);
        test_links(mesh);
        test_corner(mesh);
        test_default_query(mesh);
        test_blockers(mesh);
    }
    motech_nav_destroy(mesh);
    motech_nav_destroy(nullptr);
    test_agent();
    test_wide_agent();
    test_title_areas();
    test_costs();
    return test_finish();
}
