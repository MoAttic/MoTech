#ifndef MOTECH_TEST_GPU_CASES_H
#define MOTECH_TEST_GPU_CASES_H

#include "motech/conformance.h"

/* The sizes and rates that every GPU device is checked at. */

static const MoTechConformanceGpuSize GPU_SIZES[] = {
    {20000, 10984, 640, 448}, {1337, 777, 1337, 777}, {419, 1999, 419, 1999}};
static const uint32_t GPU_SHOW_RATES[] = {984, 37};
constexpr uint32_t GPU_LIST_RATE = 60;

enum { GPU_REGION_PIXELS = 4 };

static inline void gpu_region_done(void *user, int status) {
    *(int *)user = status;
}

/* Draws a row of four texels through a region clamp whose low end lies past its high end. Texels
 * left of the low end read the low end and the rest read the high end, on every device. Gives true
 * when the pixels say so. */
static inline bool gpu_inverted_region(const MoTechGpuApi *api) {
    static const uint32_t texels[GPU_REGION_PIXELS] = {0xff000010u, 0xff000020u, 0xff000030u,
                                                       0xff000040u};
    const uint32_t wanted[GPU_REGION_PIXELS] = {texels[2], texels[2], texels[0], texels[0]};
    uint32_t pixels[GPU_REGION_PIXELS] = {0};
    int status = MOTECH_ERR_IO;
    MoTechGpuVertex v[3] = {{.w = 1, .t = 0.5f, .q = 1, .a = 1},
                            {.x = 8, .w = 1, .s = 2, .t = 0.5f, .q = 1, .a = 1},
                            {.y = 2, .w = 1, .t = 0.5f, .q = 1, .a = 1}};
    MoTechGpuDraw draw = {.pipeline = {.one = 1.0f,
                                       .color_mask = 0xf,
                                       .textured = 1,
                                       .sampler = {.texture = 902,
                                                   .wrap_u = MOTECH_GPU_WRAP_REGION_CLAMP,
                                                   .wrap_v = MOTECH_GPU_WRAP_CLAMP,
                                                   .min_u = 2,
                                                   .max_u = 0,
                                                   .function = MOTECH_GPU_TEX_DECAL,
                                                   .alpha_from_texture = 1,
                                                   .uv_scale = 1.0f}},
                          .vertex_count = 3};
    MoTechGpuCommand c[7] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {901, GPU_REGION_PIXELS, 1, 0}},
        {.kind = MOTECH_GPU_CREATE_TEXTURE, .as.texture = {902, GPU_REGION_PIXELS, 1, 1}},
        {.kind = MOTECH_GPU_UPLOAD_TEXTURE},
        {.kind = MOTECH_GPU_PASS},
        {.kind = MOTECH_GPU_READBACK},
        {.kind = MOTECH_GPU_DESTROY_TEXTURE, .as.texture = {.texture = 902}},
        {.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = 901}}};
    c[2].as.upload = (MoTechGpuUploadCommand){.name = 902,
                                              .rect = {0, 0, GPU_REGION_PIXELS, 1},
                                              .pixels = texels,
                                              .pixel_count = GPU_REGION_PIXELS};
    c[3].as.pass = (MoTechGpuPassCommand){.color = 901, .draws = &draw, .draw_count = 1};
    c[4].as.readback = (MoTechGpuReadback){
        901, {0, 0, GPU_REGION_PIXELS, 1}, pixels, GPU_REGION_PIXELS, gpu_region_done, &status};
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), c, 7, v, 3};
    bool same = api->replay(api->self, &list) == MOTECH_OK && status == MOTECH_OK;
    for (size_t i = 0; i < GPU_REGION_PIXELS; i++) {
        same = same && pixels[i] == wanted[i];
    }
    return same;
}

enum {
    GPU_MESH_WIDTH = 64,
    GPU_MESH_HEIGHT = 48,
    GPU_MESH_PIXELS = GPU_MESH_WIDTH * GPU_MESH_HEIGHT,
    GPU_MESH_VERTICES = 8,
    GPU_MESH_INDICES = 12
};

/* A floor that passes behind the camera and a wall: x, y, z, w, then s, t, q, then the color, the
 * fog and the place in the lightmap */
