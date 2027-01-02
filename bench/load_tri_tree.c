#include <math.h>
#include <stdlib.h>

#include "bench.h"
#include "motech/tri_tree.h"

/* Small boxes swept over a hilly level mesh. The plain loads bring the corners of every triangle
 * into the view of a sweep, and the tree loads leave out whole runs first. Both find the same
 * triangles, so their digests are equal. The fine mesh has 16 times the triangles of the coarse
 * one. */

enum : uint32_t {
    COARSE_SIDE = 32,
    FINE_SIDE = COARSE_SIDE * 4,
    SWEEPS = 32, /* of a step */
    FINE = 1,
    TREE = 2
};
constexpr float LEVEL = 4096.0f; /* the length of a side */
constexpr float HILL = 200.0f;
constexpr float BODY = 40.0f;
constexpr float WAY = 160.0f;

typedef struct Level {
    MoTechVec3 *corners;
    uint32_t *indices;
    MoTechTriMesh mesh;
    MoTechTriTree tree;
    MoTechVec3 reach;
    bool walks_tree;
    uint32_t seed;
    uint64_t tested, found;
    uint64_t digest;
} Level;

static void close_level(void *state) {
    Level *l = state;
    motech_tri_tree_free(&l->tree);
    free(l->corners);
    free(l->indices);
    free(l);
}

static void fill_level(Level *l, uint32_t side) {
    const uint32_t row = side + 1;
    for (uint32_t i = 0; i < row * row; i++) {
        const uint32_t column = i % row;
        const uint32_t line = i / row;
        const float x = (float)column / (float)side;
        const float z = (float)line / (float)side;
        l->corners[i] = motech_vec3(x * LEVEL, HILL * sinf(9.0f * x) * cosf(7.0f * z), z * LEVEL);
    }
    size_t count = 0;
    for (uint32_t i = 0; i < side * side; i++) {
        const uint32_t a = i + i / side;
        const uint32_t both[6] = {a, a + row, a + 1, a + 1, a + row, a + row + 1};
        for (size_t c = 0; c < 6; c++) {
            l->indices[count++] = both[c];
        }
    }
}

static void *open_level(const BenchLoad *load) {
    const uint32_t side = (load->variant & FINE) != 0 ? FINE_SIDE : COARSE_SIDE;
    const uint32_t vertices = (side + 1) * (side + 1);
    const uint32_t triangles = side * side * 2;
    Level *l = calloc(1, sizeof *l);
    if (!l) {
        return nullptr;
    }
    l->corners = calloc(vertices, sizeof *l->corners);
    l->indices = calloc((size_t)triangles * 3, sizeof *l->indices);
    if (!l->corners || !l->indices) {
        close_level(l);
        return nullptr;
    }
    fill_level(l, side);
    l->mesh = (MoTechTriMesh){.positions = l->corners,
                              .stride = sizeof *l->corners,
                              .indices = l->indices,
                              .vertices = vertices,
                              .index_bytes = sizeof *l->indices,
                              .triangles = triangles};
    l->walks_tree = (load->variant & TREE) != 0;
    if (l->walks_tree) {
        if (motech_tri_tree_build(&l->tree, &l->mesh) != MOTECH_OK) {
            close_level(l);
            return nullptr;
        }
        l->reach = motech_tri_tree_reach(motech_vec3(0, 0, 0), &l->tree);
    }
    l->seed = 7;
    l->digest = BENCH_DIGEST;
    return l;
}

static float roll(uint32_t *seed, float most) {
    const uint32_t drawn = bench_next(seed);
    return (float)drawn / 16777216.0f * most;
}

/** The view of a sweep: its way is the z axis. */
typedef struct Sweep {
    MoTechTriPlace place;
    MoTechVec3 low, high;
} Sweep;

