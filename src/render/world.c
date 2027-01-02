#include "motech/world.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "scene_const.h"

/* Static chunks in one mesh, three snapshots of the moving things and the views drawn from them. */

/** The snapshots: one that the game fills, one that waits and one that the picture holds. */
enum : uint32_t { SNAPSHOTS = 3, SNAPSHOT_INDEX = 3, SNAPSHOT_FRESH = 4 };
/** The sides of a view: two for x, two for y, the near one and the far one. */
constexpr size_t FRUSTUM_SIDES = 6;
constexpr size_t SIDE_NEAR = 4;
constexpr size_t SIDE_FAR = 5;
constexpr uint32_t MASK_BITS = 32;
constexpr uint32_t RGBA_COUNT = 4;
/** The least length of the cross product of two edges that still tells which way they face. */
constexpr float LEAST_AREA = 1e-6f;
/** The last row of a column, which an affine pose holds as 0 0 0 1. */
constexpr size_t ROW_W = 3;
/** The constant term of a plane, after the three of its normal. */
constexpr size_t PLANE_OFFSET_CELL = 3;
/** The start and the factor of the FNV-1a hash of bytes. */
constexpr uint64_t FNV_OFFSET_HASH = 0xcbf29ce484222325ull;
constexpr uint64_t FNV_PRIME_HASH = 0x100000001b3ull;
constexpr size_t FLOATS_PER_VERTEX = sizeof(MoTechSceneVertex) / sizeof(float);
static_assert(sizeof(MoTechSceneVertex) == FLOATS_PER_VERTEX * sizeof(float),
              "welding compares the bytes of a vertex, so it holds no padding");

/** Where the vertices of one piece went. */
typedef struct Piece {
    uint32_t first_vertex;
    uint32_t vertex_count;
    uint32_t recolor;
} Piece;

/** A piece in the order of the chunks. */
typedef struct Order {
    uint32_t material, group, piece;
} Order;

/** The buffers that only the load needs. */
typedef struct Build {
    const MoTechWorldLevel *level;
    Order *order;
    MoTechSceneVertex *vertices;
    uint32_t *indices;
    uint32_t *slots; /* open addressing over the vertices of one chunk, index plus 1 */
    uint32_t *remap; /* from a vertex of a piece to one of the mesh */
    size_t slot_count;
    uint32_t vertex_count;
    uint32_t index_count;
} Build;

/** The ball of a thing in the world, which every view tests. */
typedef struct Ball {
    MoTechVec3 center;
    float radius;
} Ball;

/** A thing as every view of a picture draws it. */
typedef struct Thing {
    MoTechWorldDraw draw;
    MoTechGpuSkin skin; /* made for the first view that sees the thing */
    bool skinned;       /* the skin is made */
} Thing;

/** One snapshot of the moving things and how they stand `alpha` of the way between its ticks. */
typedef struct Snapshot {
    MoTechWorldInstance *items;
    Ball *balls;
    Thing *things;
    size_t room, count;
    uint64_t tick;
    float alpha;
    bool posed; /* the balls and the things are those of `alpha` */
} Snapshot;

/** A loaded level: its chunks, where each piece went and the three snapshots. */
struct MoTechWorld {
    MoTechWorldDevice device;
    uint32_t mesh;
    MoTechWorldChunk *chunks;
    size_t chunk_count;
    uint32_t *masks;
    Piece *pieces;
    uint32_t piece_count;
    Snapshot snapshots[SNAPSHOTS];
    _Atomic uint32_t waiting; /* the index of the waiting snapshot, with SNAPSHOT_FRESH */
    uint32_t back;            /* of the game thread */
    uint32_t front;           /* of the picture thread */
    bool latched;
};

/** The four rows of a matrix that bound a view, each as a plane that is 0 or more inside. */
typedef struct Frustum {
    float planes[FRUSTUM_SIDES][MOTECH_VEC4_FLOATS];
    float lengths[FRUSTUM_SIDES]; /* of the normals of the planes */
} Frustum;

/** True when every value is a finite number. */
static bool finite_floats(const float *values, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (!isfinite(values[i])) {
            return false;
        }
    }
    return true;
}

/** True when every index names a vertex of the piece. */
static bool indices_valid(const MoTechWorldPiece *piece) {
    for (uint32_t i = 0; i < piece->index_count; i++) {
        if (piece->indices[i] >= piece->vertex_count) {
            return false;
        }
    }
    return true;
}

/** True when every value of every vertex is finite. */
static bool vertices_valid(const MoTechWorldPiece *piece) {
    for (uint32_t i = 0; i < piece->vertex_count; i++) {
        float values[FLOATS_PER_VERTEX];
        memcpy(values, &piece->vertices[i], sizeof values);
        if (!finite_floats(values, FLOATS_PER_VERTEX)) {
            return false;
        }
    }
    return true;
}

