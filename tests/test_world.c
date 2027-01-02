#include <stdlib.h>

#include "check.h"
#include "motech/world.h"

/*
 * MoTech World against a device that counts. The test builds its own world.c with the calls of the
 * heap renamed, so it counts every allocation and fails a chosen one.
 */

void *test_world_calloc(size_t count, size_t size);
void *test_world_realloc(void *block, size_t size);
void test_world_free(void *block);

static size_t g_allocations;
static size_t g_live;
static size_t g_fail_at; /* the allocation that fails, counted from 1, or 0 for none */

static bool fails(void) {
    g_allocations++;
    return g_allocations == g_fail_at;
}

void *test_world_calloc(size_t count, size_t size) {
    void *block = fails() ? nullptr : calloc(count, size);
    g_live += block != nullptr;
    return block;
}

void *test_world_realloc(void *block, size_t size) {
    void *grown = fails() ? nullptr : realloc(block, size);
    g_live += grown != nullptr && block == nullptr;
    return grown;
}

void test_world_free(void *block) {
    g_live -= block != nullptr;
    free(block);
}

enum { MESH = 7, INSTANCE_MESH = 9, QUAD_VERTICES = 4, QUAD_INDICES = 6, DRAWS_KEPT = 16 };

/** What the device was told. The draws are those of the last view. */
typedef struct Device {
    uint32_t uploads, recolors, destroys, views, mesh_vertices, mesh_indices;
    uint32_t recolor_first, recolor_count;
    uint64_t draws, draws_in_view;
    MoTechWorldDraw kept[DRAWS_KEPT];
    MoTechGpuSkin skin; /* of the last draw with one */
    int upload_status;
    int draw_status;
    uint32_t handle;
} Device;

static int create_mesh(void *self, const MoTechWorldMesh *mesh, uint32_t *out) {
    Device *device = (Device *)self;
    if (device->upload_status != MOTECH_OK) {
        return device->upload_status;
    }
    device->uploads++;
    device->mesh_vertices = mesh->vertex_count;
    device->mesh_indices = mesh->index_count;
    for (uint32_t i = 0; i < mesh->index_count; i++) {
        CHECK(mesh->indices[i] < mesh->vertex_count);
    }
    *out = device->handle;
    return MOTECH_OK;
}

static int recolor(void *self, uint32_t mesh, uint32_t first, const float *rgba, uint32_t count) {
    Device *device = (Device *)self;
    CHECK_EQ(mesh, (uint32_t)MESH);
    CHECK(rgba != nullptr);
    device->recolors++;
    device->recolor_first = first;
    device->recolor_count = count;
    return MOTECH_OK;
}

static int begin_view(void *self, size_t index, const MoTechWorldView *view) {
    Device *device = (Device *)self;
    CHECK_EQ(index, (size_t)view->tag);
    device->views++;
    device->draws_in_view = 0;
    return MOTECH_OK;
}

static int draw(void *self, const MoTechWorldDraw *range) {
    Device *device = (Device *)self;
    if (device->draws_in_view < DRAWS_KEPT) {
        device->kept[device->draws_in_view] = *range;
    }
    if (range->skin) {
        device->skin = *range->skin;
    }
    device->draws_in_view++;
    device->draws++;
    return device->draw_status;
}

static void destroy_mesh(void *self, uint32_t mesh) {
    Device *device = (Device *)self;
    CHECK_EQ(mesh, device->handle);
    device->destroys++;
}

static MoTechWorldDevice device_table(Device *device) {
    return (MoTechWorldDevice){MOTECH_TABLE_HEADER(MoTechWorldDevice),
                               device,
                               create_mesh,
                               recolor,
                               begin_view,
                               draw,
                               destroy_mesh};
}

/* A quad of the plane z, one unit wide from x. Its two triangles list six corners of four. */
typedef struct Quad {
    MoTechSceneVertex vertices[QUAD_INDICES];
    uint32_t indices[QUAD_INDICES];
} Quad;

