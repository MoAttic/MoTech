<!-- motech:generated, do not edit by hand -->
[Prev](tick.md) | [Up](../../Home.md) | [Next](utf8.md)

# tri_tree

A tree of boxes over the triangles of a mesh. A sweep, a ray or a box looks at the mesh through a view and leaves out whole runs of triangles that lie past one side of it. The exact test stays with the caller. The runs come in the order of the mesh, so a caller that keeps the first of two equal contacts gets the same one with or without the tree. Start a walk with a zeroed run, and test the triangles from first to end for as long as motech_tri_tree_next returns true.

- Module: `contracts`
- Header: `include/motech/tri_tree.h`
- Source: `src/core/tri_tree.c`

## Types

- `MoTechTriMesh`: A position is three floats, one every stride bytes. Three indices of index_bytes each name the corners of a triangle.
- `MoTechTriNode`: Holds its middle, half its size, the number of the box after everything in it and its first triangle.
- `MoTechTriTree`: A box stands before the boxes in it, so a walk is one loop without a stack.
- `MoTechTriPlace`: x, y and z are where the unit axes of the mesh point in the view, and at is where its zero stands there.
- `MoTechTriAxis`: along is what x, y and z of the mesh give to it, and size the same without signs.
- `MoTechTriView`: motech_tri_view fills it once for a mesh and a place.
- `MoTechTriRun`: first is the first triangle of the run to look at and end the one after its last. node is the box that the walk goes on with.

## Functions

- `motech_tri_tree_build`: Fills the tree, which motech_tri_tree_free ends. A mesh without triangles gives an empty tree and takes no memory.
- `motech_tri_tree_free`: Leaves the tree empty, and a null tree alone.
- `motech_tri_tree_reach`: Returns how far the boxes go from zero on each axis, or the reach where that is more. One view may so serve all parts of a model.
- `motech_tri_axis`: Takes the place from both ends and moves them apart by what a corner may round.
- `motech_tri_view`: Gives the view from low to high for a mesh at a place. reach is that of motech_tri_tree_reach for every tree the view is used with, started from zero.
- `motech_tri_axis_misses`: Returns true when the whole box is below low or above high.
- `motech_tri_view_misses`: Returns true when all corners in the box lie past one common side of the view.
- `motech_tri_tree_next`: Returns true with the run, and false at the end of the tree.

---

## Related

- Module: `contracts`
- Uses:
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
- Used By: none