static const MoTechGpuVertex GPU_MESH_CORNERS[GPU_MESH_VERTICES] = {
    {-2, -1, -2, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0},
    {2, -1, -2, 1, 2, 0, 1, 1, 0.5f, 0.5f, 1, 1, 1, 0},
    {2, -1, 6, 1, 2, 4, 1, 0.5f, 1, 0.5f, 1, 1, 1, 1},
    {-2, -1, 6, 1, 0, 4, 1, 0.5f, 0.5f, 1, 1, 1, 0, 1},
    {-1, 1, 3, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0},
    {1, 1, 3, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 0},
    {1, -0.75f, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1},
    {-1, -0.75f, 3, 1, 0, 1, 1, 1, 1, 1, 1, 1, 0, 1}};
static const uint32_t GPU_MESH_ORDER[GPU_MESH_INDICES] = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};

/* Places a mesh in a view where w is z, and z runs from 0 at 0.5 to w at 10. */
static inline MoTechGpuPlacement gpu_mesh_view(uint32_t mesh) {
    constexpr float scale = 10.0f / 9.5f;
    return (MoTechGpuPlacement){
        .mesh = mesh,
        .to_clip = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, scale, 1, 0, 0, -0.5f * scale, 0},
        .color = {1, 1, 1, 1}};
}

/* Draws a static floor that passes behind the camera and a static wall, textured, lightmapped and
 * tinted, then gives the wall new colors and draws again. Writes both pictures. */
static inline bool gpu_mesh_pictures(const MoTechGpuApi *api, uint32_t first[GPU_MESH_PIXELS],
                                     uint32_t second[GPU_MESH_PIXELS]) {
    static const float colors[4][4] = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 0, 1}};
    static const uint32_t checker[4] = {0xffffffffu, 0xff808080u, 0xff808080u, 0xffffffffu};
    static const uint32_t light[4] = {0xffffffffu, 0xffc0c0c0u, 0xffa0a0a0u, 0xffffffffu};
    const MoTechGpuPlacement plain = gpu_mesh_view(911);
    MoTechGpuPlacement tinted = plain;
    tinted.color[0] = 0.5f;
    tinted.color[2] = 0.25f;
    const MoTechGpuSampler read = {
        .function = MOTECH_GPU_TEX_MODULATE, .uv_scale = 1.0f, .texture = 912};
    MoTechGpuPipeline pipeline = {.space = MOTECH_GPU_SPACE_CLIP,
                                  .one = 1.0f,
                                  .color_mask = 0xf,
                                  .depth_test = 1,
                                  .depth_write = 1,
                                  .depth_compare = MOTECH_GPU_COMPARE_GREATER_EQUAL,
                                  .textured = 1,
                                  .sampler = read,
                                  .lightmapped = 1,
                                  .lightmap = read,
                                  .placement = &plain};
    pipeline.lightmap.texture = 913;
    MoTechGpuDraw draws[2] = {{pipeline, 0, 6}, {pipeline, 6, 6}};
    draws[1].pipeline.placement = &tinted;
    int status[2] = {MOTECH_ERR_IO, MOTECH_ERR_IO};
    MoTechGpuCommand c[15] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {910, GPU_MESH_WIDTH, GPU_MESH_HEIGHT, 1}},
        {.kind = MOTECH_GPU_CREATE_TEXTURE, .as.texture = {912, 2, 2, 1}},
        {.kind = MOTECH_GPU_CREATE_TEXTURE, .as.texture = {913, 2, 2, 1}},
        {.kind = MOTECH_GPU_UPLOAD_TEXTURE,
         .as.upload = {.name = 912, .rect = {0, 0, 2, 2}, .pixels = checker, .pixel_count = 4}},
        {.kind = MOTECH_GPU_UPLOAD_TEXTURE,
         .as.upload = {.name = 913, .rect = {0, 0, 2, 2}, .pixels = light, .pixel_count = 4}},
        {.kind = MOTECH_GPU_CREATE_MESH,
         .as.mesh = {.mesh = 911,
                     .vertices = GPU_MESH_CORNERS,
                     .indices = GPU_MESH_ORDER,
                     .vertex_count = GPU_MESH_VERTICES,
                     .index_count = GPU_MESH_INDICES}},
        {.kind = MOTECH_GPU_PASS},
        {.kind = MOTECH_GPU_READBACK},
        {.kind = MOTECH_GPU_COLOR_MESH,
         .as.mesh = {.mesh = 911, .first_vertex = 4, .colors = colors[0], .vertex_count = 4}},
        {.kind = MOTECH_GPU_PASS},
        {.kind = MOTECH_GPU_READBACK},
        {.kind = MOTECH_GPU_DESTROY_MESH, .as.mesh = {.mesh = 911}},
        {.kind = MOTECH_GPU_DESTROY_TEXTURE, .as.texture = {.texture = 912}},
        {.kind = MOTECH_GPU_DESTROY_TEXTURE, .as.texture = {.texture = 913}},
        {.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = 910}}};
    c[6].as.pass = (MoTechGpuPassCommand){.color = 910,
                                          .depth = 910,
                                          .clears_color = 1,
                                          .clear_color = 0xff000000u,
                                          .clears_depth = 1,
                                          .draws = draws,
                                          .draw_count = 2};
    c[9].as.pass = c[6].as.pass;
    const MoTechGpuRect all = {0, 0, GPU_MESH_WIDTH, GPU_MESH_HEIGHT};
    c[7].as.readback =
        (MoTechGpuReadback){910, all, first, GPU_MESH_PIXELS, gpu_region_done, &status[0]};
    c[10].as.readback =
        (MoTechGpuReadback){910, all, second, GPU_MESH_PIXELS, gpu_region_done, &status[1]};
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), c, 15, nullptr, 0};
    bool ran = api->replay(api->self, &list) == MOTECH_OK;
    return ran && status[0] == MOTECH_OK && status[1] == MOTECH_OK;
}