static Quad quad_at(float x, float z) {
    const float corners[QUAD_INDICES][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}};
    Quad quad = {0};
    for (uint32_t i = 0; i < QUAD_INDICES; i++) {
        quad.vertices[i] = (MoTechSceneVertex){.position = {x + corners[i][0], corners[i][1], z},
                                               .normal = {0, 0, 1},
                                               .color = {1, 1, 1, 1}};
        quad.indices[i] = i;
    }
    return quad;
}

static MoTechWorldPiece piece_of(const Quad *quad, uint32_t material, uint32_t group,
                                 uint32_t recolor_flag) {
    return (MoTechWorldPiece){quad->vertices, quad->indices, QUAD_INDICES, QUAD_INDICES,
                              material,       group,         recolor_flag};
}

/* Three pieces in two groups: group 0 holds material 1 twice, group 1 holds material 0. */
enum { PIECES = 3, CHUNKS = 2, GROUPS = 40, HIGH_GROUP = 33, LIGHTS = 34, NEAR_LIGHT = 33 };

typedef struct Level {
    Quad quads[PIECES];
    MoTechWorldPiece pieces[PIECES];
    MoTechLightRow lights[LIGHTS];
    MoTechWorldLevel level;
} Level;

static void level_of(Level *out) {
    out->quads[0] = quad_at(0.0f, 0.5f);
    out->quads[1] = quad_at(0.0f, 0.5f);
    out->quads[2] = quad_at(-1.0f, 0.5f);
    out->pieces[0] = piece_of(&out->quads[0], 1, 0, 0);
    out->pieces[1] = piece_of(&out->quads[1], 1, 0, 1);
    out->pieces[2] = piece_of(&out->quads[2], 0, HIGH_GROUP, 0);
    for (uint32_t i = 0; i < LIGHTS; i++) {
        /* a lamp far away that reaches nothing, but for one that stands at the first quad */
        out->lights[i] = (MoTechLightRow){
            .position = {500.0f, 500.0f, 500.0f}, .inverse_range = 1.0f, .outer_cosine = -2.0f};
    }
    out->lights[NEAR_LIGHT] = (MoTechLightRow){
        .position = {0.9f, 0.5f, 0.6f}, .inverse_range = 2.0f, .outer_cosine = -2.0f};
    out->level = (MoTechWorldLevel){
        MOTECH_TABLE_HEADER(MoTechWorldLevel), out->pieces, out->lights, PIECES, LIGHTS, GROUPS, 0};
}

/* The identity sees x and y from -1 to 1 and z from 0 to 1. */
static MoTechWorldView view_of(size_t index) {
    MoTechWorldView view = {.tag = index};
    const MoTechMat4 identity = motech_mat4_identity();
    memcpy(view.world_to_clip, identity.m, sizeof view.world_to_clip);
    return view;
}

static MoTechWorldInstance instance_at(float x, uint64_t tag) {
    MoTechWorldInstance instance = {
        .mesh = INSTANCE_MESH, .index_count = 3, .radius = 0.1f, .tag = tag};
    instance.now = motech_mat4_translation((MoTechVec3){x, 0.0f, 0.5f});
    instance.before = instance.now;
    return instance;
}

static MoTechWorld *world_of(Level *level, Device *device) {
    level_of(level);
    *device = (Device){.handle = MESH};
    const MoTechWorldDevice table = device_table(device);
    MoTechWorld *world = nullptr;
    CHECK_EQ(motech_world_create(&level->level, &table, &world), MOTECH_OK);
    return world;
}

