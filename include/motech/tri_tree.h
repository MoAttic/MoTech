#ifndef MOTECH_TRI_TREE_H
#define MOTECH_TRI_TREE_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module A tree of boxes over the triangles of a mesh. A sweep, a ray or a box looks at the mesh
 * through a view and leaves out whole runs of triangles that lie past one side of it. The exact
 * test stays with the caller. The runs come in the order of the mesh, so a caller that keeps the
 * first of two equal contacts gets the same one with or without the tree. Start a walk with a
 * zeroed run, and test the triangles from first to end for as long as motech_tri_tree_next returns
 * true.
 */

/**
 * The triangles of a mesh in the memory of the caller.
 * @behavior A position is three floats, one every stride bytes. Three indices of index_bytes each
 * name the corners of a triangle.
 * @invariant index_bytes is 2 or 4, stride is at least the size of three floats and every index is
 * below vertices. Neither pointer needs an alignment.
 */
typedef struct MoTechTriMesh {
    const void *positions;
    size_t stride;
    const void *indices;
    uint32_t vertices;
    uint32_t index_bytes;
    uint32_t triangles;
} MoTechTriMesh;

/**
 * One box of a tree.
 * @behavior Holds its middle, half its size, the number of the box after everything in it and its
 * first triangle.
 * @invariant Every corner in the box is inside it. A box with a corner that is not finite has a
 * middle that is no number, so no view misses it.
 */
typedef struct MoTechTriNode {
    MoTechVec3 middle;
    uint32_t past;
    MoTechVec3 half;
    uint32_t first;
} MoTechTriNode;

/**
 * The boxes of one mesh.
 * @behavior A box stands before the boxes in it, so a walk is one loop without a stack.
 * @invariant One more node stands behind the count, whose first is the number of triangles. A
 * zeroed tree has no box and no triangle.
 */
typedef struct MoTechTriTree {
    MoTechTriNode *nodes;
    uint32_t count;
} MoTechTriTree;

/**
 * Builds the tree of a mesh.
 * @behavior Fills the tree, which motech_tri_tree_free ends. A mesh without triangles gives an
 * empty tree and takes no memory.
 * @invariant The tree keeps nothing of the mesh. Returns MOTECH_ERR_INVALID on a null argument or a
 * mesh against its rules and MOTECH_ERR_NOMEM when no memory is left, both with an empty tree.
 */
[[nodiscard]] int motech_tri_tree_build(MoTechTriTree *tree, const MoTechTriMesh *mesh);

/**
 * Gives the memory of a tree back.
 * @behavior Leaves the tree empty, and a null tree alone.
 * @invariant A second call does nothing.
 */
void motech_tri_tree_free(MoTechTriTree *tree);

/**
 * Widens a reach so that it holds a tree.
 * @behavior Returns how far the boxes go from zero on each axis, or the reach where that is more.
 * One view may so serve all parts of a model.
 * @invariant An empty tree changes nothing, and neither does an axis with a corner that is not
 * finite.
 */
[[nodiscard]] static inline MoTechVec3 motech_tri_tree_reach(MoTechVec3 reach,
                                                             const MoTechTriTree *tree) {
    if (tree->count == 0) {
        return reach;
    }
    const MoTechTriNode *all = &tree->nodes[0];
    /* fmaxf leaves out the one that is no number */
    return motech_vec3(fmaxf(reach.x, fabsf(all->middle.x) + all->half.x),
                       fmaxf(reach.y, fabsf(all->middle.y) + all->half.y),
                       fmaxf(reach.z, fabsf(all->middle.z) + all->half.z));
}

/**
 * The way from a mesh into a view.
 * @behavior x, y and z are where the unit axes of the mesh point in the view, and at is where its
 * zero stands there.
 * @invariant The axes may have any length and any angle to each other.
 */
typedef struct MoTechTriPlace {
    MoTechVec3 x, y, z, at;
} MoTechTriPlace;

/**
 * One axis of a view, ready for any number of boxes.
 * @behavior along is what x, y and z of the mesh give to it, and size the same without signs.
 * @invariant The ends low and high leave room for rounding.
 */
typedef struct MoTechTriAxis {
    MoTechVec3 along, size;
    float low, high;
} MoTechTriAxis;

/**
 * The box that a mesh is looked at through.
 * @behavior motech_tri_view fills it once for a mesh and a place.
 * @invariant It holds no pointer to the mesh.
 */