/* Counts the pixels with a channel that differs by more than 2. */
static inline uint32_t gpu_pixels_apart(const uint32_t *a, const uint32_t *b) {
    uint32_t apart = 0;
    for (size_t i = 0; i < GPU_MESH_PIXELS; i++) {
        bool far = false;
        for (uint32_t shift = 0; shift < 32; shift += 8) {
            int difference = (int)((a[i] >> shift) & 0xffu) - (int)((b[i] >> shift) & 0xffu);
            far = far || difference > 2 || difference < -2;
        }
        apart += far ? 1 : 0;
    }
    return apart;
}

/* True when a device draws the static meshes as the software device does. Rounding may move a
 * pixel on an edge, so 1 in 100 may differ. */
static inline bool gpu_static_meshes(const MoTechGpuApi *device) {
    static uint32_t wanted[2][GPU_MESH_PIXELS];
    static uint32_t got[2][GPU_MESH_PIXELS];
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    if (!soft) {
        return false;
    }
    bool ran = gpu_mesh_pictures(motech_gpu_soft_api(soft), wanted[0], wanted[1]) &&
               gpu_mesh_pictures(device, got[0], got[1]);
    motech_gpu_soft_destroy(soft);
    uint32_t drawn = 0;
    for (size_t i = 0; i < GPU_MESH_PIXELS; i++) {
        drawn += wanted[0][i] != 0xff000000u ? 1 : 0;
    }
    constexpr uint32_t allowed = GPU_MESH_PIXELS / 100;
    return ran && drawn > GPU_MESH_PIXELS / 5 && gpu_pixels_apart(wanted[0], wanted[1]) > allowed &&
           gpu_pixels_apart(wanted[0], got[0]) <= allowed &&
           gpu_pixels_apart(wanted[1], got[1]) <= allowed;
}

/* One triangle whose corners follow a bone each. Every corner stands at the origin of its bone and
 * its normal points along another axis of it. */
static const MoTechGpuVertex GPU_SKIN_CORNERS[3] = {
    {.z = 0.5f, .w = 1, .q = 1, .r = 0.5f, .g = 1, .b = 0.25f, .a = 1},
    {.z = 0.5f, .w = 1, .q = 1, .r = 0.5f, .g = 1, .b = 0.25f, .a = 1},
    {.z = 0.5f, .w = 1, .q = 1, .r = 0.5f, .g = 1, .b = 0.25f, .a = 1}};
static const MoTechGpuSkinVertex GPU_SKIN_BOUND[3] = {
    {{0, 0, 1}, 0}, {{1, 0, 0}, 1}, {{0, -1, 0}, 2}};
static const uint32_t GPU_SKIN_ORDER[3] = {0, 1, 2};
/* What the skin below makes of each corner: 0.5 * (0.5 * 1 + 0.125), the cap 127 / 128 for the
 * green that reaches 2.25, 0.25 * (0.5 * 0.5 + 0.125) and the cap for the alpha. */
