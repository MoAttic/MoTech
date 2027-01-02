#include "motech/tri_tree.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

constexpr size_t CORNERS = 3;
/* A run of this many triangles is looked at one by one. */
constexpr uint32_t LEAF_TRIANGLES = 4;
/* What the two boxes of a cut cost a walk, counted in triangles. */
constexpr float CUT_COST = 2.0f;
/* A cut leaves at least one in this many triangles of a run on each side. */
constexpr uint32_t CUT_SHARE = 8;
/* A tree has fewer than two boxes for each triangle, and a box has a number of 32 bits. */
constexpr uint32_t TRIANGLES_MOST = UINT32_MAX / 2;

/** The ends of a box on each axis. */
typedef struct Box {
    MoTechVec3 low, high;
} Box;

/** One triangle during a build: its box, and the surface of the run from it to the end. */
typedef struct Item {
    Box box;
    float tail;
} Item;

/** What a build works with. */
typedef struct Build {
    Item *items;
    MoTechTriNode *nodes;
    uint32_t count;
} Build;

/** The box that holds nothing. */
static Box no_box(void) {
    return (Box){.low = {INFINITY, INFINITY, INFINITY}, .high = {-INFINITY, -INFINITY, -INFINITY}};
}

/** The lesser of two ends of a box. No end is NaN, so a compare is enough, where fminf would be a
 * call into libm for every triangle on every level of a build. */
static float lesser(float a, float b) {
    return b < a ? b : a;
}

/** The greater of two ends of a box, as lesser. */
static float greater(float a, float b) {
    return b > a ? b : a;
}

/** Widens a box so that it holds another one. */
static void grow(Box *box, const Box *by) {
    box->low = motech_vec3(lesser(box->low.x, by->low.x), lesser(box->low.y, by->low.y),
                           lesser(box->low.z, by->low.z));
    box->high = motech_vec3(greater(box->high.x, by->high.x), greater(box->high.y, by->high.y),
                            greater(box->high.z, by->high.z));
}

/** Half the surface of a box, which tells how often a walk meets it. */
static float surface(const Box *box) {
    const MoTechVec3 size = motech_vec3_sub(box->high, box->low);
    return size.x * size.y + size.y * size.z + size.z * size.x;
}

/** Gives a number that is finite, and the other value for one that is not. */
static float finite_or(float number, float other) {
    return isfinite(number) ? number : other;
}

/** Reads the vertex number of one corner. */
static uint32_t read_index(const MoTechTriMesh *mesh, size_t corner) {
    const unsigned char *from = (const unsigned char *)mesh->indices + corner * mesh->index_bytes;
    uint16_t narrow = 0;
    uint32_t wide = 0;
    if (mesh->index_bytes == sizeof narrow) {
        memcpy(&narrow, from, sizeof narrow);
        return narrow;
    }
    memcpy(&wide, from, sizeof wide);
    return wide;
}

/** Measures the box of a triangle. A corner that is not finite makes it endless on that axis, so
 * the exact test sees the triangle. False when an index is past the vertices. */
static bool measure_triangle(const MoTechTriMesh *mesh, uint32_t triangle, Box *box) {
    *box = no_box();
    for (size_t i = 0; i < CORNERS; i++) {
        const uint32_t vertex = read_index(mesh, triangle * CORNERS + i);
        if (vertex >= mesh->vertices) {
            return false;
        }
        MoTechVec3 at;
        memcpy(&at, (const unsigned char *)mesh->positions + vertex * mesh->stride, sizeof at);
        const Box corner = {.low = {finite_or(at.x, -INFINITY), finite_or(at.y, -INFINITY),
                                    finite_or(at.z, -INFINITY)},
                            .high = {finite_or(at.x, INFINITY), finite_or(at.y, INFINITY),
                                     finite_or(at.z, INFINITY)}};
        grow(box, &corner);
    }
    return true;
}

/** Finds the cut of a run in two after which a walk meets the least. Gives the end of the run where
 * no cut pays for its boxes. Only the middle of the run is weighed, which bounds the depth. */
static uint32_t best_cut(const Build *build, uint32_t from, uint32_t to) {
    Item *items = build->items;
    Box box = no_box();
    for (uint32_t i = to; i-- > from;) {
        grow(&box, &items[i].box);
        items[i].tail = surface(&box);
    }
    const uint32_t edge = (to - from) / CUT_SHARE + 1;
    uint32_t cut = to;
    float least = items[from].tail * ((float)(to - from) - CUT_COST);
    box = no_box();
    for (uint32_t at = from + 1; at + edge <= to; at++) {
        grow(&box, &items[at - 1].box);
        const float cost = surface(&box) * (float)(at - from) + items[at].tail * (float)(to - at);
        if (at - from >= edge && cost < least) {
            least = cost;
            cut = at;
        }
    }
    return cut;
}

