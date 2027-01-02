#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bench.h"
#include "motech/viewport.h"
#include "motech/world.h"
#include "null_gl.h"

/*
 * One arena in 1, 4, 16 and 64 views that split one picture of a fixed size, so the pixels stay the
 * same and only the number of views grows. Each view sees the whole arena: static chunks and
 * characters whose parts follow three bones. It records 238 passes with 290 draws of 768 vertices,
 * the shape of a busy view of a phone. World walks the views, and a recorder turns its draws into
 * one list as a title does. The world loads measure the walk alone, the gl loads add the recorder
 * and the GL device on a driver that does nothing, and the soft loads draw every pixel on the
 * software device. The digest of a soft load covers the pixels, so two commits with one digest draw
 * the same picture.
 */

enum : uint32_t {
    VIEWS_MOST = 64,
    SIDE = 9, /* tiles of the arena side by side */
    FLOORS = SIDE * SIDE,
    CHUNKS = 2 * FLOORS, /* each tile has a floor and a panel that stands on it */
    CHARACTERS = 16,
    PARTS = 8,
    THINGS = CHARACTERS * PARTS,
    DRAWS = CHUNKS + THINGS, /* of a view */
    PASSES = 238,            /* of a view */
    ACROSS = 16,
    DOWN = 8,
    PATCH_VERTICES = (ACROSS + 1) * (DOWN + 1),
    PATCH_INDICES = ACROSS * DOWN * 6,
    MATERIALS = 8,
    LOOKS = MATERIALS + 4, /* the characters share four textures */
    TEXTURE_SIDE = 64,
    TARGET = 1,
    FIRST_TEXTURE = 2,
    LEVEL_MESH = 1,
    PART_MESH = 2,
    WORLD_ALONE = 1u << 16u, /* of a variant: no device */
    SOFTWARE = 1u << 17u,    /* of a variant: the software device */
    VIEW_BITS = 0xffffu
};
enum { MOVE_X = 12, MOVE_Y = 13, MOVE_Z = 14, MATRIX_SIDE = 4 }; /* cells of a matrix */

constexpr float TILE = 4.0f;
constexpr float PANEL = 1.5f;
constexpr float HALF_ARENA = 0.5f * TILE * (float)SIDE;
constexpr float TAU = 6.2831853f;

typedef struct Nview {
    uint32_t variant;
    uint32_t views;
    MoTechGpuGl *gl; /* one of the two is set, or none for the world alone */
    MoTechGpuSoft *soft;
    const MoTechGpuApi *api;
    MoTechWorld *world;
    MoTechViewportCell cells[VIEWS_MOST];
    MoTechWorldView eyes[VIEWS_MOST];
    MoTechMat4 cameras[VIEWS_MOST]; /* from the world to the cell of the view on the target */
    MoTechWorldInstance things[THINGS];
    MoTechGpuPlacement places[(size_t)VIEWS_MOST * DRAWS];
    MoTechGpuSkin skins[(size_t)VIEWS_MOST * THINGS];
    MoTechGpuDraw draws[(size_t)VIEWS_MOST * DRAWS];
    MoTechGpuCommand passes[(size_t)VIEWS_MOST * PASSES + 1];
    size_t draw_count, skin_count, pass_count;
    size_t view;         /* that the recorder is in */
    uint32_t in_view;    /* the draws of it so far */
    NullGlCounts counts; /* of the last step */
    uint64_t digest;
    uint32_t pixels[(size_t)NULL_GL_WIDTH * NULL_GL_HEIGHT];
} Nview;

static bool replay(const Nview *n, const MoTechGpuCommand *commands, size_t count) {
    const MoTechGpuList list = {
        .table = MOTECH_TABLE_HEADER(MoTechGpuList), .commands = commands, .command_count = count};
    return n->api->replay(n->api->self, &list) == MOTECH_OK;
}

/* The device of the title under World. */