constexpr uint32_t GPU_SKIN_LIT = 0xfd18fd50u;

/* Three bones that stand at three corners of the view. Of its three lights the first stands at half
 * strength, the second faces the normal and the third is behind it. The first two are the ones that
 * count, and the third would turn the picture white. */
static inline MoTechGpuSkin gpu_skin(void) {
    MoTechGpuSkin skin = {.bone_count = 3,
                          .light_colors = {{1, 0, 0.5f}, {0, 2, 0}, {9, 9, 9}},
                          .ambient = {0.125f, 0.25f, 0.125f},
                          .most = 127.0f / 128.0f};
    static const float corners[3][2] = {{-0.75f, -0.75f}, {0.75f, -0.75f}, {-0.75f, 0.75f}};
    static const float strengths[3] = {0.5f, 1.0f, -1.0f};
    for (size_t i = 0; i < 3; i++) {
        float *m = skin.bones[i].to_model;
        m[0] = m[5] = m[10] = m[15] = 1.0f;
        m[12] = corners[i][0];
        m[13] = corners[i][1];
        for (size_t k = 0; k < 3; k++) {
            for (size_t axis = 0; axis < 3; axis++) {
                skin.bones[i].directions[k][axis] = GPU_SKIN_BOUND[i].normal[axis] * strengths[k];
            }
        }
    }
    return skin;
}

/* Draws the triangle of three bones with a skin over a black target. */
static inline bool gpu_skin_picture(const MoTechGpuApi *api, const MoTechGpuSkin *skin,
                                    uint32_t pixels[GPU_MESH_PIXELS]) {
    const MoTechGpuPlacement at = {.mesh = 931,
                                   .to_clip = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
                                   .color = {1, 1, 1, 1},
                                   .skin = skin};
    const MoTechGpuDraw draw = {.pipeline = {.space = MOTECH_GPU_SPACE_CLIP,
                                             .one = 1.0f,
                                             .color_mask = 0xf,
                                             .placement = &at},
                                .vertex_count = 3};
    int status = MOTECH_ERR_IO;
    MoTechGpuCommand c[6] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {930, GPU_MESH_WIDTH, GPU_MESH_HEIGHT, 0}},
        {.kind = MOTECH_GPU_CREATE_MESH,
         .as.mesh = {.mesh = 931,
                     .vertices = GPU_SKIN_CORNERS,
                     .indices = GPU_SKIN_ORDER,
                     .vertex_count = 3,
                     .index_count = 3,
                     .skin = GPU_SKIN_BOUND}},
        {.kind = MOTECH_GPU_PASS,
         .as.pass = {.color = 930,
                     .clears_color = 1,
                     .clear_color = 0xff000000u,
                     .draws = &draw,
                     .draw_count = 1}},
        {.kind = MOTECH_GPU_READBACK},
        {.kind = MOTECH_GPU_DESTROY_MESH, .as.mesh = {.mesh = 931}},
        {.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = 930}}};
    c[3].as.readback = (MoTechGpuReadback){.target = 930,
                                           .rect = {0, 0, GPU_MESH_WIDTH, GPU_MESH_HEIGHT},
                                           .pixels = pixels,
                                           .pixel_count = GPU_MESH_PIXELS,
                                           .done = gpu_region_done,
                                           .user = &status};
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), c, 6, nullptr, 0};
    return api->replay(api->self, &list) == MOTECH_OK && status == MOTECH_OK;
}

/* True when a device poses and lights three bones as the software device does. Corners that are lit
 * alike give the same pixels bit for bit. With one corner in the dark the colors run over the
 * triangle, where a channel may round apart by a step or two. */
