<!-- motech:generated, do not edit by hand -->
[Prev](shadow.md) | [Up](../../Home.md) | [Next](../rollback/lag.md)

# world

MoTech World: a level as static chunks, a stream of moving things and any number of views. motech_world_create builds the chunks of a level and uploads all their vertices in one call of the device. Every view draws ranges of that one mesh, so a view costs no vertex upload and the number of views has no limit of its own. The moving things are posed once for all views of a picture, and a view only tests what it sees. The game publishes its moving things once a tick and the picture latches the newest whole snapshot, so a picture never waits for the game. World holds no GPU code. The title fills MoTechWorldDevice with its own device. A level without pieces gives a world of moving things alone. Threads: motech_world_publish belongs to one thread, the game. Every other call belongs to one thread, the picture. Both MAY be the same. motech_world_create and motech_world_destroy MUST NOT run while another call of the same world does. World starts no thread and holds no lock. Memory: motech_world_latch, motech_world_draw and motech_world_color allocate nothing. motech_world_publish allocates only for more instances than its buffer has held. Conventions: matrices are column major and clip = matrix * position. A point is in a view when -w <= x <= w, -w <= y <= w and 0 <= z <= w, which is the CLIP space of motech/gpu.h. A matrix with another depth range MUST NOT be passed, or near things are left out.

- Module: `render`
- Header: `include/motech/world.h`
- Source: `src/render/world.c`

## Types

- `MoTechWorldPiece`: Holds triangles in world space, their material and the group that a view shows or hides. With recolor 1 the vertices stay one for one, so motech_world_color may change their colors.
- `MoTechWorldLevel`: Holds the pieces, the static lights as the shader reads them and the room for instances.
- `MoTechWorldMesh`: Holds the welded vertices of all chunks and their triangles. Indices count from the first vertex of the mesh.
- `MoTechWorldChunk`: Holds the ranges of the chunk in the level mesh, its box and ball, and one bit for each static light of the level. Bit i of word i / 32 is set when light i can reach the box, as motech_light_row_reaches says. Chunks stand in the order of material and then group. faces is a box around the flat unit normals of its triangles, each on the side of its vertex normals, for motech_light_row_faces. It holds every normal when a triangle has no such side.
- `MoTechWorldView`: Holds the matrix of the camera and which groups it may see.
- `MoTechWorldBone`: Holds its pose now and one tick before, from the space of the bone to that of the instance, and the direction to each light in the space of the bone.
- `MoTechWorldInstance`: Holds a mesh that the title made on the same device, its range, its pose now and one tick before and a ball around it in mesh space. With jump 1 the picture shows `now` alone, as for a thing that was placed anew. With bones it also holds what a MoTechGpuSkin needs, and jump 1 shows `now` of each bone alone too. bone_count 0 is a rigid thing without that light.
- `MoTechWorldDraw`: A range of a static chunk has the identity as its model, the light bits of the chunk and a tag of 0. A range of an instance has its blended pose, no light bits and its tag. skin is that of an instance with bones, each of them blended as the pose is, and null for all others. The title hands it to MoTechGpuPlacement as it is. All views get a thing with the same skin at the same address, by which the device poses and uploads it once for all of them.
- `MoTechWorldDevice`: create_mesh uploads a static mesh and writes a handle that is not 0. recolor replaces the colors of `count` vertices of that mesh from `first_vertex`, with four floats a vertex. begin_view starts view `index` of a picture and the draws that follow belong to it. draw draws one range. destroy_mesh frees a mesh.
- `MoTechWorld`: Holds the chunks, the handle of the level mesh and three snapshots of the instances. It keeps no vertex of the level in its own memory.

## Functions

- `motech_world_create`: Sorts the pieces by material and group, welds vertices that are equal in every bit inside a chunk, except those of recolor pieces, finds the box, the ball and the light bits of each chunk and uploads the mesh in one call of create_mesh. A level without pieces makes no such call.
- `motech_world_destroy`: Calls destroy_mesh once, or never for a level without pieces, and releases all memory. A null world is ignored.
- `motech_world_chunk_count`: Returns how many chunks the level was built into, which is 0 for one without pieces.
- `motech_world_chunk`: Returns chunk `index`, or null for an index past the count.
- `motech_world_color`: Calls recolor once for the vertices of the piece, in the order of the piece.
- `motech_world_publish`: Copies the instances and hands them over whole. A later publish replaces a snapshot that no latch has taken.
- `motech_world_latch`: Writes the tick of that snapshot, so the caller can find how far its picture is between two ticks. Without a newer publish the snapshot and the tick stay.
- `motech_world_draw`: For each view it calls begin_view, then draw for each chunk of a shown group whose box the view sees, then for each instance of the latched snapshot whose ball it sees. An instance stands `alpha` of the way from its pose before to its pose now, each of the 16 values of the matrix on its own, and so does each of its bones. That is done once for all views, and a further call with the same alpha and snapshot does it no more. Without a latched snapshot there are no instances.

---

## Related

- Module: `render`
- Uses:
  - [gpu_draw](../../include/motech/gpu_draw.md)
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [plugin](../core/plugin.md)
  - [light_reach](light_reach.md)
  - [mat4](mat4.md)
- Used By: none