static int make_level_mesh(void *self, const MoTechWorldMesh *mesh, uint32_t *out) {
    const Nview *n = self;
    *out = LEVEL_MESH;
    if (!n->api) {
        return MOTECH_OK;
    }
    MoTechGpuVertex *vertices = calloc(mesh->vertex_count, sizeof *vertices);
    if (!vertices) {
        return MOTECH_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < mesh->vertex_count; i++) {
        const MoTechSceneVertex *v = &mesh->vertices[i];
        vertices[i] = (MoTechGpuVertex){.x = v->position.x,
                                        .y = v->position.y,
                                        .z = v->position.z,
                                        .w = 1.0f,
                                        .s = v->u,
                                        .t = v->v,
                                        .q = 1.0f,
                                        .r = v->color[0],
                                        .g = v->color[1],
                                        .b = v->color[2],
                                        .a = 1.0f,
                                        .fog = 1.0f};
    }
    const MoTechGpuCommand make = {.kind = MOTECH_GPU_CREATE_MESH,
                                   .as.mesh = {.mesh = LEVEL_MESH,
                                               .vertices = vertices,
                                               .indices = mesh->indices,
                                               .vertex_count = mesh->vertex_count,
                                               .index_count = mesh->index_count}};
    const bool good = replay(n, &make, 1);
    free(vertices);
    return good ? MOTECH_OK : MOTECH_ERR_IO;
}

static int recolor(void *, uint32_t, uint32_t, const float *, uint32_t) {
    return MOTECH_OK;
}

static int begin_view(void *self, size_t index, const MoTechWorldView *) {
    Nview *n = self;
    n->view = index;
    n->in_view = 0;
    return MOTECH_OK;
}

static MoTechGpuPipeline pipeline_of(const MoTechViewportPixels *box, uint32_t look,
                                     const MoTechGpuPlacement *placement) {
    return (MoTechGpuPipeline){
        .space = MOTECH_GPU_SPACE_CLIP,
        .one = 1.0f,
        .blend = {.source_scale = 1.0f},
        .depth_test = 1,
        .depth_compare = MOTECH_GPU_COMPARE_GREATER_EQUAL,
        .depth_write = 1,
        .color_mask = 15,
        .textured = 1,
        .sampler = {.texture = FIRST_TEXTURE + look, .linear = 1, .uv_scale = 1.0f},
        .scissor = {box->px_x, box->px_y, box->px_w, box->px_h},
        .placement = placement};
}

/** Adds a draw to the open pass, or opens one when the share of the draws so far asks for it. */
static void add_to_pass(Nview *n, const MoTechGpuDraw *draw) {
    const uint32_t at = n->in_view++;
    if (at == 0 || at * PASSES / DRAWS != (at - 1) * PASSES / DRAWS) {
        const bool first = n->pass_count == 0;
        n->passes[n->pass_count++] = (MoTechGpuCommand){.kind = MOTECH_GPU_PASS,
                                                        .as.pass = {.color = TARGET,
                                                                    .depth = TARGET,
                                                                    .clears_color = first,
                                                                    .clears_depth = first,
                                                                    .draws = draw}};
    }
    n->passes[n->pass_count - 1].as.pass.draw_count++;
}

static int record(void *self, const MoTechWorldDraw *draw) {
    Nview *n = self;
    const size_t at = n->draw_count++;
    if (!n->api) {
        return MOTECH_OK;
    }
    MoTechGpuPlacement *place = &n->places[at];
    const MoTechMat4 to_clip = motech_mat4_mul(&n->cameras[n->view], &draw->model);
    *place = (MoTechGpuPlacement){.mesh = draw->mesh, .color = {1.0f, 1.0f, 1.0f, 1.0f}};
    memcpy(place->to_clip, to_clip.m, sizeof place->to_clip);
    if (draw->skin) {
        /* World lends the skin for this call alone */
        MoTechGpuSkin *kept = &n->skins[n->skin_count++];
        *kept = *draw->skin;
        place->skin = kept;
    }
    n->draws[at] =
        (MoTechGpuDraw){.pipeline = pipeline_of(&n->cells[n->view].scissor, draw->material, place),
                        .first_vertex = draw->first_index,
                        .vertex_count = draw->index_count};
    add_to_pass(n, &n->draws[at]);
    return MOTECH_OK;
}

static void drop_level_mesh(void *, uint32_t) {
}

/* The arena. */

