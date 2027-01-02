#include "check.h"
#include "motech/tri_tree.h"
#include "weird.h"

/*
 * A walk over the box tree gives the triangles in the order of the mesh, leaves out none that
 * reaches into the view, and looks at few boxes of a large mesh. The tree in this test is built
 * with calloc and realloc renamed, so one chosen allocation can fail.
 */

enum { SIDE = 64, TILES = SIDE * SIDE * 2, MOST = 300, MESHES = 100, VIEWS = 8 };

void *test_tri_calloc(size_t count, size_t size);
void *test_tri_realloc(void *block, size_t size);

static int g_fail_at; /* the allocation that fails, counted from 1, and 0 for none */

static bool fails_now(void) {
    if (g_fail_at == 0) {
        return false;
    }
    g_fail_at--;
    return g_fail_at == 0;
}

void *test_tri_calloc(size_t count, size_t size) {
    return fails_now() ? nullptr : calloc(count, size);
}

void *test_tri_realloc(void *block, size_t size) {
    return fails_now() ? nullptr : realloc(block, size);
}

static uint32_t g_roll = 2463534242u;

static float roll(float low, float high) {
    g_roll ^= g_roll << 13;
    g_roll ^= g_roll >> 17;
    g_roll ^= g_roll << 5;
    return low + (high - low) * ((float)(g_roll >> 8) / 16777216.0f);
}

static MoTechVec3 near_to(MoTechVec3 at, float spread) {
    return motech_vec3(at.x + roll(-spread, spread), at.y + roll(-spread, spread),
                       at.z + roll(-spread, spread));
}

static MoTechVec3 into_view(const MoTechTriPlace *p, MoTechVec3 v) {
    return motech_vec3(p->x.x * v.x + p->y.x * v.y + p->z.x * v.z + p->at.x,
                       p->x.y * v.x + p->y.y * v.y + p->z.y * v.z + p->at.y,
                       p->x.z * v.x + p->y.z * v.y + p->z.z * v.z + p->at.z);
}

static bool past(float low, float high, float a, float b, float c) {
    return (a < low && b < low && c < low) || (a > high && b > high && c > high);
}

/* Whether a triangle has its corners past no common side of the view. */
static bool reaches(const MoTechVec3 *t, const MoTechTriPlace *place, MoTechVec3 low,
                    MoTechVec3 high) {
    const MoTechVec3 a = into_view(place, t[0]);
    const MoTechVec3 b = into_view(place, t[1]);
    const MoTechVec3 c = into_view(place, t[2]);
    return !past(low.x, high.x, a.x, b.x, c.x) && !past(low.y, high.y, a.y, b.y, c.y) &&
           !past(low.z, high.z, a.z, b.z, c.z);
}

static MoTechTriPlace random_place(void) {
    const float turn = roll(-3.2f, 3.2f);
    const float tilt = roll(-1.6f, 1.6f);
    const float scale = roll(0.1f, 4.0f);
    const float far = roll(0.0f, 1.0f) < 0.5f ? 50.0f : 30000.0f;
    const float c = cosf(turn), s = sinf(turn), ct = cosf(tilt), st = sinf(tilt);
    return (MoTechTriPlace){.x = {c * scale, 0, -s * scale},
                            .y = {s * st * scale, ct * scale, c * st * scale},
                            .z = {s * ct * scale, -st * scale, c * ct * scale},
                            .at = near_to(motech_vec3(0, 0, 0), far)};
}

/* Notes each triangle that the view does not miss. */
static void walk(const MoTechTriTree *tree, const MoTechTriView *view, bool *seen) {
    MoTechTriRun run = {0};
    uint32_t next = 0;
    while (motech_tri_tree_next(tree, view, &run)) {
        CHECK(run.first >= next && run.end > run.first);
        next = run.end;
        for (uint32_t i = run.first; i < run.end; i++) {
            seen[i] = true;
        }
    }
    CHECK(!motech_tri_tree_next(tree, view, &run));
}

/* A random mesh. The same indices stand in both sizes. */
typedef struct Crowd {
    MoTechVec3 corners[MOST * 3];
    uint16_t narrow[MOST * 3];
    uint32_t wide[MOST * 3];
    uint32_t count;
} Crowd;