/** True for a count of indices that gives whole triangles, at least one. */
static bool triangle_list(uint32_t index_count) {
    return index_count >= CORNERS && index_count % CORNERS == 0;
}

/** True for a piece whose arrays may be read and whose numbers are in range. */
static bool piece_valid(const MoTechWorldPiece *piece, uint32_t group_count) {
    const bool listed = piece->vertices && piece->indices;
    const bool counted = piece->vertex_count > 0 && triangle_list(piece->index_count);
    const bool named = piece->group < group_count && piece->recolor <= 1;
    if (!listed || !counted || !named) {
        return false;
    }
    return indices_valid(piece) && vertices_valid(piece);
}

/** True when a level has the pieces and the lights that it counts, and groups only with pieces. */
static bool level_listed(const MoTechWorldLevel *level) {
    const bool counted = (level->piece_count > 0) == (level->group_count > 0);
    const bool listed = level->piece_count == 0 || level->pieces;
    const bool lit = level->light_count == 0 || level->lights;
    return counted && listed && lit;
}

/** MOTECH_OK for a level that can be built. */
static int check_level(const MoTechWorldLevel *level) {
    if (!level_listed(level)) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t vertices = 0;
    uint64_t indices = 0;
    for (uint32_t i = 0; i < level->piece_count; i++) {
        if (!piece_valid(&level->pieces[i], level->group_count)) {
            return MOTECH_ERR_INVALID;
        }
        vertices += level->pieces[i].vertex_count;
        indices += level->pieces[i].index_count;
    }
    return vertices > UINT32_MAX || indices > UINT32_MAX ? MOTECH_ERR_FULL : MOTECH_OK;
}