static void chunks_are_welded_sorted_and_lit(void) {
    static Level level;
    Device device;
    MoTechWorld *world = world_of(&level, &device);
    CHECK_EQ(device.uploads, 1u);
    /* piece 0 welds 6 corners into 4, piece 1 keeps its 6 for recolor, piece 2 welds into 4 */
    CHECK_EQ(device.mesh_vertices, (uint32_t)(QUAD_VERTICES + QUAD_INDICES + QUAD_VERTICES));
    CHECK_EQ(device.mesh_indices, (uint32_t)(PIECES * QUAD_INDICES));
    CHECK_EQ(motech_world_chunk_count(world), (size_t)CHUNKS);
    const MoTechWorldChunk *first = motech_world_chunk(world, 0);
    const MoTechWorldChunk *second = motech_world_chunk(world, 1);
    CHECK(motech_world_chunk(world, CHUNKS) == nullptr);
    CHECK_EQ(first->material, 0u);
    CHECK_EQ(first->group, (uint32_t)HIGH_GROUP);
    CHECK_EQ(second->material, 1u);
    CHECK_EQ(second->index_count, 2u * QUAD_INDICES);
    CHECK_EQ(second->first_vertex, (uint32_t)QUAD_VERTICES);
    CHECK_NEAR(second->box.low.x, 0.0, 0.0);
    CHECK_NEAR(second->box.high.x, 1.0, 0.0);
    CHECK_NEAR(second->center.x, 0.5, 0.0);
    CHECK_NEAR(second->radius, sqrt(0.5), 1e-6);
    CHECK_EQ(first->light_words, 2u);
    CHECK_EQ(first->lights[0], 0u);
    CHECK_EQ(first->lights[1], 0u);
    CHECK_EQ(second->lights[0], 0u);
    CHECK_EQ(second->lights[1], 1u << (NEAR_LIGHT % 32));
    motech_world_destroy(world);
    CHECK_EQ(device.destroys, 1u);
    CHECK_EQ(g_live, 0u);
}

/* The faces of the one chunk of a level of one quad, after `bend` turned one of its normals. */
static MoTechLightBox faces_of(float side, float bend) {
    Level level;
    level_of(&level);
    Quad quad = quad_at(0.0f, 0.5f);
    for (uint32_t i = 0; i < QUAD_INDICES; i++) {
        quad.vertices[i].normal.z = side;
    }
    quad.vertices[QUAD_INDICES - 1].normal.z *= bend;
    level.pieces[0] = piece_of(&quad, 0, 0, 0);
    level.level.piece_count = 1;
    Device device = {.handle = MESH};
    const MoTechWorldDevice table = device_table(&device);
    MoTechWorld *world = nullptr;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_OK);
    const MoTechLightBox faces = motech_world_chunk(world, 0)->faces;
    motech_world_destroy(world);
    return faces;
}

/* A chunk knows which way its triangles face, by their vertex normals and not by their winding. */
static void chunks_know_their_faces(void) {
    const MoTechLightBox front = faces_of(1.0f, 1.0f);
    CHECK_NEAR(front.low.x, 0.0, 0.0);
    CHECK_NEAR(front.high.y, 0.0, 0.0);
    CHECK_NEAR(front.low.z, 1.0, 0.0);
    CHECK_NEAR(front.high.z, 1.0, 0.0);
    const MoTechLightBox back = faces_of(-1.0f, 1.0f);
    CHECK_NEAR(back.low.z, -1.0, 0.0);
    CHECK_NEAR(back.high.z, -1.0, 0.0);
    const MoTechLightBox torn = faces_of(1.0f, -1.0f);
    CHECK_NEAR(torn.low.x, -1.0, 0.0);
    CHECK_NEAR(torn.high.x, 1.0, 0.0);
    CHECK_NEAR(torn.low.z, -1.0, 0.0);
    CHECK_EQ(g_live, 0u);
}

/* The views of one world, up to far more than any split screen. */
static void any_number_of_views_costs_one_upload(void) {
    static const size_t counts[] = {1, 4, 5, 65, 257};
    static MoTechWorldView views[257];
    static Level level;
    Device device;
    MoTechWorld *world = world_of(&level, &device);
    for (size_t i = 0; i < 257; i++) {
        views[i] = view_of(i);
    }
    const MoTechWorldInstance things[] = {instance_at(0.0f, 1), instance_at(0.5f, 2)};
    uint64_t tick = 0;
    /* three rounds bring each snapshot to its size */
    for (uint64_t warm = 1; warm <= 3; warm++) {
        CHECK_EQ(motech_world_publish(world, things, 2, warm), MOTECH_OK);
        CHECK_EQ(motech_world_latch(world, &tick), MOTECH_OK);
    }
    const size_t loaded = g_allocations;
    for (size_t c = 0; c < sizeof counts / sizeof counts[0]; c++) {
        device.views = 0;
        device.draws = 0;
        CHECK_EQ(motech_world_publish(world, things, 2, 4 + c), MOTECH_OK);
        CHECK_EQ(motech_world_latch(world, &tick), MOTECH_OK);
        CHECK_EQ(tick, (uint64_t)(4 + c));
        CHECK_EQ(motech_world_draw(world, views, counts[c], 1.0f), MOTECH_OK);
        CHECK_EQ(device.views, (uint32_t)counts[c]);
        /* the same picture in each view: two chunks and two instances */
        CHECK_EQ(device.draws, (uint64_t)counts[c] * (CHUNKS + 2));
        CHECK_EQ(device.uploads, 1u);
        CHECK_EQ(device.recolors, 0u);
    }
    CHECK_EQ(g_allocations, loaded);
    CHECK_EQ(device.kept[0].mesh, (uint32_t)MESH);
    CHECK_EQ(device.kept[1].light_words, 2u);
    CHECK_EQ(device.kept[CHUNKS].mesh, (uint32_t)INSTANCE_MESH);
    CHECK_EQ(device.kept[CHUNKS].tag, 1u);
    CHECK(device.kept[CHUNKS].lights == nullptr);
    motech_world_destroy(world);
    CHECK_EQ(g_live, 0u);
}