/** Lists the triangles of a patch of ACROSS by DOWN cells. */
static void patch_indices(uint32_t *indices) {
    static const uint32_t corners[6][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}};
    for (uint32_t i = 0; i < PATCH_INDICES; i++) {
        const uint32_t cell = i / 6;
        const uint32_t column = cell % ACROSS + corners[i % 6][0];
        const uint32_t row = cell / ACROSS + corners[i % 6][1];
        indices[i] = row * (ACROSS + 1) + column;
    }
}

/** The corners of a tile of the floor, or of the panel that stands on it. */
static void patch_vertices(MoTechSceneVertex *out, uint32_t tile, bool panel) {
    const float left = (float)(tile % SIDE) * TILE - HALF_ARENA;
    const float back = (float)(tile / SIDE) * TILE - HALF_ARENA;
    for (uint32_t i = 0; i < PATCH_VERTICES; i++) {
        const float u = (float)(i % (ACROSS + 1)) / (float)ACROSS;
        const float v = (float)(i / (ACROSS + 1)) / (float)DOWN;
        const MoTechVec3 floor = {left + u * TILE, 0.0f, back + v * TILE};
        const MoTechVec3 wall = {left + (0.3f + 0.4f * u) * TILE, v * PANEL, back + 0.5f * TILE};
        out[i] =
            (MoTechSceneVertex){.position = panel ? wall : floor,
                                .normal = panel ? (MoTechVec3){0, 0, 1} : (MoTechVec3){0, 1, 0},
                                .u = u,
                                .v = v,
                                .color = {1.0f, 0.5f + 0.5f * u, 0.5f + 0.5f * v, 1.0f}};
    }
}

typedef struct Arena {
    MoTechSceneVertex vertices[CHUNKS][PATCH_VERTICES];
    uint32_t indices[PATCH_INDICES];
    MoTechWorldPiece pieces[CHUNKS];
} Arena;

static bool make_world(Nview *n) {
    Arena *arena = calloc(1, sizeof *arena);
    if (!arena) {
        return false;
    }
    patch_indices(arena->indices);
    for (uint32_t i = 0; i < CHUNKS; i++) {
        patch_vertices(arena->vertices[i], i / 2, i % 2 != 0);
        arena->pieces[i] = (MoTechWorldPiece){.vertices = arena->vertices[i],
                                              .indices = arena->indices,
                                              .vertex_count = PATCH_VERTICES,
                                              .index_count = PATCH_INDICES,
                                              .material = i % MATERIALS,
                                              .group = i};
    }
    const MoTechWorldLevel level = {.table = MOTECH_TABLE_HEADER(MoTechWorldLevel),
                                    .pieces = arena->pieces,
                                    .piece_count = CHUNKS,
                                    .group_count = CHUNKS,
                                    .instance_room = THINGS};
    const MoTechWorldDevice device = {.table = MOTECH_TABLE_HEADER(MoTechWorldDevice),
                                      .self = n,
                                      .create_mesh = make_level_mesh,
                                      .recolor = recolor,
                                      .begin_view = begin_view,
                                      .draw = record,
                                      .destroy_mesh = drop_level_mesh};
    const bool good = motech_world_create(&level, &device, &n->world) == MOTECH_OK;
    free(arena);
    return good;
}

/** Makes the target and the textures. */
static bool make_surfaces(const Nview *n) {
    uint32_t texels[TEXTURE_SIDE * TEXTURE_SIDE];
    uint32_t seed = 3;
    const MoTechGpuCommand target = {.kind = MOTECH_GPU_CREATE_TARGET,
                                     .as.target = {TARGET, NULL_GL_WIDTH, NULL_GL_HEIGHT, 1}};
    bool good = replay(n, &target, 1);
    for (uint32_t i = 0; good && i < LOOKS; i++) {
        for (uint32_t t = 0; t < TEXTURE_SIDE * TEXTURE_SIDE; t++) {
            texels[t] = bench_next(&seed) | 0xff000000u;
        }
        const MoTechGpuCommand commands[] = {
            {.kind = MOTECH_GPU_CREATE_TEXTURE,
             .as.texture = {FIRST_TEXTURE + i, TEXTURE_SIDE, TEXTURE_SIDE, 1}},
            {.kind = MOTECH_GPU_UPLOAD_TEXTURE,
             .as.upload = {.name = FIRST_TEXTURE + i,
                           .rect = {0, 0, TEXTURE_SIDE, TEXTURE_SIDE},
                           .pixels = texels,
                           .pixel_count = TEXTURE_SIDE * TEXTURE_SIDE}}};
        good = replay(n, commands, 2);
    }
    return good;
}