static inline bool gpu_skinned_meshes(const MoTechGpuApi *device) {
    static uint32_t wanted[2][GPU_MESH_PIXELS];
    static uint32_t got[2][GPU_MESH_PIXELS];
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    if (!soft) {
        return false;
    }
    const MoTechGpuApi *api = motech_gpu_soft_api(soft);
    const MoTechGpuSkin even = gpu_skin();
    MoTechGpuSkin uneven = even;
    memset(uneven.bones[1].directions, 0, sizeof uneven.bones[1].directions);
    bool ran = gpu_skin_picture(api, &even, wanted[0]) && gpu_skin_picture(device, &even, got[0]) &&
               gpu_skin_picture(api, &uneven, wanted[1]) &&
               gpu_skin_picture(device, &uneven, got[1]);
    motech_gpu_soft_destroy(soft);
    uint32_t lit = 0;
    for (size_t i = 0; i < GPU_MESH_PIXELS; i++) {
        lit += wanted[0][i] == GPU_SKIN_LIT ? 1 : 0;
    }
    return ran && lit > GPU_MESH_PIXELS / 5 && memcmp(wanted[0], got[0], sizeof got[0]) == 0 &&
           gpu_pixels_apart(wanted[0], wanted[1]) > GPU_MESH_PIXELS / 10 &&
           gpu_pixels_apart(wanted[1], got[1]) == 0;
}

enum { GPU_VIEWS = 4 }; /* the quarters of the target */

/* Draws the triangle of three bones in four views, each a pass with a scissor. The corners get new
 * colors between two of them. In one list the views name one skin, and alone each has a list and a
 * copy of the skin. */
static inline bool gpu_views_picture(const MoTechGpuApi *api, bool one_list,
                                     uint32_t pixels[GPU_MESH_PIXELS]) {
    static const float colors[12] = {1, 1, 0, 1, 0, 1, 1, 1, 1, 0, 1, 1};
    const MoTechGpuSkin skin = gpu_skin();
    MoTechGpuSkin copies[GPU_VIEWS];
    MoTechGpuPlacement places[GPU_VIEWS];
    MoTechGpuDraw draws[GPU_VIEWS];
    int status = MOTECH_ERR_IO;
    MoTechGpuCommand c[GPU_VIEWS + 6] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {940, GPU_MESH_WIDTH, GPU_MESH_HEIGHT, 0}},
        {.kind = MOTECH_GPU_CREATE_MESH,
         .as.mesh = {.mesh = 941,
                     .vertices = GPU_SKIN_CORNERS,
                     .indices = GPU_SKIN_ORDER,
                     .vertex_count = 3,
                     .index_count = 3,
                     .skin = GPU_SKIN_BOUND}}};
    size_t count = 2;
    for (size_t i = 0; i < GPU_VIEWS; i++) {
        const int32_t column = (int32_t)(i % 2);
        const int32_t row = (int32_t)(i / 2);
        copies[i] = skin;
        places[i] = (MoTechGpuPlacement){.mesh = 941,
                                         .to_clip = {0.5f, 0, 0, 0, 0, 0.5f, 0, 0, 0, 0, 1, 0,
                                                     (float)column - 0.5f, 0.5f - (float)row, 0, 1},
                                         .color = {1, 1, 1, 1},
                                         .skin = one_list ? &skin : &copies[i]};
        draws[i] = (MoTechGpuDraw){
            .pipeline = {.space = MOTECH_GPU_SPACE_CLIP,
                         .one = 1.0f,
                         .color_mask = 0xf,
                         .scissor = {column * (GPU_MESH_WIDTH / 2), row * (GPU_MESH_HEIGHT / 2),
                                     GPU_MESH_WIDTH / 2, GPU_MESH_HEIGHT / 2},
                         .placement = &places[i]},
            .vertex_count = 3};
        if (i == 2) {
            c[count++] =
                (MoTechGpuCommand){.kind = MOTECH_GPU_COLOR_MESH,
                                   .as.mesh = {.mesh = 941, .colors = colors, .vertex_count = 3}};
        }
        c[count++] = (MoTechGpuCommand){.kind = MOTECH_GPU_PASS,
                                        .as.pass = {.color = 940,
                                                    .clears_color = i == 0,
                                                    .clear_color = 0xff000000u,
                                                    .draws = &draws[i],
                                                    .draw_count = 1}};
    }
    c[count].kind = MOTECH_GPU_READBACK;
    c[count++].as.readback = (MoTechGpuReadback){.target = 940,
                                                 .rect = {0, 0, GPU_MESH_WIDTH, GPU_MESH_HEIGHT},
                                                 .pixels = pixels,
                                                 .pixel_count = GPU_MESH_PIXELS,
                                                 .done = gpu_region_done,
                                                 .user = &status};
    c[count++] = (MoTechGpuCommand){.kind = MOTECH_GPU_DESTROY_MESH, .as.mesh = {.mesh = 941}};
    c[count++] =
        (MoTechGpuCommand){.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = 940}};
    bool ran = true;
    const size_t step = one_list ? count : 1;
    for (size_t i = 0; i < count && ran; i += step) {
        const MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), &c[i], step, nullptr, 0};
        ran = api->replay(api->self, &list) == MOTECH_OK;
    }
    return ran && status == MOTECH_OK;
}