static void a_view_sees_its_groups_and_its_frustum(void) {
    static Level level;
    Device device;
    MoTechWorld *world = world_of(&level, &device);
    MoTechWorldView view = view_of(0);
    const uint32_t only_high[] = {0, 1u << (HIGH_GROUP % 32)};
    view.groups = only_high;
    CHECK_EQ(motech_world_draw(world, &view, 1, 0.0f), MOTECH_OK);
    CHECK_EQ(device.draws, 1u);
    CHECK_EQ(device.kept[0].material, 0u);
    /* moved 1.5 to the left, the quads at 0 to 1 stay in view and the one at -1 to 0 leaves it */
    view = view_of(0);
    view.world_to_clip[12] = -1.5f;
    CHECK_EQ(motech_world_draw(world, &view, 1, 0.0f), MOTECH_OK);
    CHECK_EQ(device.draws_in_view, 1u);
    CHECK_EQ(device.kept[0].material, 1u);
    /* behind the near side and past the far side nothing is drawn */
    const float depths[] = {-0.75f, 0.75f};
    for (size_t i = 0; i < 2; i++) {
        view = view_of(0);
        view.world_to_clip[14] = depths[i];
        CHECK_EQ(motech_world_draw(world, &view, 1, 0.0f), MOTECH_OK);
        CHECK_EQ(device.draws_in_view, 0u);
    }
    /* an instance out of view is left out, one that reaches in is drawn */
    const MoTechWorldInstance things[] = {instance_at(3.0f, 1), instance_at(1.05f, 2)};
    uint64_t tick = 0;
    CHECK_EQ(motech_world_publish(world, things, 2, 1), MOTECH_OK);
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_OK);
    view = view_of(0);
    CHECK_EQ(motech_world_draw(world, &view, 1, 0.0f), MOTECH_OK);
    CHECK_EQ(device.draws_in_view, (uint64_t)CHUNKS + 1);
    CHECK_EQ(device.kept[CHUNKS].tag, 2u);
    motech_world_destroy(world);
}

static void a_snapshot_is_whole_and_blends_two_ticks(void) {
    static Level level;
    Device device;
    MoTechWorld *world = world_of(&level, &device);
    const MoTechWorldView view = view_of(0);
    uint64_t tick = 99;
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(tick, 99u);
    MoTechWorldInstance moving = instance_at(0.5f, 1);
    moving.before = motech_mat4_translation((MoTechVec3){0.0f, 0.0f, 0.5f});
    CHECK_EQ(motech_world_publish(world, &moving, 1, 1), MOTECH_OK);
    CHECK_EQ(motech_world_publish(world, &moving, 1, 2), MOTECH_OK);
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_OK);
    CHECK_EQ(tick, 2u);
    /* a publish after the latch leaves the picture as it was */
    CHECK_EQ(motech_world_publish(world, nullptr, 0, 3), MOTECH_OK);
    CHECK_EQ(motech_world_draw(world, &view, 1, 0.5f), MOTECH_OK);
    CHECK_EQ(device.draws_in_view, (uint64_t)CHUNKS + 1);
    CHECK_NEAR(device.kept[CHUNKS].model.m[12], 0.25, 1e-6);
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_OK);
    CHECK_EQ(tick, 3u);
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_OK);
    CHECK_EQ(tick, 3u);
    CHECK_EQ(motech_world_draw(world, &view, 1, 0.5f), MOTECH_OK);
    CHECK_EQ(device.draws_in_view, (uint64_t)CHUNKS);
    moving.jump = 1;
    CHECK_EQ(motech_world_publish(world, &moving, 1, 4), MOTECH_OK);
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_OK);
    CHECK_EQ(motech_world_draw(world, &view, 1, 0.0f), MOTECH_OK);
    CHECK_NEAR(device.kept[CHUNKS].model.m[12], 0.5, 0.0);
    motech_world_destroy(world);
    CHECK_EQ(g_live, 0u);
}

