#ifndef MOTECH_WORLD_H
#define MOTECH_WORLD_H

#include <stddef.h>
#include <stdint.h>

#include "motech/gpu_draw.h"
#include "motech/light_reach.h"
#include "motech/mat4.h"
#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module MoTech World: a level as static chunks, a stream of moving things and any number of
 * views. motech_world_create builds the chunks of a level and uploads all their vertices in one
 * call of the device. Every view draws ranges of that one mesh, so a view costs no vertex upload
 * and the number of views has no limit of its own. The moving things are posed once for all views
 * of a picture, and a view only tests what it sees. The game publishes its moving things once a
 * tick and the picture latches the newest whole snapshot, so a picture never waits for the game.
 * World holds no GPU code. The title fills MoTechWorldDevice with its own device. A level without
 * pieces gives a world of moving things alone.
 *
 * Threads: motech_world_publish belongs to one thread, the game. Every other call belongs to one
 * thread, the picture. Both MAY be the same. motech_world_create and motech_world_destroy MUST NOT
 * run while another call of the same world does. World starts no thread and holds no lock.
 *
 * Memory: motech_world_latch, motech_world_draw and motech_world_color allocate nothing.
 * motech_world_publish allocates only for more instances than its buffer has held.
 *
 * Conventions: matrices are column major and clip = matrix * position. A point is in a view when
 * -w <= x <= w, -w <= y <= w and 0 <= z <= w, which is the CLIP space of motech/gpu.h. A matrix
 * with another depth range MUST NOT be passed, or near things are left out.
 */

/**
 * One piece of a level as the title has it, such as the walls of one room with one material.
 * @behavior Holds triangles in world space, their material and the group that a view shows or
 * hides. With recolor 1 the vertices stay one for one, so motech_world_color may change their
 * colors.
 * @invariant The vertices and indices are borrowed for motech_world_create only. vertex_count is at
 * least 1, index_count is a multiple of 3 and at least 3, every index is below vertex_count, group
 * is below the group count of the level and recolor is 0 or 1. Every vertex value is finite.
 */
typedef struct MoTechWorldPiece {
    const MoTechSceneVertex *vertices MOTECH_COUNTED_BY(vertex_count);
    const uint32_t *indices MOTECH_COUNTED_BY(index_count); /* a triangle list */
    uint32_t vertex_count;
    uint32_t index_count;
    uint32_t material; /* the title's own number */
    uint32_t group;    /* the title's sector or room */
    uint32_t recolor;
} MoTechWorldPiece;

/**
 * A level as World takes it at load.
 * @behavior Holds the pieces, the static lights as the shader reads them and the room for
 * instances.
 * @invariant Everything is borrowed for motech_world_create only. piece_count and group_count are
 * both at least 1, or both 0 for a level without chunks. instance_room is how many instances the
 * snapshots hold before they first grow, and MAY be 0. All vertices of all pieces number at most
 * UINT32_MAX, and so do all indices.
 */
typedef struct MoTechWorldLevel {
    MoTechTableHeader table;
    const MoTechWorldPiece *pieces MOTECH_COUNTED_BY_OR_NULL(piece_count);
    const MoTechLightRow *lights MOTECH_COUNTED_BY_OR_NULL(light_count); /* the static ones */
    uint32_t piece_count;
    uint32_t light_count;
    uint32_t group_count;
    uint32_t instance_room;
} MoTechWorldLevel;

/**
 * The one static mesh of a level, as the device takes it.
 * @behavior Holds the welded vertices of all chunks and their triangles. Indices count from the
 * first vertex of the mesh.
 * @invariant Borrowed for the call of create_mesh only. The device keeps its own copy.
 */
typedef struct MoTechWorldMesh {
    const MoTechSceneVertex *vertices MOTECH_COUNTED_BY(vertex_count);
    const uint32_t *indices MOTECH_COUNTED_BY(index_count);
    uint32_t vertex_count;
    uint32_t index_count;
} MoTechWorldMesh;

/**
 * One static chunk: the triangles of one group with one material.
 * @behavior Holds the ranges of the chunk in the level mesh, its box and ball, and one bit for each
 * static light of the level. Bit i of word i / 32 is set when light i can reach the box, as
 * motech_light_row_reaches says. Chunks stand in the order of material and then group. faces is a
 * box around the flat unit normals of its triangles, each on the side of its vertex normals, for
 * motech_light_row_faces. It holds every normal when a triangle has no such side.
 * @invariant Never changes while the world lives. lights is null when light_words is 0. Bits past
 * the light count are 0.
 */
typedef struct MoTechWorldChunk {
    uint32_t first_vertex;
    uint32_t vertex_count;
    uint32_t first_index;
    uint32_t index_count;
    uint32_t material;
    uint32_t group;
    MoTechLightBox box;
    MoTechLightBox faces;
    MoTechVec3 center;
    float radius;
    const uint32_t *lights MOTECH_COUNTED_BY_OR_NULL(light_words);
    uint32_t light_words;
} MoTechWorldChunk;