/** MOTECH_OK for a device table with its prefix and every callback. */
static int check_device(const MoTechWorldDevice *device) {
    const int status = motech_table_check(&device->table, sizeof(MoTechWorldDevice));
    if (status != MOTECH_OK) {
        return status;
    }
    const bool meshes = device->create_mesh && device->destroy_mesh;
    const bool drawing = device->begin_view && device->draw;
    const bool whole = meshes && drawing && device->recolor;
    return whole ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

/** Both tables and then the level. */
static int check_input(const MoTechWorldLevel *level, const MoTechWorldDevice *device) {
    int status = motech_table_check(&level->table, sizeof(MoTechWorldLevel));
    if (status == MOTECH_OK) {
        status = check_device(device);
    }
    return status == MOTECH_OK ? check_level(level) : status;
}

/** -1, 0 or 1 as a is below, equal to or above b. */
static int compare_number(uint32_t a, uint32_t b) {
    return (a > b) - (a < b);
}

/** By material, then group, then the order of the title, so equal levels build equal meshes. */
static int compare_order(const void *a, const void *b) {
    const Order *x = (const Order *)a;
    const Order *y = (const Order *)b;
    int result = compare_number(x->material, y->material);
    if (result == 0) {
        result = compare_number(x->group, y->group);
    }
    return result != 0 ? result : compare_number(x->piece, y->piece);
}

/** True when two pieces go into one chunk. */
static bool same_chunk(const Order *a, const Order *b) {
    return a->material == b->material && a->group == b->group;
}

/** FNV-1a over the bytes of a vertex. */
static size_t vertex_hash(const MoTechSceneVertex *vertex) {
    uint8_t bytes[sizeof *vertex];
    memcpy(bytes, vertex, sizeof bytes);
    uint64_t hash = FNV_OFFSET_HASH;
    for (size_t i = 0; i < sizeof bytes; i++) {
        hash = (hash ^ bytes[i]) * FNV_PRIME_HASH;
    }
    return (size_t)hash;
}

/** Puts a vertex at the end of the mesh and returns its number. */
static uint32_t append_vertex(Build *build, const MoTechSceneVertex *vertex) {
    build->vertices[build->vertex_count] = *vertex;
    return build->vertex_count++;
}

/** The vertex of the chunk that is equal in every bit, or a new one. */
static uint32_t weld(Build *build, const MoTechSceneVertex *vertex) {
    const size_t mask = build->slot_count - 1;
    size_t slot = vertex_hash(vertex) & mask;
    while (build->slots[slot] != 0) {
        const uint32_t found = build->slots[slot] - 1;
        if (memcmp(&build->vertices[found], vertex, sizeof *vertex) == 0) {
            return found;
        }
        slot = (slot + 1) & mask;
    }
    const uint32_t added = append_vertex(build, vertex);
    build->slots[slot] = added + 1;
    return added;
}

/** Puts one piece into the mesh. A recolor piece is not welded, so its vertices stay in a row. */
static void append_piece(Build *build, const MoTechWorldPiece *piece, Piece *placed) {
    const uint32_t first = build->vertex_count;
    for (uint32_t i = 0; i < piece->vertex_count; i++) {
        build->remap[i] = piece->recolor ? append_vertex(build, &piece->vertices[i])
                                         : weld(build, &piece->vertices[i]);
    }
    for (uint32_t i = 0; i < piece->index_count; i++) {
        build->indices[build->index_count++] = build->remap[piece->indices[i]];
    }
    *placed = (Piece){first, piece->recolor ? piece->vertex_count : 0, piece->recolor};
}

/** The larger of two finite values. */
static float larger(float a, float b) {
    return a > b ? a : b;
}

/** The smaller of two finite values. */
static float smaller(float a, float b) {
    return a < b ? a : b;
}

/** The box and the ball of the vertices that the triangles of a chunk use. */
static void bound_chunk(const Build *build, MoTechWorldChunk *chunk) {
    MoTechVec3 low = build->vertices[build->indices[chunk->first_index]].position;
    MoTechVec3 high = low;
    for (uint32_t i = 0; i < chunk->index_count; i++) {
        const MoTechVec3 at = build->vertices[build->indices[chunk->first_index + i]].position;
        low = motech_vec3(smaller(low.x, at.x), smaller(low.y, at.y), smaller(low.z, at.z));
        high = motech_vec3(larger(high.x, at.x), larger(high.y, at.y), larger(high.z, at.z));
    }
    chunk->box = (MoTechLightBox){low, high};
    chunk->center = motech_vec3_scale(motech_vec3_add(low, high), 0.5f);
    chunk->radius = motech_vec3_length(motech_vec3_sub(high, chunk->center));
}

/** The flat unit normal of a triangle on the side that its vertex normals point to. It is all zero
 * for a triangle without an area or with vertex normals on both sides or along its plane. */
static MoTechVec3 face_of(const Build *build, const uint32_t corner[CORNERS]) {
    const MoTechSceneVertex *a = &build->vertices[corner[0]];
    const MoTechSceneVertex *b = &build->vertices[corner[1]];
    const MoTechSceneVertex *c = &build->vertices[corner[2]];
    const MoTechVec3 across = motech_vec3_cross(motech_vec3_sub(b->position, a->position),
                                                motech_vec3_sub(c->position, a->position));
    const float length = motech_vec3_length(across);
    const float sides[CORNERS] = {motech_vec3_dot(across, a->normal),
                                  motech_vec3_dot(across, b->normal),
                                  motech_vec3_dot(across, c->normal)};
    const float least = smaller(sides[0], smaller(sides[1], sides[2]));
    const float most = larger(sides[0], larger(sides[1], sides[2]));
    const bool one_side = least > 0.0f || most < 0.0f;
    if (!(length > LEAST_AREA) || !one_side) {
        return (MoTechVec3){0};
    }
    return motech_vec3_scale(across, (least > 0.0f ? 1.0f : -1.0f) / length);
}

/** The box around the normals of the triangles of a chunk. */
static void bound_faces(const Build *build, MoTechWorldChunk *chunk) {
    MoTechLightBox faces = {{1.0f, 1.0f, 1.0f}, {-1.0f, -1.0f, -1.0f}};
    bool sided = true;
    for (uint32_t i = 0; i < chunk->index_count && sided; i += CORNERS) {
        const MoTechVec3 face = face_of(build, &build->indices[chunk->first_index + i]);
        sided = motech_vec3_dot(face, face) > 0.0f;
        faces.low = motech_vec3(smaller(faces.low.x, face.x), smaller(faces.low.y, face.y),
                                smaller(faces.low.z, face.z));
        faces.high = motech_vec3(larger(faces.high.x, face.x), larger(faces.high.y, face.y),
                                 larger(faces.high.z, face.z));
    }
    chunk->faces = sided ? faces : (MoTechLightBox){{-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}};
}

/** The words that hold one bit for each static light. */
static uint32_t light_words(const MoTechWorldLevel *level) {
    const uint32_t rest = level->light_count % MASK_BITS != 0;
    return level->light_count / MASK_BITS + rest;
}

/** Sets the bit of each static light that reaches the box of a chunk. */
static void light_chunk(const MoTechWorldLevel *level, MoTechWorldChunk *chunk, uint32_t *words) {
    for (uint32_t i = 0; i < level->light_count; i++) {
        if (motech_light_row_reaches(&level->lights[i], &chunk->box)) {
            words[i / MASK_BITS] |= 1u << (i % MASK_BITS);
        }
    }
    chunk->lights = words;
}

/** Builds the chunk of the pieces from `first` up to the first one of another chunk. */
static uint32_t build_chunk(Build *build, MoTechWorld *world, uint32_t first) {
    const Order *head = &build->order[first];
    MoTechWorldChunk *chunk = &world->chunks[world->chunk_count];
    *chunk = (MoTechWorldChunk){.first_vertex = build->vertex_count,
                                .first_index = build->index_count,
                                .material = head->material,
                                .group = head->group};
    memset(build->slots, 0, build->slot_count * sizeof *build->slots);
    uint32_t next = first;
    while (next < world->piece_count && same_chunk(head, &build->order[next])) {
        const uint32_t piece = build->order[next++].piece;
        append_piece(build, &build->level->pieces[piece], &world->pieces[piece]);
    }
    chunk->vertex_count = build->vertex_count - chunk->first_vertex;
    chunk->index_count = build->index_count - chunk->first_index;
    chunk->light_words = light_words(build->level);
    bound_chunk(build, chunk);
    bound_faces(build, chunk);
    if (chunk->light_words > 0) {
        light_chunk(build->level, chunk,
                    world->masks + world->chunk_count * (size_t)chunk->light_words);
    }
    world->chunk_count++;
    return next;
}

/** Frees the buffers of the load. */
static void build_free(Build *build) {
    free(build->order);
    free(build->vertices);
    free(build->indices);
    free(build->slots);
    free(build->remap);
}

/** The sizes of a level that the buffers of the load follow. */
typedef struct Sizes {
    size_t vertices, indices, largest_piece, chunks, slots;
} Sizes;

/** Puts the pieces in the order of their chunks. */
static void sort_pieces(const MoTechWorldLevel *level, Order *order) {
    for (uint32_t i = 0; i < level->piece_count; i++) {
        order[i] = (Order){level->pieces[i].material, level->pieces[i].group, i};
    }
    qsort(order, level->piece_count, sizeof *order, compare_order);
}

/** The larger of two sizes. */
static size_t larger_size(size_t a, size_t b) {
    return a > b ? a : b;
}

/** Counts what the sorted pieces need. The slots are a power of two, twice the largest chunk. */
static Sizes measure(const MoTechWorldLevel *level, const Order *order) {
    Sizes sizes = {.slots = 2};
    size_t in_chunk = 0;
    size_t most = 0;
    for (uint32_t i = 0; i < level->piece_count; i++) {
        const MoTechWorldPiece *piece = &level->pieces[order[i].piece];
        if (i == 0 || !same_chunk(&order[i - 1], &order[i])) {
            sizes.chunks++;
            in_chunk = 0;
        }
        in_chunk += piece->vertex_count;
        most = larger_size(most, in_chunk);
        sizes.vertices += piece->vertex_count;
        sizes.indices += piece->index_count;
        sizes.largest_piece = larger_size(sizes.largest_piece, piece->vertex_count);
    }
    while (sizes.slots / 2 < most) {
        sizes.slots *= 2;
    }
    return sizes;
}

/** Takes the buffers of the load. */
static bool build_buffers(Build *build, const Sizes *sizes) {
    build->vertices = (MoTechSceneVertex *)calloc(sizes->vertices, sizeof *build->vertices);
    build->indices = (uint32_t *)calloc(sizes->indices, sizeof *build->indices);
    build->slots = (uint32_t *)calloc(sizes->slots, sizeof *build->slots);
    build->remap = (uint32_t *)calloc(sizes->largest_piece, sizeof *build->remap);
    build->slot_count = sizes->slots;
    const bool mesh = build->vertices && build->indices;
    const bool welding = build->slots && build->remap;
    return mesh && welding;
}

/** Takes the tables that the world keeps. */
static bool world_tables(MoTechWorld *world, const MoTechWorldLevel *level, size_t chunks) {
    const size_t words = light_words(level);
    world->chunks = (MoTechWorldChunk *)calloc(chunks, sizeof *world->chunks);
    world->pieces = (Piece *)calloc(level->piece_count, sizeof *world->pieces);
    world->piece_count = level->piece_count;
    if (words > 0) {
        world->masks = (uint32_t *)calloc(chunks, words * sizeof *world->masks);
    }
    const bool masked = words == 0 || world->masks;
    return world->chunks && world->pieces && masked;
}

/** A block with room for `count` rows that keeps its old ones, or nullptr without memory. */
static void *resized(void *block, size_t count, size_t row_bytes) {
    return count <= SIZE_MAX / row_bytes ? realloc(block, count * row_bytes) : nullptr;
}

/** Makes room in a snapshot that no other thread reads. */
static bool snapshot_fit(Snapshot *snapshot, size_t count) {
    if (count <= snapshot->room) {
        return true;
    }
    MoTechWorldInstance *items =
        (MoTechWorldInstance *)resized(snapshot->items, count, sizeof *items);
    if (!items) {
        return false;
    }
    snapshot->items = items;
    Ball *balls = (Ball *)resized(snapshot->balls, count, sizeof *balls);
    if (!balls) {
        return false;
    }
    snapshot->balls = balls;
    Thing *things = (Thing *)resized(snapshot->things, count, sizeof *things);
    if (!things) {
        return false;
    }
    snapshot->things = things;
    snapshot->room = count;
    return true;
}

/** Reserves the instances that the level asks for in each snapshot. */
static bool world_snapshots(MoTechWorld *world, uint32_t room) {
    bool fits = true;
    for (uint32_t i = 0; i < SNAPSHOTS && fits; i++) {
        fits = snapshot_fit(&world->snapshots[i], room);
    }
    return fits;
}

/** Hands the whole mesh to the device, once. */
static int upload(const Build *build, MoTechWorld *world) {
    const MoTechWorldMesh mesh = {build->vertices, build->indices, build->vertex_count,
                                  build->index_count};
    uint32_t handle = 0;
    const int status = world->device.create_mesh(world->device.self, &mesh, &handle);
    if (status != MOTECH_OK) {
        return status;
    }
    world->mesh = handle;
    return handle != 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

/** Builds the chunks of a checked level and uploads them. One without pieces has nothing to upload.
 */
static int load(Build *build, MoTechWorld *world) {
    const MoTechWorldLevel *level = build->level;
    if (level->piece_count == 0) {
        return world_snapshots(world, level->instance_room) ? MOTECH_OK : MOTECH_ERR_NOMEM;
    }
    build->order = (Order *)calloc(level->piece_count, sizeof *build->order);
    if (!build->order) {
        return MOTECH_ERR_NOMEM;
    }
    sort_pieces(level, build->order);
    const Sizes sizes = measure(level, build->order);
    if (!build_buffers(build, &sizes) || !world_tables(world, level, sizes.chunks) ||
        !world_snapshots(world, level->instance_room)) {
        return MOTECH_ERR_NOMEM;
    }
    for (uint32_t next = 0; next < level->piece_count;) {
        next = build_chunk(build, world, next);
    }
    return upload(build, world);
}

void motech_world_destroy(MoTechWorld *world) {
    if (!world) {
        return;
    }
    if (world->mesh != 0) {
        world->device.destroy_mesh(world->device.self, world->mesh);
    }
    for (uint32_t i = 0; i < SNAPSHOTS; i++) {
        free(world->snapshots[i].items);
        free(world->snapshots[i].balls);
        free(world->snapshots[i].things);
    }
    free(world->chunks);
    free(world->masks);
    free(world->pieces);
    free(world);
}

int motech_world_create(const MoTechWorldLevel *level, const MoTechWorldDevice *device,
                        MoTechWorld **out) {
    if (!level || !device || !out) {
        return MOTECH_ERR_INVALID;
    }
    int status = check_input(level, device);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechWorld *world = (MoTechWorld *)calloc(1, sizeof *world);
    if (!world) {
        return MOTECH_ERR_NOMEM;
    }
    world->device = *device;
    world->back = 0;
    world->front = 2;
    atomic_init(&world->waiting, 1u);
    Build build = {.level = level};
    status = load(&build, world);
    build_free(&build);
    if (status != MOTECH_OK) {
        motech_world_destroy(world);
        return status;
    }
    *out = world;
    return MOTECH_OK;
}

size_t motech_world_chunk_count(const MoTechWorld *world) {
    return world->chunk_count;
}

const MoTechWorldChunk *motech_world_chunk(const MoTechWorld *world, size_t index) {
    return index < world->chunk_count ? &world->chunks[index] : nullptr;
}

/** True for four finite channels, none negative and an alpha of at most 1. */
static bool color_valid(const float *rgba) {
    if (!finite_floats(rgba, RGBA_COUNT)) {
        return false;
    }
    bool signs = rgba[ALPHA] <= 1.0f;
    for (size_t channel = 0; channel < RGBA_COUNT; channel++) {
        signs = signs && rgba[channel] >= 0.0f;
    }
    return signs;
}

/** True when each of the colors is valid. */
static bool colors_valid(const float *rgba, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        if (!color_valid(rgba + (size_t)i * RGBA_COUNT)) {
            return false;
        }
    }
    return true;
}

int motech_world_color(MoTechWorld *world, uint32_t piece, const float *rgba,
                       uint32_t vertex_count) {
    if (!world || !rgba) {
        return MOTECH_ERR_INVALID;
    }
    if (piece >= world->piece_count) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const Piece *placed = &world->pieces[piece];
    if (!placed->recolor) {
        return MOTECH_ERR_READONLY;
    }
    if (vertex_count != placed->vertex_count || !colors_valid(rgba, vertex_count)) {
        return MOTECH_ERR_INVALID;
    }
    return world->device.recolor(world->device.self, world->mesh, placed->first_vertex, rgba,
                                 vertex_count);
}

/** True for a finite matrix whose last row is 0 0 0 1. */
static bool pose_valid(const MoTechMat4 *pose) {
    if (!finite_floats(pose->m, MOTECH_MATRIX_FLOATS)) {
        return false;
    }
    bool affine = pose->m[CELL_WT] == 1.0f;
    for (size_t column = 0; column < ROW_W; column++) {
        affine = affine && pose->m[column * MAT4_SIDE_CELLS + ROW_W] == 0.0f;
    }
    return affine;
}

/** True when every vector is finite. */
static bool finite_vectors(const MoTechVec3 *vectors, size_t count) {
    bool finite = true;
    for (size_t i = 0; i < count; i++) {
        const float axes[] = {vectors[i].x, vectors[i].y, vectors[i].z};
        finite = finite && finite_floats(axes, MOTECH_GPU_SKIN_AXES);
    }
    return finite;
}

/** True for an instance without bones, or with bones that can be posed and lit. */
static bool bones_valid(const MoTechWorldInstance *instance) {
    if (instance->bone_count == 0) {
        return true;
    }
    const bool capped = finite_vectors(&instance->ambient, 1) && isfinite(instance->most);
    const bool lit = finite_vectors(instance->light_colors, MOTECH_GPU_SKIN_LIGHTS);
    bool valid = capped && lit && instance->bone_count <= MOTECH_GPU_BONES;
    for (size_t i = 0; valid && i < instance->bone_count; i++) {
        const MoTechWorldBone *bone = &instance->bones[i];
        const bool posed = pose_valid(&bone->now) && pose_valid(&bone->before);
        valid = posed && finite_vectors(bone->directions, MOTECH_GPU_SKIN_LIGHTS);
    }
    return valid;
}

/** True for an instance that can be drawn and culled. */
static bool instance_valid(const MoTechWorldInstance *instance) {
    const float ball[] = {instance->center.x, instance->center.y, instance->center.z,
                          instance->radius};
    const bool named = instance->mesh != 0 && instance->jump <= 1;
    const bool drawn = named && triangle_list(instance->index_count);
    const bool bounded = finite_floats(ball, MOTECH_VEC4_FLOATS) && instance->radius >= 0.0f;
    const bool posed = pose_valid(&instance->now) && pose_valid(&instance->before);
    const bool skinned = posed && bones_valid(instance);
    return drawn && bounded && skinned;
}

/** True when the list is there and each instance is valid. */
static bool instances_valid(const MoTechWorldInstance *instances, size_t count) {
    if (count > 0 && !instances) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (!instance_valid(&instances[i])) {
            return false;
        }
    }
    return true;
}