/* Two bones that moved from x 0 to x 0.5 and from x 1 to x 3, with lights that tell each other. */
static MoTechWorldInstance skinned_instance(void) {
    MoTechWorldInstance thing = instance_at(0.0f, 5);
    thing.bone_count = 2;
    for (uint32_t i = 0; i < 2; i++) {
        MoTechWorldBone *bone = &thing.bones[i];
        bone->before = motech_mat4_translation((MoTechVec3){(float)i, 0.0f, 0.0f});
        bone->now = motech_mat4_translation((MoTechVec3){i == 0 ? 0.5f : 3.0f, 0.0f, 0.0f});
        bone->directions[2] = (MoTechVec3){1.0f, 2.0f, 3.0f + (float)i};
    }
    thing.light_colors[1] = (MoTechVec3){4.0f, 5.0f, 6.0f};
    thing.ambient = (MoTechVec3){7.0f, 8.0f, 9.0f};
    thing.most = 0.5f;
    return thing;
}

/* The one draw of a thing in a world of its own, `alpha` of the way between its ticks. */
static MoTechWorldDraw drawn_alone(MoTechWorld *world, Device *device,
                                   const MoTechWorldInstance *thing, float alpha) {
    const MoTechWorldView view = view_of(0);
    uint64_t tick = 0;
    CHECK_EQ(motech_world_publish(world, thing, 1, 1), MOTECH_OK);
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_OK);
    CHECK_EQ(motech_world_draw(world, &view, 1, alpha), MOTECH_OK);
    CHECK_EQ(device->draws_in_view, 1u);
    return device->kept[0];
}

/* A world of no pieces, which makes no mesh. */
static MoTechWorld *bare_world(Device *device) {
    static const MoTechWorldLevel none = {.table = MOTECH_TABLE_HEADER(MoTechWorldLevel),
                                          .instance_room = 1};
    *device = (Device){.handle = MESH};
    const MoTechWorldDevice table = device_table(device);
    MoTechWorld *world = nullptr;
    CHECK_EQ(motech_world_create(&none, &table, &world), MOTECH_OK);
    return world;
}

/* Each bone blends as the pose does, a jump shows the new ones, and no bones give no skin. */
static void bones_blend_two_ticks(void) {
    Device device;
    MoTechWorld *world = bare_world(&device);
    MoTechWorldInstance thing = skinned_instance();
    CHECK(drawn_alone(world, &device, &thing, 0.5f).skin != nullptr);
    CHECK_EQ(device.skin.bone_count, 2u);
    CHECK_NEAR(device.skin.bones[0].to_model[12], 0.25, 1e-6);
    CHECK_NEAR(device.skin.bones[1].to_model[12], 2.0, 1e-6);
    CHECK_NEAR(device.skin.bones[1].to_model[15], 1.0, 0.0);
    CHECK_NEAR(device.skin.bones[1].directions[2][2], 4.0, 0.0);
    CHECK_NEAR(device.skin.light_colors[1][2], 6.0, 0.0);
    CHECK_NEAR(device.skin.ambient[1], 8.0, 0.0);
    CHECK_NEAR(device.skin.most, 0.5, 0.0);
    thing.jump = 1;
    CHECK(drawn_alone(world, &device, &thing, 0.5f).skin != nullptr);
    CHECK_NEAR(device.skin.bones[0].to_model[12], 0.5, 0.0);
    CHECK_NEAR(device.skin.bones[1].to_model[12], 3.0, 0.0);
    thing.bone_count = 0;
    CHECK(drawn_alone(world, &device, &thing, 0.5f).skin == nullptr);
    motech_world_destroy(world);
    CHECK_EQ(g_live, 0u);
}

