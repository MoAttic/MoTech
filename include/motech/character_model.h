#ifndef MOTECH_CHARACTER_MODEL_H
#define MOTECH_CHARACTER_MODEL_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module The mesh of a pack character or of its prop, read from a glTF binary file. It reads the
 * core of the format: triangles, bones, nodes and the picture of each material. What a game keeps
 * in the member extras is its own, and the reader passes over it. Places are as in the file, in
 * metres, right handed with y up.
 */

/* The bytes of a node name and of the pack path of a picture, the NUL included. */
constexpr size_t MOTECH_MODEL_NAME_MAX = 64;
constexpr size_t MOTECH_MODEL_PATH_MAX = 160;
/* The floats of a matrix, column by column as glTF has them. */
constexpr size_t MOTECH_MODEL_MATRIX_FLOATS = 16;

/**
 * One corner of the mesh.
 * @behavior Holds the place, the normal, the place in the picture and the bone it follows.
 * @invariant joint is the bone with the most weight, an index into the bones of the model, and 0
 * for a model without bones. u and v run from 0 to 1 over the picture, from its top left.
 */
typedef struct MoTechModelVertex {
    MoTechVec3 position;
    MoTechVec3 normal;
    float u, v;
    uint32_t joint;
} MoTechModelVertex;

/**
 * What a picture shows past its edges.
 * @behavior Names the three ways of glTF.
 * @invariant MOTECH_WRAP_REPEAT is 0, the way of a file that names none.
 */
typedef enum MoTechModelWrap {
    MOTECH_WRAP_REPEAT = 0,
    MOTECH_WRAP_CLAMP,
    MOTECH_WRAP_MIRROR
} MoTechModelWrap;

/**
 * The look of a part.
 * @behavior Names the picture by its pack path and says how it is drawn.
 * @invariant picture is empty for a part of one color. A texel below cutoff is left out, and a
 * cutoff of 0 leaves out none.
 */
typedef struct MoTechModelMaterial {
    char picture[MOTECH_MODEL_PATH_MAX];
    float color[MOTECH_VEC4_FLOATS]; /* red, green, blue and alpha, times the picture */
    MoTechModelWrap wrap_u, wrap_v;
    float cutoff;
    bool blend;
    bool two_sided;
} MoTechModelMaterial;

/**
 * Triangles that share a material and a node.
 * @behavior Names a run of the indices, three for each triangle.
 * @invariant material and node are indices into the lists of the model.
 */
typedef struct MoTechModelPart {
    uint32_t first_index, index_count;
    uint32_t material, node;
} MoTechModelPart;

/**
 * One node of the file.
 * @behavior Holds its name and where it stands in the space of its parent.
 * @invariant parent is -1 for a node of the scene. A name is empty when the file has none or one
 * that does not fit.
 */
typedef struct MoTechModelNode {
    char name[MOTECH_MODEL_NAME_MAX];
    int32_t parent;
    MoTechVec3 position;
    MoTechQuat rotation;
    MoTechVec3 scale;
} MoTechModelNode;

/**
 * One bone of the skin.
 * @behavior Names the node that moves it and the matrix from the model into its space.
 * @invariant node is an index into the nodes of the model.
 */
typedef struct MoTechModelBone {
    uint32_t node;
    float inverse_bind[MOTECH_MODEL_MATRIX_FLOATS];
} MoTechModelBone;

/**
 * The mesh of a character or a prop with its looks, nodes and bones.
 * @behavior Holds everything that was read.
 * @invariant Every index is inside its list. motech_model_free releases the lists.
 */
typedef struct MoTechModel {
    MoTechModelVertex *vertices MOTECH_COUNTED_BY(vertex_count);
    size_t vertex_count;
    uint32_t *indices MOTECH_COUNTED_BY(index_count);
    size_t index_count;
    MoTechModelPart *parts MOTECH_COUNTED_BY(part_count);
    size_t part_count;
    MoTechModelMaterial *materials MOTECH_COUNTED_BY(material_count);
    size_t material_count;
    MoTechModelNode *nodes MOTECH_COUNTED_BY(node_count);
    size_t node_count;
    MoTechModelBone *bones MOTECH_COUNTED_BY(bone_count);
    size_t bone_count;
} MoTechModel;

/**
 * Reads a model.
 * @behavior Fills the model from the bytes of a glb file.
 * @invariant Returns MOTECH_ERR_FORMAT for a broken file, MOTECH_ERR_UNSUPPORTED for one that
 * needs an extension, packs numbers sparsely or draws anything but triangles, MOTECH_ERR_NOMEM
 * without memory and MOTECH_ERR_INVALID for a null argument. A refused call leaves the model as it
 * was.
 */
[[nodiscard]] int motech_model_read(const void *bytes, size_t size, MoTechModel *out);

/**
 * Releases a model.
 * @behavior Frees every list and empties the struct.
 * @invariant An empty model is accepted.
 */
void motech_model_free(MoTechModel *model);

/**
 * Finds a node.
 * @behavior Returns the index of the first node with the name.
 * @invariant Returns -1 for a name that no node has.
 */
int32_t motech_model_node(const MoTechModel *model, const char *name);

#endif