int motech_world_publish(MoTechWorld *world, MOTECH_NULLABLE(const MoTechWorldInstance *) instances,
                         size_t count, uint64_t tick) {
    if (!world || !instances_valid(instances, count)) {
        return MOTECH_ERR_INVALID;
    }
    Snapshot *snapshot = &world->snapshots[world->back];
    if (!snapshot_fit(snapshot, count)) {
        return MOTECH_ERR_NOMEM;
    }
    for (size_t i = 0; i < count; i++) {
        snapshot->items[i] = instances[i];
    }
    snapshot->count = count;
    snapshot->tick = tick;
    snapshot->posed = false;
    const uint32_t old = atomic_exchange_explicit(&world->waiting, world->back | SNAPSHOT_FRESH,
                                                  memory_order_acq_rel);
    world->back = old & SNAPSHOT_INDEX;
    return MOTECH_OK;
}

int motech_world_latch(MoTechWorld *world, uint64_t *tick) {
    if (!world || !tick) {
        return MOTECH_ERR_INVALID;
    }
    if ((atomic_load_explicit(&world->waiting, memory_order_relaxed) & SNAPSHOT_FRESH) != 0) {
        const uint32_t old =
            atomic_exchange_explicit(&world->waiting, world->front, memory_order_acq_rel);
        world->front = old & SNAPSHOT_INDEX;
        world->latched = true;
    }
    if (!world->latched) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *tick = world->snapshots[world->front].tick;
    return MOTECH_OK;
}