/** Makes the mesh of a part: a tube whose thirds follow three bones. */
static bool make_part(const Nview *n) {
    MoTechGpuVertex vertices[PATCH_VERTICES];
    MoTechGpuSkinVertex skin[PATCH_VERTICES];
    uint32_t indices[PATCH_INDICES];
    patch_indices(indices);
    for (uint32_t i = 0; i < PATCH_VERTICES; i++) {
        const float turn = (float)(i % (ACROSS + 1)) / (float)ACROSS * TAU;
        const uint32_t ring = i / (ACROSS + 1);
        vertices[i] = (MoTechGpuVertex){.x = 0.15f * cosf(turn),
                                        .y = (float)ring * 0.08f,
                                        .z = 0.15f * sinf(turn),
                                        .w = 1.0f,
                                        .s = turn,
                                        .t = (float)ring,
                                        .q = 1.0f,
                                        .r = 1.0f,
                                        .g = 1.0f,
                                        .b = 1.0f,
                                        .a = 1.0f,
                                        .fog = 1.0f};
        skin[i] = (MoTechGpuSkinVertex){.normal = {cosf(turn), 0.0f, sinf(turn)},
                                        .bone = ring * MOTECH_GPU_BONES / (DOWN + 1)};
    }
    const MoTechGpuCommand part = {.kind = MOTECH_GPU_CREATE_MESH,
                                   .as.mesh = {.mesh = PART_MESH,
                                               .vertices = vertices,
                                               .indices = indices,
                                               .vertex_count = PATCH_VERTICES,
                                               .index_count = PATCH_INDICES,
                                               .skin = skin}};
    return replay(n, &part, 1);
}

/** The matrix of a camera on a ring around the arena that looks at its middle. */
static MoTechMat4 camera_of(float turn, float aspect) {
    constexpr float NEAREST = 1.0f;
    constexpr float FARTHEST = 100.0f;
    constexpr float RING = 42.0f;
    constexpr float SCALE = 1.3f; /* one over the tangent of half the smaller angle of view */
    const MoTechVec3 eye = {RING * sinf(turn), 16.0f, RING * cosf(turn)};
    const MoTechVec3 ahead = motech_vec3_normalize(motech_vec3_scale(eye, -1.0f));
    const MoTechVec3 right = motech_vec3_normalize(motech_vec3_cross(ahead, (MoTechVec3){0, 1, 0}));
    const MoTechVec3 up = motech_vec3_cross(right, ahead);
    const float depth = FARTHEST / (FARTHEST - NEAREST);
    const MoTechVec3 rows[MATRIX_SIDE] = {
        motech_vec3_scale(right, aspect > 1.0f ? SCALE / aspect : SCALE),
        motech_vec3_scale(up, aspect > 1.0f ? SCALE : SCALE * aspect),
        motech_vec3_scale(ahead, depth), ahead};
    MoTechMat4 out = {0};
    for (size_t row = 0; row < MATRIX_SIDE; row++) {
        out.m[row] = rows[row].x;
        out.m[MATRIX_SIDE + row] = rows[row].y;
        out.m[2 * MATRIX_SIDE + row] = rows[row].z;
        out.m[3 * MATRIX_SIDE + row] = -motech_vec3_dot(rows[row], eye);
    }
    out.m[MOVE_Z] -= depth * NEAREST;
    return out;
}