static void fill_crowd(Crowd *crowd, bool broken) {
    const float count = roll(1.0f, (float)MOST);
    crowd->count = (uint32_t)count;
    for (uint32_t i = 0; i < crowd->count * 3; i++) {
        crowd->corners[i] = i % 3 == 0 ? near_to(motech_vec3(0, 0, 0), 500.0f)
                                       : near_to(crowd->corners[i - i % 3], 60.0f);
        crowd->narrow[i] = (uint16_t)i;
        crowd->wide[i] = i;
    }
    if (broken) {
        crowd->corners[crowd->count].y = NAN;
    }
}

static MoTechTriMesh crowd_mesh(const Crowd *crowd, bool wide) {
    return (MoTechTriMesh){.positions = crowd->corners,
                           .stride = sizeof crowd->corners[0],
                           .indices = wide ? (const void *)crowd->wide : crowd->narrow,
                           .vertices = crowd->count * 3,
                           .index_bytes = wide ? 4 : 2,
                           .triangles = crowd->count};
}

/* Looks at a mesh around one of its corners. Returns how many triangles the walk left out. */
static uint32_t check_view(const Crowd *crowd, const MoTechTriTree *tree, bool touching) {
    const MoTechTriPlace place = random_place();
    const float corner = roll(0.0f, (float)(crowd->count * 3) - 1.0f);
    MoTechVec3 at = into_view(&place, crowd->corners[(uint32_t)corner]);
    if (!isfinite(at.x + at.y + at.z)) {
        at = motech_vec3(0, 0, 0);
    }
    /* a view without a width touches a corner */
    const float half = touching ? 0.0f : roll(0.0f, 200.0f);
    const MoTechVec3 low = motech_vec3(at.x - half, at.y - half, at.z - half);
    const MoTechVec3 high = motech_vec3(at.x + half, at.y + half, at.z + half);
    const MoTechVec3 reach = motech_tri_tree_reach(motech_vec3(0, 0, 0), tree);
    const MoTechTriView view = motech_tri_view(&place, low, high, reach);
    bool seen[MOST] = {0};
    uint32_t dropped = 0;
    uint32_t lost = 0;
    walk(tree, &view, seen);
    for (uint32_t i = 0; i < crowd->count; i++) {
        dropped += !seen[i];
        lost += !seen[i] && reaches(&crowd->corners[(size_t)i * 3], &place, low, high);
    }
    CHECK_EQ(lost, 0u);
    return dropped;
}

static void check_random(void) {
    static Crowd crowd;
    uint32_t all = 0;
    uint32_t dropped = 0;
    for (int i = 0; i < MESHES; i++) {
        fill_crowd(&crowd, i % 10 == 0);
        const MoTechTriMesh mesh = crowd_mesh(&crowd, i % 2 == 0);
        MoTechTriTree tree;
        CHECK_EQ(motech_tri_tree_build(&tree, &mesh), MOTECH_OK);
        for (int view = 0; view < VIEWS; view++) {
            dropped += check_view(&crowd, &tree, view % 2 != 0);
            all += crowd.count;
        }
        motech_tri_tree_free(&tree);
    }
    CHECK(dropped > all / 2);
}

/* The boxes that a walk looks at, with the steps of motech_tri_tree_next. */
static uint32_t boxes_looked_at(const MoTechTriTree *tree, const MoTechTriView *view) {
    uint32_t looked = 0;
    for (uint32_t i = 0; i < tree->count; looked++) {
        const MoTechTriNode *node = &tree->nodes[i];
        CHECK(node->past > i && node->past <= tree->count);
        i = motech_tri_view_misses(view, node) ? node->past : i + 1;
    }
    return looked;
}