/* True when views that share a skin draw bit for bit what each of them draws alone, and when the
 * software device draws the same. */
static inline bool gpu_shared_views(const MoTechGpuApi *device) {
    static uint32_t shared[GPU_MESH_PIXELS];
    static uint32_t alone[GPU_MESH_PIXELS];
    static uint32_t wanted[GPU_MESH_PIXELS];
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    if (!soft) {
        return false;
    }
    bool ran = gpu_views_picture(device, true, shared) && gpu_views_picture(device, false, alone) &&
               gpu_views_picture(motech_gpu_soft_api(soft), true, wanted);
    motech_gpu_soft_destroy(soft);
    uint32_t lit[GPU_VIEWS] = {0};
    for (uint32_t i = 0; i < GPU_MESH_PIXELS; i++) {
        const uint32_t column = i % GPU_MESH_WIDTH * 2 / GPU_MESH_WIDTH;
        const uint32_t row = i / GPU_MESH_WIDTH * 2 / GPU_MESH_HEIGHT;
        lit[row * 2 + column] += wanted[i] != 0xff000000u ? 1 : 0;
    }
    constexpr uint32_t least = GPU_MESH_PIXELS / GPU_VIEWS / 5;
    bool drawn = lit[0] > least && lit[1] > least && lit[2] > least && lit[3] > least;
    return ran && drawn && memcmp(shared, alone, sizeof shared) == 0 &&
           gpu_pixels_apart(wanted, shared) == 0;
}

/* Draws the static floor and wall and a triangle of the list, then shows the depth they left in a
 * second target: as a whole plane, or by drawing them again with the depth as the color, in fog
 * and where the depth is the stored one. */
static inline bool gpu_depth_picture(const MoTechGpuApi *api, bool plane,
                                     uint32_t pixels[GPU_MESH_PIXELS]) {
    static const MoTechGpuVertex front[3] = {{.x = 4, .y = 4, .z = 0.5f, .w = 1, .q = 1, .a = 1},
                                             {.x = 20, .y = 4, .z = 0.625f, .w = 1, .q = 1, .a = 1},
                                             {.x = 4, .y = 20, .z = 0.75f, .w = 1, .q = 1, .a = 1}};
    const MoTechGpuPlacement view = gpu_mesh_view(922);
    MoTechGpuPipeline placed = {.space = MOTECH_GPU_SPACE_CLIP,
                                .one = 1.0f,
                                .color_mask = 0xf,
                                .depth_test = 1,
                                .depth_write = 1,
                                .depth_compare = MOTECH_GPU_COMPARE_GREATER_EQUAL,
                                .fog = 1,
                                .placement = &view};
    MoTechGpuPipeline listed = placed;
    listed.space = MOTECH_GPU_SPACE_TARGET;
    listed.placement = nullptr;
    const MoTechGpuDraw draws[2] = {{placed, 0, GPU_MESH_INDICES}, {listed, 0, 3}};
    MoTechGpuDraw shown[2] = {draws[0], draws[1]};
    for (size_t i = 0; i < 2; i++) {
        shown[i].pipeline.depth_compare = MOTECH_GPU_COMPARE_EQUAL;
        shown[i].pipeline.depth_write = 0;
        shown[i].pipeline.depth_color = 1;
    }
    int status = MOTECH_ERR_IO;
    MoTechGpuCommand c[9] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {920, GPU_MESH_WIDTH, GPU_MESH_HEIGHT, 1}},
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {921, GPU_MESH_WIDTH, GPU_MESH_HEIGHT, 0}},
        {.kind = MOTECH_GPU_CREATE_MESH,
         .as.mesh = {.mesh = 922,
                     .vertices = GPU_MESH_CORNERS,
                     .indices = GPU_MESH_ORDER,
                     .vertex_count = GPU_MESH_VERTICES,
                     .index_count = GPU_MESH_INDICES}},
        {.kind = MOTECH_GPU_PASS},
        {.kind = MOTECH_GPU_PASS},
        {.kind = MOTECH_GPU_READBACK},
        {.kind = MOTECH_GPU_DESTROY_MESH, .as.mesh = {.mesh = 922}},
        {.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = 921}},
        {.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = 920}}};
    c[3].as.pass = (MoTechGpuPassCommand){
        .color = 920, .depth = 920, .clears_depth = 1, .draws = draws, .draw_count = 2};
    c[4].as.pass = (MoTechGpuPassCommand){.color = 921,
                                          .depth = 920,
                                          .clears_color = 1,
                                          .clear_color = motech_gpu_depth_color(0.0f),
                                          .draws = shown,
                                          .draw_count = 2};
    const MoTechGpuRect all = {0, 0, GPU_MESH_WIDTH, GPU_MESH_HEIGHT};
    if (plane) {
        c[4] = (MoTechGpuCommand){.kind = MOTECH_GPU_SHOW_DEPTH, .as.depth = {921, 920, all}};
    }
    c[5].as.readback =
        (MoTechGpuReadback){921, all, pixels, GPU_MESH_PIXELS, gpu_region_done, &status};
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), c, 9, front, 3};
    return api->replay(api->self, &list) == MOTECH_OK && status == MOTECH_OK;
}