typedef struct MoTechTriView {
    MoTechTriAxis x, y, z;
} MoTechTriView;

/* A corner takes three products and three sums, each off by 6e-8 of its size at most. This is over
 * ten times that. */
#define MOTECH_TRI_TREE_ROUNDING 4e-6f

/**
 * Starts one axis of a view.
 * @behavior Takes the place from both ends and moves them apart by what a corner may round.
 * @invariant along, reach and at belong to the same mesh.
 */
[[nodiscard]] static inline MoTechTriAxis motech_tri_axis(MoTechVec3 along, float at, float low,
                                                          float high, MoTechVec3 reach) {
    const MoTechVec3 size = motech_vec3(fabsf(along.x), fabsf(along.y), fabsf(along.z));
    const float off = (fabsf(at) + motech_vec3_dot(size, reach)) * MOTECH_TRI_TREE_ROUNDING;
    const MoTechTriAxis axis = {along, size, low - at - off, high - at + off};
    return axis;
}

/**
 * Starts a view.
 * @behavior Gives the view from low to high for a mesh at a place. reach is that of
 * motech_tri_tree_reach for every tree the view is used with, started from zero.
 * @invariant The view also holds a corner that the caller brings into it with its own rounding. A
 * number that is not finite in the place gives a view that misses nothing on its axis.
 */
[[nodiscard]] static inline MoTechTriView
motech_tri_view(const MoTechTriPlace *place, MoTechVec3 low, MoTechVec3 high, MoTechVec3 reach) {
    const MoTechVec3 x = motech_vec3(place->x.x, place->y.x, place->z.x);
    const MoTechVec3 y = motech_vec3(place->x.y, place->y.y, place->z.y);
    const MoTechVec3 z = motech_vec3(place->x.z, place->y.z, place->z.z);
    const MoTechTriView view = {motech_tri_axis(x, place->at.x, low.x, high.x, reach),
                                motech_tri_axis(y, place->at.y, low.y, high.y, reach),
                                motech_tri_axis(z, place->at.z, low.z, high.z, reach)};
    return view;
}

/**
 * Tells whether a box lies past one end of an axis.
 * @behavior Returns true when the whole box is below low or above high.
 * @invariant False when the numbers that meet here give one that is no number.
 */
[[nodiscard]] static inline bool motech_tri_axis_misses(const MoTechTriAxis *axis,
                                                        const MoTechTriNode *node) {
    const float at = motech_vec3_dot(axis->along, node->middle);
    const float around = motech_vec3_dot(axis->size, node->half);
    return at - around > axis->high || at + around < axis->low;
}

/**
 * Tells whether a view misses a box for sure.
 * @behavior Returns true when all corners in the box lie past one common side of the view.
 * @invariant False for a box whose middle is no number.
 */
[[nodiscard]] static inline bool motech_tri_view_misses(const MoTechTriView *view,
                                                        const MoTechTriNode *node) {
    return motech_tri_axis_misses(&view->x, node) || motech_tri_axis_misses(&view->y, node) ||
           motech_tri_axis_misses(&view->z, node);
}

/**
 * Where a walk over a tree is.
 * @behavior first is the first triangle of the run to look at and end the one after its last. node
 * is the box that the walk goes on with.
 * @invariant A zeroed run starts a walk.
 */
typedef struct MoTechTriRun {
    uint32_t node;
    uint32_t first, end;
} MoTechTriRun;

/**
 * Goes to the next run of triangles that a view does not miss.
 * @behavior Returns true with the run, and false at the end of the tree.
 * @invariant No run is empty, and each starts at or after the end of the one before. No triangle
 * that reaches into the view is left out.
 */
[[nodiscard]] static inline bool
motech_tri_tree_next(const MoTechTriTree *tree, const MoTechTriView *view, MoTechTriRun *run) {
    uint32_t at = run->node;
    while (at < tree->count) {
        const MoTechTriNode *node = &tree->nodes[at];
        if (motech_tri_view_misses(view, node)) {
            at = node->past;
            continue;
        }
        at++;
        /* a box with boxes in it starts where its first one does, so it has no run of its own */
        if (node->first != tree->nodes[at].first) {
            run->node = at;
            run->first = node->first;
            run->end = tree->nodes[at].first;
            return true;
        }
    }
    run->node = at;
    return false;
}

#endif