/* Notes the address and a value of the skin of each draw. */
typedef struct SkinLog {
    const MoTechGpuSkin *skins[8];
    float moved[8];
    size_t count;
} SkinLog;

static int log_draw(void *self, const MoTechWorldDraw *range) {
    SkinLog *log = (SkinLog *)self;
    CHECK(log->count < 8 && range->skin != nullptr);
    log->skins[log->count % 8] = range->skin;
    log->moved[log->count % 8] = range->skin ? range->skin->bones[0].to_model[12] : 0.0f;
    log->count++;
    return MOTECH_OK;
}
static int log_view(void *, size_t, const MoTechWorldView *) {
    return MOTECH_OK;
}

/* All views and all calls with one alpha get one skin at one address, which stays as it is while
 * the game publishes on. Another alpha or a newer tick poses it anew. */
static void views_share_one_pose(void) {
    SkinLog log = {.count = 0};
    const MoTechWorldLevel none = {.table = MOTECH_TABLE_HEADER(MoTechWorldLevel)};
    const MoTechWorldDevice table = {.table = MOTECH_TABLE_HEADER(MoTechWorldDevice),
                                     .self = &log,
                                     .create_mesh = create_mesh,
                                     .recolor = recolor,
                                     .begin_view = log_view,
                                     .draw = log_draw,
                                     .destroy_mesh = destroy_mesh};
    MoTechWorld *world = nullptr;
    CHECK_EQ(motech_world_create(&none, &table, &world), MOTECH_OK);
    MoTechWorldView views[3] = {view_of(0), view_of(1), view_of(2)};
    views[0].world_to_clip[12] = -9.0f; /* sees nothing, so the second view is the first to draw */
    MoTechWorldInstance thing = skinned_instance();
    uint64_t tick = 0;
    CHECK_EQ(motech_world_publish(world, &thing, 1, 1), MOTECH_OK);
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_OK);
    CHECK_EQ(motech_world_draw(world, views, 3, 0.5f), MOTECH_OK);
    thing.bones[0].now.m[12] = 0.25f;
    thing.bones[0].before.m[12] = 0.25f;
    CHECK_EQ(motech_world_publish(world, &thing, 1, 2), MOTECH_OK);
    CHECK_EQ(motech_world_publish(world, &thing, 1, 3), MOTECH_OK);
    CHECK_EQ(motech_world_draw(world, &views[1], 1, 0.5f), MOTECH_OK);
    CHECK_EQ(log.count, (size_t)3);
    for (size_t i = 0; i < 3; i++) {
        CHECK(log.skins[i] == log.skins[0]);
        CHECK_NEAR(log.moved[i], 0.25, 1e-6);
        CHECK_NEAR(log.skins[i]->bones[1].to_model[12], 2.0, 1e-6);
    }
    CHECK_EQ(motech_world_draw(world, &views[1], 1, 1.0f), MOTECH_OK);
    CHECK_NEAR(log.moved[3], 0.5, 0.0);
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_OK);
    CHECK_EQ(tick, 3u);
    CHECK_EQ(motech_world_draw(world, &views[1], 1, 1.0f), MOTECH_OK);
    CHECK_NEAR(log.moved[4], 0.25, 0.0);
    motech_world_destroy(world);
    CHECK_EQ(g_live, 0u);
}