/**
 * One view of a picture.
 * @behavior Holds the matrix of the camera and which groups it may see.
 * @invariant Every value of world_to_clip is finite. groups is null to show every group, or holds
 * (group_count + 31) / 32 words where bit g of word g / 32 shows group g. World reads tag never.
 * The device may use it to know the view.
 */
typedef struct MoTechWorldView {
    float world_to_clip[MOTECH_MATRIX_FLOATS];
    MOTECH_NULLABLE(const uint32_t *) groups;
    uint64_t tag;
} MoTechWorldView;

/**
 * One bone of a moving thing.
 * @behavior Holds its pose now and one tick before, from the space of the bone to that of the
 * instance, and the direction to each light in the space of the bone.
 * @invariant Every value is finite and the last row of both poses is 0 0 0 1.
 */
typedef struct MoTechWorldBone {
    MoTechMat4 now;
    MoTechMat4 before;
    MoTechVec3 directions[MOTECH_GPU_SKIN_LIGHTS];
} MoTechWorldBone;

/**
 * One moving thing of a tick.
 * @behavior Holds a mesh that the title made on the same device, its range, its pose now and one
 * tick before and a ball around it in mesh space. With jump 1 the picture shows `now` alone, as for
 * a thing that was placed anew. With bones it also holds what a MoTechGpuSkin needs, and jump 1
 * shows `now` of each bone alone too. bone_count 0 is a rigid thing without that light.
 * @invariant mesh is not 0, index_count is a multiple of 3 and at least 3, jump is 0 or 1, both
 * poses are finite with a last row of 0 0 0 1, the center is finite and the radius finite and 0 or
 * more. Each pose is rigid or uniformly scaled. bone_count is at most MOTECH_GPU_BONES. With bones,
 * those below bone_count, the light colors, the ambient and the cap are finite, and the ball MUST
 * cover the posed mesh, since World does not know its vertices. World reads the rest never.
 */
typedef struct MoTechWorldInstance {
    uint32_t mesh;
    uint32_t first_index;
    uint32_t index_count;
    uint32_t material;
    uint32_t jump;
    float radius;
    MoTechVec3 center;
    MoTechMat4 now;
    MoTechMat4 before;
    uint64_t tag; /* the title's own, handed to the draw */
    uint32_t bone_count;
    MoTechWorldBone bones[MOTECH_GPU_BONES];
    MoTechVec3 light_colors[MOTECH_GPU_SKIN_LIGHTS];
    MoTechVec3 ambient;
    float most; /* the cap of the lit rgb and of alpha */
} MoTechWorldInstance;

/**
 * One range for the device to draw in the view that it is in.
 * @behavior A range of a static chunk has the identity as its model, the light bits of the chunk
 * and a tag of 0. A range of an instance has its blended pose, no light bits and its tag. skin is
 * that of an instance with bones, each of them blended as the pose is, and null for all others. The
 * title hands it to MoTechGpuPlacement as it is. All views get a thing with the same skin at the
 * same address, by which the device poses and uploads it once for all of them.
 * @invariant Borrowed for the call of draw only, but for the skin. That stays as it is until the
 * next motech_world_latch or motech_world_destroy, or a motech_world_draw with another alpha, so a
 * list MUST name it by this address and MUST be replayed before that.
 */
typedef struct MoTechWorldDraw {
    uint32_t mesh;
    uint32_t first_index;
    uint32_t index_count;
    uint32_t material;
    MoTechMat4 model;
    const uint32_t *lights MOTECH_COUNTED_BY_OR_NULL(light_words);
    uint32_t light_words;
    uint64_t tag;
    MOTECH_NULLABLE(const MoTechGpuSkin *) skin;
} MoTechWorldDraw;

/**
 * The device that World draws with. Every callback is mandatory.
 * @behavior create_mesh uploads a static mesh and writes a handle that is not 0. recolor replaces
 * the colors of `count` vertices of that mesh from `first_vertex`, with four floats a vertex.
 * begin_view starts view `index` of a picture and the draws that follow belong to it. draw draws
 * one range. destroy_mesh frees a mesh.
 * @invariant A callback that fails returns a MoTechStatus below 0, and World hands it on at once.
 * A failed create_mesh leaves nothing behind. Borrowed data is not kept.
 */
typedef struct MoTechWorldDevice {
    MoTechTableHeader table;
    void *self;
    int (*create_mesh)(void *self, const MoTechWorldMesh *mesh, uint32_t *out);
    int (*recolor)(void *self, uint32_t mesh, uint32_t first_vertex, const float *rgba,
                   uint32_t count);
    int (*begin_view)(void *self, size_t index, const MoTechWorldView *view);
    int (*draw)(void *self, const MoTechWorldDraw *draw);
    void (*destroy_mesh)(void *self, uint32_t mesh);
} MoTechWorldDevice;