/** One plane of a view: row w of the matrix plus or minus another row. */
static void side_plane(float plane[MOTECH_VEC4_FLOATS], const float *m, size_t row, float sign) {
    for (size_t column = 0; column < MOTECH_VEC4_FLOATS; column++) {
        const float *cells = m + column * MAT4_SIDE_CELLS;
        plane[column] = cells[ROW_W] + sign * cells[row];
    }
}

/** The six planes of a view. The near one is row z alone, since depth starts at 0. */
static Frustum frustum_of(const float *m) {
    Frustum frustum;
    for (size_t side = 0; side < SIDE_NEAR; side++) {
        const float sign = side % 2 == 0 ? 1.0f : -1.0f;
        side_plane(frustum.planes[side], m, side / 2, sign);
    }
    side_plane(frustum.planes[SIDE_FAR], m, 2, -1.0f);
    for (size_t column = 0; column < MOTECH_VEC4_FLOATS; column++) {
        frustum.planes[SIDE_NEAR][column] = m[column * MAT4_SIDE_CELLS + 2];
    }
    for (size_t side = 0; side < FRUSTUM_SIDES; side++) {
        const float *plane = frustum.planes[side];
        frustum.lengths[side] = motech_vec3_length(motech_vec3(plane[0], plane[1], plane[2]));
    }
    return frustum;
}