/* A bone that is counted must be whole, and one past the count is never read. */
static void broken_bones_are_refused(void) {
    Device device;
    MoTechWorld *world = bare_world(&device);
    MoTechWorldInstance thing = skinned_instance();
    float *const fields[] = {&thing.bones[0].now.m[12],
                             &thing.bones[1].before.m[5],
                             &thing.bones[1].now.m[3],
                             &thing.bones[1].directions[2].z,
                             &thing.light_colors[2].x,
                             &thing.ambient.y,
                             &thing.most};
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        const float good = *fields[i];
        *fields[i] = (float)NAN;
        CHECK_EQ(motech_world_publish(world, &thing, 1, 1), MOTECH_ERR_INVALID);
        *fields[i] = (float)INFINITY;
        CHECK_EQ(motech_world_publish(world, &thing, 1, 1), MOTECH_ERR_INVALID);
        *fields[i] = good;
    }
    thing.bone_count = MOTECH_GPU_BONES + 1;
    CHECK_EQ(motech_world_publish(world, &thing, 1, 1), MOTECH_ERR_INVALID);
    thing.bone_count = 2;
    thing.bones[1].now.m[3] = 1.0f;
    CHECK_EQ(motech_world_publish(world, &thing, 1, 1), MOTECH_ERR_INVALID);
    thing.bone_count = 1;
    CHECK_EQ(motech_world_publish(world, &thing, 1, 1), MOTECH_OK);
    motech_world_destroy(world);
}

/* A level without pieces makes no mesh and still draws what moves. */
static void a_world_without_pieces_holds_things_alone(void) {
    Device device;
    const size_t before = g_allocations;
    MoTechWorld *world = bare_world(&device);
    const size_t needed = g_allocations - before;
    CHECK_EQ(device.uploads, 0u);
    CHECK_EQ(motech_world_chunk_count(world), (size_t)0);
    CHECK(motech_world_chunk(world, 0) == nullptr);
    const float rgba[4] = {0};
    CHECK_EQ(motech_world_color(world, 0, rgba, 1), MOTECH_ERR_NOT_FOUND);
    const MoTechWorldInstance thing = instance_at(0.0f, 3);
    const MoTechWorldDraw range = drawn_alone(world, &device, &thing, 1.0f);
    CHECK_EQ(range.mesh, (uint32_t)INSTANCE_MESH);
    CHECK_EQ(range.tag, 3u);
    motech_world_destroy(world);
    CHECK_EQ(device.destroys, 0u);
    CHECK_EQ(g_live, 0u);

    static Level level;
    level_of(&level);
    const MoTechWorldDevice table = device_table(&device);
    world = nullptr;
    level.level.group_count = 0;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_INVALID);
    level.level.piece_count = 0;
    level.level.pieces = nullptr;
    level.level.instance_room = 1;
    for (size_t i = 1; i <= needed; i++) {
        g_fail_at = g_allocations + i;
        CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_NOMEM);
        CHECK_EQ(g_live, 0u);
    }
    g_fail_at = 0;
    level.level.group_count = 1;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_INVALID);
    CHECK(world == nullptr);
    CHECK_EQ(device.uploads, 0u);
}

static void a_recolor_piece_takes_new_colors(void) {
    static Level level;
    Device device;
    MoTechWorld *world = world_of(&level, &device);
    float rgba[QUAD_INDICES * 4] = {0};
    const size_t loaded = g_allocations;
    CHECK_EQ(motech_world_color(world, 1, rgba, QUAD_INDICES), MOTECH_OK);
    CHECK_EQ(g_allocations, loaded);
    CHECK_EQ(device.recolors, 1u);
    CHECK_EQ(device.recolor_first, (uint32_t)(2 * QUAD_VERTICES));
    CHECK_EQ(device.recolor_count, (uint32_t)QUAD_INDICES);
    CHECK_EQ(motech_world_color(world, 0, rgba, QUAD_INDICES), MOTECH_ERR_READONLY);
    CHECK_EQ(motech_world_color(world, PIECES, rgba, QUAD_INDICES), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_world_color(world, 1, rgba, QUAD_VERTICES), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_world_color(world, 1, nullptr, QUAD_INDICES), MOTECH_ERR_INVALID);
    rgba[3] = 2.0f;
    CHECK_EQ(motech_world_color(world, 1, rgba, QUAD_INDICES), MOTECH_ERR_INVALID);
    rgba[3] = (float)NAN;
    CHECK_EQ(motech_world_color(world, 1, rgba, QUAD_INDICES), MOTECH_ERR_INVALID);
    CHECK_EQ(device.recolors, 1u);
    motech_world_destroy(world);
}