/** Cuts the picture into its views and gives each a camera. */
static bool make_views(Nview *n) {
    const MoTechViewportGridSpec spec = {
        .area = {0, 0, NULL_GL_WIDTH, NULL_GL_HEIGHT}, .count = n->views, .cell_aspect = 1.0f};
    MoTechViewportGridLayout layout;
    if (motech_viewport_grid_plan(&spec, &layout) != MOTECH_OK ||
        motech_viewport_grid_fill(&layout, n->cells, n->views) != MOTECH_OK) {
        return false;
    }
    for (uint32_t i = 0; i < n->views; i++) {
        const MoTechViewportPixels box = n->cells[i].scissor;
        const MoTechMat4 camera =
            camera_of((float)i / (float)n->views * TAU, (float)box.px_w / (float)box.px_h);
        n->eyes[i].tag = i;
        memcpy(n->eyes[i].world_to_clip, camera.m, sizeof n->eyes[i].world_to_clip);
        /* the whole view shrinks into its cell, where +y is up. The last column goes with w. */
        const MoTechVec3 share = {(float)box.px_w / (float)NULL_GL_WIDTH,
                                  (float)box.px_h / (float)NULL_GL_HEIGHT, 1.0f};
        MoTechMat4 cell = motech_mat4_scaling(share);
        cell.m[MOVE_X] = 2.0f * (float)box.px_x / (float)NULL_GL_WIDTH + share.x - 1.0f;
        cell.m[MOVE_Y] = 1.0f - 2.0f * (float)box.px_y / (float)NULL_GL_HEIGHT - share.y;
        n->cameras[i] = motech_mat4_mul(&cell, &camera);
    }
    return true;
}

/** The pose of a part at a time in ticks. */
static MoTechMat4 part_pose(uint32_t who, uint32_t part, float at) {
    const float turn = ((float)who + at * 0.02f) / (float)CHARACTERS * TAU;
    const float ring = 4.0f + (float)(who % 4) * 3.0f;
    const MoTechMat4 body = motech_mat4_rotation_y(turn);
    const MoTechMat4 place = motech_mat4_translation((MoTechVec3){
        ring * sinf(turn) + (float)(part % 2) * 0.4f, (float)(part / 2) * 0.5f, ring * cosf(turn)});
    return motech_mat4_mul(&place, &body);
}

/** Moves the characters one tick on. */
static void move_things(Nview *n, uint32_t step) {
    const float before = (float)step;
    const float now = before + 1.0f;
    for (uint32_t i = 0; i < THINGS; i++) {
        const uint32_t who = i / PARTS;
        const uint32_t part = i % PARTS;
        MoTechWorldInstance *thing = &n->things[i];
        *thing = (MoTechWorldInstance){.mesh = PART_MESH,
                                       .index_count = PATCH_INDICES,
                                       .material = MATERIALS + who % (LOOKS - MATERIALS),
                                       .radius = 1.5f,
                                       .now = part_pose(who, part, now),
                                       .before = part_pose(who, part, before),
                                       .tag = i,
                                       .bone_count = MOTECH_GPU_BONES,
                                       .light_colors = {{0.6f, 0.6f, 0.5f}, {0.2f, 0.2f, 0.4f}},
                                       .ambient = {0.3f, 0.3f, 0.3f},
                                       .most = 1.0f};
        for (uint32_t b = 0; b < MOTECH_GPU_BONES; b++) {
            const float phase = (float)(b + part);
            thing->bones[b] = (MoTechWorldBone){
                .now = motech_mat4_rotation_y(0.3f * sinf(now * 0.1f + phase)),
                .before = motech_mat4_rotation_y(0.3f * sinf(before * 0.1f + phase)),
                .directions = {{0.6f, 0.8f, 0.0f}, {0.0f, 0.6f, 0.8f}}};
        }
    }
}

/* The loads. */

static void close_nview(void *state) {
    Nview *n = state;
    motech_world_destroy(n->world);
    motech_gpu_gl_destroy(n->gl);
    motech_gpu_soft_destroy(n->soft);
    free(n);
}

static bool make_device(Nview *n) {
    if ((n->variant & WORLD_ALONE) != 0) {
        return true;
    }
    if ((n->variant & SOFTWARE) != 0) {
        n->soft = motech_gpu_soft_create();
        n->api = motech_gpu_soft_api(n->soft);
    } else {
        const MoTechGlHost host = null_gl_host(MOTECH_GL_ES_30);
        char error[256] = {0};
        if (motech_gpu_gl_create(&host, &n->gl, error, sizeof error) == MOTECH_OK) {
            n->api = motech_gpu_gl_api(n->gl);
        }
    }
    return n->api && make_surfaces(n) && make_part(n);
}