/** The value of a plane at a point, 0 or more inside. */
static float plane_at(const float *plane, MoTechVec3 at) {
    return plane[0] * at.x + plane[1] * at.y + plane[2] * at.z + plane[PLANE_OFFSET_CELL];
}

/** False when a ball lies wholly outside a side. */
static bool sees_ball(const Frustum *frustum, MoTechVec3 center, float radius) {
    for (size_t side = 0; side < FRUSTUM_SIDES; side++) {
        if (plane_at(frustum->planes[side], center) < -radius * frustum->lengths[side]) {
            return false;
        }
    }
    return true;
}

/** The end of a span that lies farthest along a direction. */
static float farthest(float direction, float low, float high) {
    return direction > 0.0f ? high : low;
}

/** False when the corner of the box farthest along a side is still outside it. */
static bool sees_box(const Frustum *frustum, const MoTechLightBox *box) {
    for (size_t side = 0; side < FRUSTUM_SIDES; side++) {
        const float *plane = frustum->planes[side];
        const MoTechVec3 far_corner = {farthest(plane[0], box->low.x, box->high.x),
                                       farthest(plane[1], box->low.y, box->high.y),
                                       farthest(plane[2], box->low.z, box->high.z)};
        if (plane_at(plane, far_corner) < 0.0f) {
            return false;
        }
    }
    return true;
}