/**
 * A loaded level with its snapshots.
 * @behavior Holds the chunks, the handle of the level mesh and three snapshots of the instances. It
 * keeps no vertex of the level in its own memory.
 * @invariant The chunks never change after motech_world_create.
 */
typedef struct MoTechWorld MoTechWorld;

/**
 * Loads a level.
 * @behavior Sorts the pieces by material and group, welds vertices that are equal in every bit
 * inside a chunk, except those of recolor pieces, finds the box, the ball and the light bits of
 * each chunk and uploads the mesh in one call of create_mesh. A level without pieces makes no such
 * call.
 * @invariant On a refusal nothing stays and out is unchanged. Returns MOTECH_ERR_INVALID for a
 * broken level or a null pointer, the refusals of motech_table_check for either table,
 * MOTECH_ERR_CONTRACT for a missing callback or a handle of 0, MOTECH_ERR_FULL for more vertices or
 * indices than UINT32_MAX, MOTECH_ERR_NOMEM, or the status of create_mesh. The device table is
 * copied, and its self MUST outlive the world.
 */
[[nodiscard]] int motech_world_create(const MoTechWorldLevel *level,
                                      const MoTechWorldDevice *device, MoTechWorld **out);
/**
 * Frees a world.
 * @behavior Calls destroy_mesh once, or never for a level without pieces, and releases all memory.
 * A null world is ignored.
 * @invariant No other call of the world may run or follow.
 */
void motech_world_destroy(MoTechWorld *world);
/**
 * The number of static chunks.
 * @behavior Returns how many chunks the level was built into, which is 0 for one without pieces.
 * @invariant The same for the life of the world.
 */
[[nodiscard]] size_t motech_world_chunk_count(MOTECH_NONNULL(const MoTechWorld *) world);
/**
 * Reads one static chunk.
 * @behavior Returns chunk `index`, or null for an index past the count.
 * @invariant The result stays valid and unchanged until the world is destroyed.
 */
[[nodiscard]] const MoTechWorldChunk *
motech_world_chunk(MOTECH_NONNULL(const MoTechWorld *) world MOTECH_BORROWED, size_t index);
/**
 * Gives one recolor piece new vertex colors, such as the light of a room animation.
 * @behavior Calls recolor once for the vertices of the piece, in the order of the piece.
 * @invariant Returns MOTECH_ERR_INVALID for a null pointer, a count that is not that of the piece
 * or a color that is not finite, is negative or has an alpha above 1, MOTECH_ERR_NOT_FOUND for a
 * piece past the count and MOTECH_ERR_READONLY for a piece without recolor. Nothing is sent on a
 * refusal.
 */
[[nodiscard]] int motech_world_color(MoTechWorld *world, uint32_t piece, const float *rgba,
                                     uint32_t vertex_count);
/**
 * Publishes the moving things of one finished tick.
 * @behavior Copies the instances and hands them over whole. A later publish replaces a snapshot
 * that no latch has taken.
 * @invariant Any count is taken. Returns MOTECH_ERR_INVALID for a null world, a null list with a
 * count or a broken instance, and MOTECH_ERR_NOMEM. A refused publish hands nothing over.
 */
[[nodiscard]] int motech_world_publish(MoTechWorld *world,
                                       MOTECH_NULLABLE(const MoTechWorldInstance *) instances,
                                       size_t count, uint64_t tick);
/**
 * Takes the newest published snapshot for the draws that follow.
 * @behavior Writes the tick of that snapshot, so the caller can find how far its picture is between
 * two ticks. Without a newer publish the snapshot and the tick stay.
 * @invariant Returns MOTECH_ERR_INVALID for a null pointer and MOTECH_ERR_NOT_FOUND before the
 * first publish, and leaves tick unchanged.
 */
[[nodiscard]] int motech_world_latch(MoTechWorld *world, uint64_t *tick);
/**
 * Draws one picture in any number of views.
 * @behavior For each view it calls begin_view, then draw for each chunk of a shown group whose box
 * the view sees, then for each instance of the latched snapshot whose ball it sees. An instance
 * stands `alpha` of the way from its pose before to its pose now, each of the 16 values of the
 * matrix on its own, and so does each of its bones. That is done once for all views, and a further
 * call with the same alpha and snapshot does it no more. Without a latched snapshot there are no
 * instances.
 * @invariant Returns MOTECH_ERR_INVALID and calls nothing for a null world, a null list with a
 * count, an alpha outside 0 to 1 or a matrix that is not finite. The status of a callback that
 * fails ends the picture and is returned.
 */
[[nodiscard]] int motech_world_draw(MoTechWorld *world,
                                    MOTECH_NULLABLE(const MoTechWorldView *) views,
                                    size_t view_count, float alpha);

#endif