static void broken_calls_change_nothing(void) {
    static Level level;
    Device device;
    MoTechWorld *world = world_of(&level, &device);
    MoTechWorldView view = view_of(0);
    uint64_t tick = 0;
    CHECK_EQ(motech_world_draw(world, &view, 1, 1.5f), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_world_draw(world, &view, 1, (float)NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_world_draw(world, nullptr, 1, 0.0f), MOTECH_ERR_INVALID);
    view.world_to_clip[0] = (float)INFINITY;
    CHECK_EQ(motech_world_draw(world, &view, 1, 0.0f), MOTECH_ERR_INVALID);
    CHECK_EQ(device.views, 0u);
    MoTechWorldInstance broken = instance_at(0.0f, 1);
    broken.mesh = 0;
    CHECK_EQ(motech_world_publish(world, &broken, 1, 1), MOTECH_ERR_INVALID);
    broken = instance_at(0.0f, 1);
    broken.now.m[3] = 1.0f;
    CHECK_EQ(motech_world_publish(world, &broken, 1, 1), MOTECH_ERR_INVALID);
    broken = instance_at(0.0f, 1);
    broken.radius = -1.0f;
    CHECK_EQ(motech_world_publish(world, &broken, 1, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_world_publish(world, nullptr, 1, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_ERR_NOT_FOUND);
    broken = instance_at(0.0f, 1);
    g_fail_at = g_allocations + 1;
    CHECK_EQ(motech_world_publish(world, &broken, 1, 1), MOTECH_ERR_NOMEM);
    g_fail_at = 0;
    CHECK_EQ(motech_world_latch(world, &tick), MOTECH_ERR_NOT_FOUND);
    device.draw_status = MOTECH_ERR_IO;
    view = view_of(0);
    CHECK_EQ(motech_world_draw(world, &view, 1, 0.0f), MOTECH_ERR_IO);
    CHECK_EQ(device.draws, 1u);
    motech_world_destroy(world);
    motech_world_destroy(nullptr);
    CHECK_EQ(g_live, 0u);
}

static void create_refuses_and_leaves_nothing(void) {
    static Level level;
    level_of(&level);
    level.level.instance_room = 2;
    Device device = {.handle = MESH};
    MoTechWorldDevice table = device_table(&device);
    MoTechWorld *world = nullptr;
    /* every allocation of the load fails once */
    const size_t before = g_allocations;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_OK);
    const size_t needed = g_allocations - before;
    motech_world_destroy(world);
    world = nullptr;
    for (size_t i = 1; i <= needed; i++) {
        g_fail_at = g_allocations + i;
        CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_NOMEM);
        CHECK(world == nullptr);
        CHECK_EQ(g_live, 0u);
    }
    g_fail_at = 0;
    device.upload_status = MOTECH_ERR_IO;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_IO);
    device.upload_status = MOTECH_OK;
    device.handle = 0;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_CONTRACT);
    device.handle = MESH;
    table.draw = nullptr;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_CONTRACT);
    table = device_table(&device);
    level.pieces[0].group = GROUPS;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_INVALID);
    level.pieces[0].group = 0;
    level.quads[0].indices[0] = QUAD_INDICES;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_INVALID);
    level.quads[0].indices[0] = 0;
    level.quads[0].vertices[0].u = (float)NAN;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_INVALID);
    level.quads[0].vertices[0].u = 0.0f;
    level.level.piece_count = 0;
    CHECK_EQ(motech_world_create(&level.level, &table, &world), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_world_create(nullptr, &table, &world), MOTECH_ERR_INVALID);
    CHECK(world == nullptr);
    CHECK_EQ(g_live, 0u);
}

int main(void) {
    test_begin();
    chunks_are_welded_sorted_and_lit();
    chunks_know_their_faces();
    any_number_of_views_costs_one_upload();
    a_view_sees_its_groups_and_its_frustum();
    a_snapshot_is_whole_and_blends_two_ticks();
    bones_blend_two_ticks();
    views_share_one_pose();
    broken_bones_are_refused();
    a_world_without_pieces_holds_things_alone();
    a_recolor_piece_takes_new_colors();
    broken_calls_change_nothing();
    create_refuses_and_leaves_nothing();
    return test_finish();
}