/** True when a view shows a group. */
static bool shows_group(const uint32_t *groups, uint32_t group) {
    return !groups || (groups[group / MASK_BITS] >> (group % MASK_BITS) & 1u) != 0;
}

/** True when a view shows the group of a chunk and sees it. */
static bool sees_chunk(const MoTechWorldView *view, const Frustum *frustum,
                       const MoTechWorldChunk *chunk) {
    if (!shows_group(view->groups, chunk->group)) {
        return false;
    }
    return sees_ball(frustum, chunk->center, chunk->radius) && sees_box(frustum, &chunk->box);
}

/** Draws the static chunks of one view. */
static int draw_chunks(const MoTechWorld *world, const MoTechWorldView *view,
                       const Frustum *frustum) {
    MoTechWorldDraw draw = {.mesh = world->mesh, .model = motech_mat4_identity()};
    for (size_t i = 0; i < world->chunk_count; i++) {
        const MoTechWorldChunk *chunk = &world->chunks[i];
        if (!sees_chunk(view, frustum, chunk)) {
            continue;
        }
        draw.first_index = chunk->first_index;
        draw.index_count = chunk->index_count;
        draw.material = chunk->material;
        draw.light_words = chunk->light_words;
        draw.lights = chunk->lights;
        const int status = world->device.draw(world->device.self, &draw);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    return MOTECH_OK;
}

/** The pose `alpha` of the way from the tick before to this one, or the new one after a jump. */
static MoTechMat4 blend(const MoTechMat4 *before, const MoTechMat4 *now, bool jump, float alpha) {
    if (jump) {
        return *now;
    }
    MoTechMat4 pose;
    for (size_t i = 0; i < MOTECH_MATRIX_FLOATS; i++) {
        pose.m[i] = before->m[i] * (1.0f - alpha) + now->m[i] * alpha;
    }
    return pose;
}

/** Writes vectors as the rows of a skin. */
static void put_rows(float rows[][MOTECH_GPU_SKIN_AXES], const MoTechVec3 *vectors, size_t count) {
    for (size_t i = 0; i < count; i++) {
        rows[i][0] = vectors[i].x;
        rows[i][1] = vectors[i].y;
        rows[i][2] = vectors[i].z;
    }
}

/** The skin of an instance with bones, each of them blended as its pose is. */
static MoTechGpuSkin skin_of(const MoTechWorldInstance *instance, float alpha) {
    MoTechGpuSkin skin = {
        .bone_count = instance->bone_count,
        .ambient = {instance->ambient.x, instance->ambient.y, instance->ambient.z},
        .most = instance->most};
    put_rows(skin.light_colors, instance->light_colors, MOTECH_GPU_SKIN_LIGHTS);
    for (size_t i = 0; i < instance->bone_count; i++) {
        const MoTechWorldBone *bone = &instance->bones[i];
        const MoTechMat4 pose = blend(&bone->before, &bone->now, instance->jump != 0, alpha);
        memcpy(skin.bones[i].to_model, pose.m, sizeof pose.m);
        put_rows(skin.bones[i].directions, bone->directions, MOTECH_GPU_SKIN_LIGHTS);
    }
    return skin;
}

/** At least the most that a pose stretches a length: the root of all squares of its axes. */
static float stretch(const MoTechMat4 *pose) {
    float squares = 0.0f;
    for (size_t column = 0; column < ROW_W; column++) {
        const float *axis = pose->m + column * MAT4_SIDE_CELLS;
        squares += axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
    }
    return sqrtf(squares);
}

/** Poses the things of a snapshot for all views of a picture, unless they stand so already. */
static void pose_things(Snapshot *snapshot, float alpha) {
    if (snapshot->posed && snapshot->alpha == alpha) {
        return;
    }
    for (size_t i = 0; i < snapshot->count; i++) {
        const MoTechWorldInstance *instance = &snapshot->items[i];
        Thing *thing = &snapshot->things[i];
        thing->draw = (MoTechWorldDraw){
            .mesh = instance->mesh,
            .first_index = instance->first_index,
            .index_count = instance->index_count,
            .material = instance->material,
            .model = blend(&instance->before, &instance->now, instance->jump != 0, alpha),
            .tag = instance->tag,
            .skin = instance->bone_count > 0 ? &thing->skin : nullptr};
        thing->skinned = false;
        snapshot->balls[i] =
            (Ball){.center = motech_mat4_point(&thing->draw.model, instance->center),
                   .radius = instance->radius * stretch(&thing->draw.model)};
    }
    snapshot->alpha = alpha;
    snapshot->posed = true;
}

/** Draws the things whose ball a view sees. */
static int draw_things(const MoTechWorld *world, Snapshot *snapshot, const Frustum *frustum) {
    int status = MOTECH_OK;
    for (size_t i = 0; i < snapshot->count && status == MOTECH_OK; i++) {
        const Ball *ball = &snapshot->balls[i];
        if (!sees_ball(frustum, ball->center, ball->radius)) {
            continue;
        }
        Thing *thing = &snapshot->things[i];
        if (thing->draw.skin && !thing->skinned) {
            thing->skin = skin_of(&snapshot->items[i], snapshot->alpha);
            thing->skinned = true;
        }
        status = world->device.draw(world->device.self, &thing->draw);
    }
    return status;
}

/** One view: its chunks, then its instances. */
static int draw_view(const MoTechWorld *world, Snapshot *snapshot, size_t index,
                     const MoTechWorldView *view) {
    int status = world->device.begin_view(world->device.self, index, view);
    const Frustum frustum = frustum_of(view->world_to_clip);
    if (status == MOTECH_OK) {
        status = draw_chunks(world, view, &frustum);
    }
    return status == MOTECH_OK ? draw_things(world, snapshot, &frustum) : status;
}

/** True when the list is there and each matrix is finite. */
static bool views_valid(const MoTechWorldView *views, size_t view_count) {
    if (view_count > 0 && !views) {
        return false;
    }
    for (size_t i = 0; i < view_count; i++) {
        if (!finite_floats(views[i].world_to_clip, MOTECH_MATRIX_FLOATS)) {
            return false;
        }
    }
    return true;
}

int motech_world_draw(MoTechWorld *world, MOTECH_NULLABLE(const MoTechWorldView *) views,
                      size_t view_count, float alpha) {
    const bool between = alpha >= 0.0f && alpha <= 1.0f;
    if (!world || !between || !views_valid(views, view_count)) {
        return MOTECH_ERR_INVALID;
    }
    Snapshot *snapshot = &world->snapshots[world->front];
    if (view_count > 0) {
        pose_things(snapshot, alpha);
    }
    int status = MOTECH_OK;
    for (size_t i = 0; i < view_count && status == MOTECH_OK; i++) {
        status = draw_view(world, snapshot, i, &views[i]);
    }
    return status;
}