/* True when a device shows the depth of placed meshes and of the list as the software device does.
 * A step beside the other counts as equal, and 1 in 100 pixels may differ on an edge. */
static inline bool gpu_depth_as_color(const MoTechGpuApi *device, bool plane) {
    static uint32_t wanted[GPU_MESH_PIXELS];
    static uint32_t got[GPU_MESH_PIXELS];
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    if (!soft) {
        return false;
    }
    bool ran = gpu_depth_picture(motech_gpu_soft_api(soft), false, wanted) &&
               gpu_depth_picture(device, plane, got);
    motech_gpu_soft_destroy(soft);
    uint32_t drawn = 0;
    uint32_t apart = 0;
    for (size_t i = 0; i < GPU_MESH_PIXELS; i++) {
        int difference = (int)(wanted[i] & 0xffffu) - (int)(got[i] & 0xffffu);
        bool beside = difference <= 1 && difference >= -1;
        bool opaque = wanted[i] >> 16u == 0xff00u && got[i] >> 16u == 0xff00u;
        apart += beside && opaque ? 0 : 1;
        drawn += (wanted[i] & 0xffffu) != 0 ? 1 : 0;
    }
    /* the wall is at z 3, so its depth is 1 - 10 / 9.5 * 2.5 / 3 */
    constexpr int wall = 8048;
    constexpr size_t middle = GPU_MESH_PIXELS / 2 + GPU_MESH_WIDTH / 2;
    int shown = (int)(wanted[middle] & 0xffffu);
    bool placed = shown >= wall - 1 && shown <= wall + 1;
    return ran && placed && drawn > GPU_MESH_PIXELS / 5 && apart <= GPU_MESH_PIXELS / 100;
}

/* Runs every size and rate and returns the number of failures. */
static inline uint32_t gpu_check_cases(const MoTechConformanceGpu *stage,
                                       MoTechConformanceLogFn log) {
    MoTechConformance report;
    motech_conformance_init(&report, log, nullptr);
    for (size_t i = 0; i < sizeof GPU_SIZES / sizeof GPU_SIZES[0]; i++) {
        (void)motech_conformance_gpu_size(&report, stage, &GPU_SIZES[i]);
    }
    for (size_t i = 0; i < sizeof GPU_SHOW_RATES / sizeof GPU_SHOW_RATES[0]; i++) {
        (void)motech_conformance_gpu_rate(&report, stage, GPU_SHOW_RATES[i], GPU_LIST_RATE);
    }
    uint32_t failed = report.failed;
    if (!gpu_static_meshes(stage->api)) {
        if (log) {
            log(nullptr, "static meshes differ from the software device");
        }
        failed++;
    }
    if (!gpu_skinned_meshes(stage->api)) {
        if (log) {
            log(nullptr, "skinned meshes differ from the software device");
        }
        failed++;
    }
    if (!gpu_shared_views(stage->api)) {
        if (log) {
            log(nullptr, "views that share a skin differ from views alone");
        }
        failed++;
    }
    if (!gpu_depth_as_color(stage->api, false) || !gpu_depth_as_color(stage->api, true)) {
        if (log) {
            log(nullptr, "the depth as color differs from the software device");
        }
        failed++;
    }
    return failed;
}

#endif