static void check_floor(void) {
    static MoTechVec3 corners[(SIDE + 1) * (SIDE + 1)];
    static uint16_t indices[TILES * 3];
    static bool seen[TILES];
    size_t count = 0;
    for (uint32_t i = 0; i < (SIDE + 1) * (SIDE + 1); i++) {
        const uint32_t column = i % (SIDE + 1);
        const uint32_t row = i / (SIDE + 1);
        corners[i] = motech_vec3((float)column, 0, (float)row);
    }
    for (uint32_t i = 0; i < SIDE * SIDE; i++) {
        const uint32_t a = i + i / SIDE;
        const uint32_t both[6] = {a, a + SIDE + 1, a + 1, a + 1, a + SIDE + 1, a + SIDE + 2};
        for (size_t c = 0; c < 6; c++) {
            indices[count++] = (uint16_t)both[c];
        }
    }
    const MoTechTriMesh floor = {.positions = corners,
                                 .stride = sizeof corners[0],
                                 .indices = indices,
                                 .vertices = (SIDE + 1) * (SIDE + 1),
                                 .index_bytes = sizeof indices[0],
                                 .triangles = TILES};
    const MoTechTriPlace same = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}};
    MoTechTriTree tree;
    CHECK_EQ(motech_tri_tree_build(&tree, &floor), MOTECH_OK);
    const MoTechVec3 reach = motech_tri_tree_reach(motech_vec3(0, 7, 0), &tree);
    CHECK(reach.x >= (float)SIDE && reach.x < (float)SIDE + 1.0f);
    CHECK(reach.y == 7.0f);
    const MoTechTriView view =
        motech_tri_view(&same, motech_vec3(20.2f, -1, 20.2f), motech_vec3(20.8f, 1, 20.8f), reach);
    CHECK(boxes_looked_at(&tree, &view) < TILES / 40);
    walk(&tree, &view, seen);
    constexpr uint32_t TILE = (20u * SIDE + 20u) * 2u;
    CHECK(seen[TILE] && seen[TILE + 1]);
    motech_tri_tree_free(&tree);
    CHECK(tree.nodes == nullptr && tree.count == 0);
    motech_tri_tree_free(&tree);
    motech_tri_tree_free(nullptr);
}

static void check_refused(const MoTechTriMesh *mesh) {
    MoTechTriTree tree = {.count = 9};
    CHECK_EQ(motech_tri_tree_build(&tree, mesh), MOTECH_ERR_INVALID);
    CHECK(tree.nodes == nullptr && tree.count == 0);
}

static void check_rules(void) {
    static Crowd crowd;
    fill_crowd(&crowd, false);
    const MoTechTriMesh good = crowd_mesh(&crowd, false);
    MoTechTriMesh bad = good;
    bad.positions = nullptr;
    check_refused(&bad);
    bad = good;
    bad.indices = nullptr;
    check_refused(&bad);
    bad = good;
    bad.stride = sizeof(MoTechVec3) - 1;
    check_refused(&bad);
    bad = good;
    bad.index_bytes = 3;
    check_refused(&bad);
    bad = good;
    bad.vertices--;
    check_refused(&bad);
    bad = good;
    bad.triangles = UINT32_MAX;
    check_refused(&bad);
    check_refused(nullptr);
    CHECK_EQ(motech_tri_tree_build(nullptr, &good), MOTECH_ERR_INVALID);
}

static void check_empty(void) {
    const MoTechTriMesh none = {0};
    const MoTechTriView view = {0};
    MoTechTriTree tree;
    MoTechTriRun run = {0};
    CHECK_EQ(motech_tri_tree_build(&tree, &none), MOTECH_OK);
    CHECK(tree.nodes == nullptr && tree.count == 0);
    CHECK(!motech_tri_tree_next(&tree, &view, &run));
    CHECK(motech_tri_tree_reach(motech_vec3(1, 2, 3), &tree).z == 3.0f);
}

static void check_memory(void) {
    static Crowd crowd;
    fill_crowd(&crowd, false);
    const MoTechTriMesh mesh = crowd_mesh(&crowd, false);
    MoTechTriTree tree;
    for (int fail = 1; fail <= 2; fail++) {
        g_fail_at = fail;
        CHECK_EQ(motech_tri_tree_build(&tree, &mesh), MOTECH_ERR_NOMEM);
        CHECK(tree.nodes == nullptr && tree.count == 0);
        g_fail_at = 0;
    }
    /* a block that cannot shrink still holds the tree */
    g_fail_at = 3;
    CHECK_EQ(motech_tri_tree_build(&tree, &mesh), MOTECH_OK);
    CHECK_EQ(g_fail_at, 0);
    CHECK(tree.count > 0 && tree.nodes[tree.count].first == crowd.count);
    motech_tri_tree_free(&tree);
}

int main(void) {
    test_begin();
    check_empty();
    check_rules();
    check_memory();
    check_random();
    check_floor();
    return test_finish();
}