/** Half the length from low to high, rounded up so that the box holds its corners. */
static float half_around(float middle, float low, float high) {
    return nextafterf(fmaxf(high - middle, middle - low), INFINITY);
}

/** Writes the box of a run behind the boxes before it. */
static void write_node(Build *build, uint32_t from, uint32_t to) {
    Box box = no_box();
    for (uint32_t i = from; i < to; i++) {
        grow(&box, &build->items[i].box);
    }
    /* each end is halved first, since their sum may be past the range */
    const MoTechVec3 middle =
        motech_vec3_add(motech_vec3_scale(box.low, 0.5f), motech_vec3_scale(box.high, 0.5f));
    build->nodes[build->count] =
        (MoTechTriNode){.middle = middle,
                        .half = {half_around(middle.x, box.low.x, box.high.x),
                                 half_around(middle.y, box.low.y, box.high.y),
                                 half_around(middle.z, box.low.z, box.high.z)},
                        .first = from};
    build->count++;
}

/** Writes the box of a run and then the boxes in it. A cut leaves at most seven eighths of a run,
 * so this goes no deeper than some hundred and seventy for any count. */
static void build_run(Build *build, uint32_t from, uint32_t to) {
    const uint32_t self = build->count;
    write_node(build, from, to);
    const uint32_t cut = to - from > LEAF_TRIANGLES ? best_cut(build, from, to) : to;
    if (cut != to) {
        build_run(build, from, cut);
        build_run(build, cut, to);
    }
    build->nodes[self].past = build->count;
}

/** Tells whether the fields of a mesh keep their rules. Each index is checked when it is read. */
static bool mesh_is_sound(const MoTechTriMesh *mesh) {
    const bool there = mesh->positions != nullptr && mesh->indices != nullptr;
    const bool indexed =
        mesh->index_bytes == sizeof(uint16_t) || mesh->index_bytes == sizeof(uint32_t);
    const bool fits = mesh->stride >= sizeof(MoTechVec3) && mesh->triangles <= TRIANGLES_MOST;
    return there && indexed && fits;
}

/** Measures every triangle and writes the boxes. The memory of the build is there. */
static int fill_build(Build *build, const MoTechTriMesh *mesh) {
    for (uint32_t i = 0; i < mesh->triangles; i++) {
        if (!measure_triangle(mesh, i, &build->items[i].box)) {
            return MOTECH_ERR_INVALID;
        }
    }
    build_run(build, 0, mesh->triangles);
    build->nodes[build->count] = (MoTechTriNode){.first = mesh->triangles};
    return MOTECH_OK;
}

/** Builds the tree of a sound mesh that has triangles. */
static int build_sound(MoTechTriTree *tree, const MoTechTriMesh *mesh) {
    Item *items = calloc(mesh->triangles, sizeof *items);
    if (items == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    MoTechTriNode *nodes = calloc((size_t)mesh->triangles * 2, sizeof *nodes);
    if (nodes == nullptr) {
        free(items);
        return MOTECH_ERR_NOMEM;
    }
    Build build = {.items = items, .nodes = nodes};
    const int status = fill_build(&build, mesh);
    free(items);
    if (status != MOTECH_OK) {
        free(nodes);
        return status;
    }
    /* the room that no box needed goes back, and a refusal keeps the larger block */
    MoTechTriNode *kept = realloc(nodes, ((size_t)build.count + 1) * sizeof *kept);
    tree->nodes = kept != nullptr ? kept : nodes;
    tree->count = build.count;
    return MOTECH_OK;
}

int motech_tri_tree_build(MoTechTriTree *tree, const MoTechTriMesh *mesh) {
    if (tree == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    *tree = (MoTechTriTree){0};
    if (mesh == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (mesh->triangles == 0) {
        return MOTECH_OK;
    }
    return mesh_is_sound(mesh) ? build_sound(tree, mesh) : MOTECH_ERR_INVALID;
}

void motech_tri_tree_free(MoTechTriTree *tree) {
    if (tree != nullptr) {
        free(tree->nodes);
        *tree = (MoTechTriTree){0};
    }
}