static Sweep random_sweep(Level *l) {
    const float turn = roll(&l->seed, 6.2831853f);
    const float c = cosf(turn), s = sinf(turn);
    const float x = roll(&l->seed, LEVEL);
    const float y = roll(&l->seed, HILL) - HILL / 2.0f;
    const float z = roll(&l->seed, LEVEL);
    return (Sweep){.place = {.x = {c, 0, s},
                             .y = {0, 1, 0},
                             .z = {-s, 0, c},
                             .at = {s * z - c * x, -y, -s * x - c * z}},
                   .low = {-BODY, -BODY, -BODY},
                   .high = {BODY, BODY, WAY + BODY}};
}

static inline bool past_axis(MoTechVec3 along, float at, const MoTechVec3 corners[3], float low,
                             float high) {
    const float a = motech_vec3_dot(along, corners[0]) + at;
    const float b = motech_vec3_dot(along, corners[1]) + at;
    const float c = motech_vec3_dot(along, corners[2]) + at;
    return (a < low && b < low && c < low) || (a > high && b > high && c > high);
}

/** The test of one triangle. The first axis with all corners past one side ends it. */
static inline bool touches(const Level *l, const Sweep *sweep, uint32_t triangle) {
    const uint32_t *at = &l->indices[(size_t)triangle * 3];
    const MoTechVec3 corners[3] = {l->corners[at[0]], l->corners[at[1]], l->corners[at[2]]};
    const MoTechTriPlace *p = &sweep->place;
    const MoTechVec3 low = sweep->low, high = sweep->high;
    return !past_axis(motech_vec3(p->x.x, p->y.x, p->z.x), p->at.x, corners, low.x, high.x) &&
           !past_axis(motech_vec3(p->x.y, p->y.y, p->z.y), p->at.y, corners, low.y, high.y) &&
           !past_axis(motech_vec3(p->x.z, p->y.z, p->z.z), p->at.z, corners, low.z, high.z);
}

static void test_run(Level *l, const Sweep *sweep, uint32_t first, uint32_t end) {
    for (uint32_t i = first; i < end; i++) {
        if (touches(l, sweep, i)) {
            l->digest = bench_mix(l->digest, &i, sizeof i);
            l->found++;
        }
    }
    l->tested += end - first;
}

static bool sweep_level(void *state, uint32_t) {
    Level *l = state;
    l->tested = 0;
    l->found = 0;
    for (uint32_t i = 0; i < SWEEPS; i++) {
        const Sweep sweep = random_sweep(l);
        if (!l->walks_tree) {
            test_run(l, &sweep, 0, l->mesh.triangles);
            continue;
        }
        const MoTechTriView view = motech_tri_view(&sweep.place, sweep.low, sweep.high, l->reach);
        MoTechTriRun run = {0};
        while (motech_tri_tree_next(&l->tree, &view, &run)) {
            test_run(l, &sweep, run.first, run.end);
        }
    }
    return true;
}

static bool finish_level(void *state, BenchFacts *facts) {
    const Level *l = state;
    *facts = (BenchFacts){.digest = l->digest,
                          .counters = {{"sweeps", SWEEPS},
                                       {"triangles", l->mesh.triangles},
                                       {"boxes", l->tree.count},
                                       {"triangles_tested", l->tested},
                                       {"triangles_found", l->found}}};
    return true;
}

#define LEVEL_LOAD(title, kind)                                                                    \
    {.name = (title),                                                                              \
     .threads = 1,                                                                                 \
     .steps = 50,                                                                                  \
     .rounds = 20,                                                                                 \
     .smoke_steps = 1,                                                                             \
     .variant = (kind),                                                                            \
     .open = open_level,                                                                           \
     .step = sweep_level,                                                                          \
     .finish = finish_level,                                                                       \
     .close = close_level}

static const BenchLoad LOADS[] = {
    LEVEL_LOAD("tri_tree.coarse_plain", 0), LEVEL_LOAD("tri_tree.coarse_tree", TREE),
    LEVEL_LOAD("tri_tree.fine_plain", FINE), LEVEL_LOAD("tri_tree.fine_tree", FINE | TREE)};

const BenchGroup BENCH_TRI_TREE = {"tri_tree", LOADS, sizeof LOADS / sizeof LOADS[0]};