static void *open_nview(const BenchLoad *load) {
    Nview *n = calloc(1, sizeof *n);
    if (!n) {
        return nullptr;
    }
    n->variant = load->variant;
    n->views = load->variant & VIEW_BITS;
    n->digest = BENCH_DIGEST;
    if (!make_views(n) || !make_device(n) || !make_world(n)) {
        close_nview(n);
        return nullptr;
    }
    return n;
}

/** Records one picture of all views. */
static bool record_picture(Nview *n, uint32_t step) {
    uint64_t tick = 0;
    n->draw_count = 0;
    n->skin_count = 0;
    n->pass_count = 0;
    move_things(n, step);
    return motech_world_publish(n->world, n->things, THINGS, step) == MOTECH_OK &&
           motech_world_latch(n->world, &tick) == MOTECH_OK &&
           motech_world_draw(n->world, n->eyes, n->views, 0.5f) == MOTECH_OK;
}

static void ignore(void *, int) {
}

static bool step_nview(void *state, uint32_t step) {
    constexpr size_t PIXELS = (size_t)NULL_GL_WIDTH * NULL_GL_HEIGHT;
    Nview *n = state;
    null_gl_reset();
    bool good = record_picture(n, step);
    size_t count = n->pass_count;
    if (n->soft) {
        n->passes[count++] =
            (MoTechGpuCommand){.kind = MOTECH_GPU_READBACK,
                               .as.readback = {.target = TARGET,
                                               .rect = {0, 0, NULL_GL_WIDTH, NULL_GL_HEIGHT},
                                               .pixels = n->pixels,
                                               .pixel_count = PIXELS,
                                               .done = ignore}};
    }
    if (good && n->api) {
        good = replay(n, n->passes, count);
    }
    if (n->soft) {
        n->digest = bench_mix_pixels(n->digest, n->pixels, PIXELS);
    }
    n->counts = null_gl_counts();
    n->digest = bench_mix(n->digest, &n->draw_count, sizeof n->draw_count);
    return good;
}

static bool finish_nview(void *state, BenchFacts *facts) {
    const Nview *n = state;
    *facts = (BenchFacts){.digest = n->digest,
                          .counters = {{"views", n->views},
                                       {"passes", n->pass_count},
                                       {"draws", n->draw_count},
                                       {"gl_calls", n->counts.calls},
                                       {"gl_state_changes", n->counts.state_changes},
                                       {"gl_texture_binds", n->counts.texture_binds},
                                       {"gl_uploads", n->counts.uploads},
                                       {"gl_buffer_bytes", n->counts.buffer_bytes}}};
    return true;
}

/** A load of one kind. Only the soft ones are past the time of a smoke run. */
#define LOAD(title, kind, view_count, step_count, round_count)                                     \
    {.name = (title),                                                                              \
     .threads = 1,                                                                                 \
     .steps = (step_count),                                                                        \
     .rounds = (round_count),                                                                      \
     .smoke_steps = (kind) == SOFTWARE ? 0 : 1,                                                    \
     .variant = (kind) | (view_count),                                                             \
     .open = open_nview,                                                                           \
     .step = step_nview,                                                                           \
     .finish = finish_nview,                                                                       \
     .close = close_nview}

static const BenchLoad LOADS[] = {LOAD("nview.world_1", WORLD_ALONE, 1, 50, 20),
                                  LOAD("nview.world_4", WORLD_ALONE, 4, 50, 20),
                                  LOAD("nview.world_16", WORLD_ALONE, 16, 50, 20),
                                  LOAD("nview.world_64", WORLD_ALONE, 64, 50, 20),
                                  LOAD("nview.gl_1", 0, 1, 20, 20),
                                  LOAD("nview.gl_4", 0, 4, 20, 20),
                                  LOAD("nview.gl_16", 0, 16, 20, 20),
                                  LOAD("nview.gl_64", 0, 64, 20, 20),
                                  LOAD("nview.soft_1", SOFTWARE, 1, 2, 5),
                                  LOAD("nview.soft_4", SOFTWARE, 4, 2, 5),
                                  LOAD("nview.soft_16", SOFTWARE, 16, 2, 5),
                                  LOAD("nview.soft_64", SOFTWARE, 64, 2, 5)};

const BenchGroup BENCH_NVIEW = {"nview", LOADS, sizeof LOADS / sizeof LOADS[0]};
