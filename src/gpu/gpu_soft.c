#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "gpu_pose.h"
#include "internal.h"
#include "motech/orientation.h"
#include "motech/profiler.h"

/**
 * @module The software backend of the GPU device. One machine MUST give the same pixels every run.
 */

/*
 * The software device. Its core holds the surfaces, so the device adds only the output size and the
 * threads that its owner lends it. A pass and a show split their rows into bands, one for each part
 * of the work. A band runs the whole pass or show for its own rows, so the draws keep their order
 * at each pixel, no two threads write one pixel and no pixel depends on the number of bands. A pass
 * with more than one band first finds the rows of each draw, so a band walks only the draws that
 * can touch its rows.
 */

constexpr uint32_t BLACK = 0xff000000u;
constexpr size_t ALPHA = 3;        /* the last channel of a color */
constexpr uint32_t COLOR_ONLY = 7; /* the mask of red, green and blue */
constexpr size_t MAX_BYTES = (size_t)PTRDIFF_MAX;
constexpr uint32_t BANDS_PER_THREAD = 4; /* a thread that is done early takes another one */
constexpr int64_t BAND_PIXELS = 4096;    /* a smaller band costs more to hand over than to draw */
constexpr float LEAST_W = 0x1p-20f;      /* a corner of a mesh is cut before its w reaches 0 */
constexpr size_t FIRST_PLACED = 256;     /* vertices */
/** The planes that cut a placed triangle, and the corners that it may have after each cut. */
enum { CUT_PLANES = 2, CUT_CORNERS = MOTECH_GPU_TRIANGLE_VERTICES + CUT_PLANES };

/** Rows from first to one before last. */
typedef struct Rows {
    int32_t first, last;
} Rows;

/** The placed and cut vertices of one draw of a mesh. */
typedef struct Placed {
    size_t first;
    uint32_t count;
} Placed;

/** The software device. */
struct MoTechGpuSoft {
    MoTechGpuCore core;
    int32_t output_width, output_height;
    MoTechWorkers workers; /* threads is 0 without any */
    Rows *spans;           /* the rows of each draw of the last pass with bands */
    size_t span_capacity;
    Placed *placed; /* of each draw of the last pass with a placement */
    size_t placed_capacity;
    MoTechGpuVertex *cut; /* the vertices of those draws */
    size_t cut_count, cut_capacity;
    MoTechGpuPoses poses; /* of the list that runs */
};

/** The rows of one part when a height is split evenly. */
static Rows band_of(int32_t height, uint32_t part, uint32_t parts) {
    return (Rows){(int32_t)((int64_t)height * part / parts),
                  (int32_t)((int64_t)height * ((int64_t)part + 1) / parts)};
}

/** How many bands a block of pixels is split into. */
static uint32_t band_count(const MoTechGpuSoft *soft, int32_t width, int32_t height) {
    uint32_t threads = soft->workers.threads;
    int64_t most = threads > 1 ? (int64_t)threads * BANDS_PER_THREAD : 1;
    int64_t bands = (int64_t)width * height / BAND_PIXELS;
    bands = bands < most ? bands : most;
    bands = bands < height ? bands : height;
    return bands > 1 ? (uint32_t)bands : 1;
}

/** Does every part of a piece of work, on the lent threads when there is more than one part. */
static void share(const MoTechGpuSoft *soft, MoTechWork work, void *context, uint32_t parts) {
    if (parts > 1) {
        soft->workers.run(soft->workers.self, work, context, parts);
    } else {
        work(context, 0);
    }
}

/** Starts a list with nothing posed. The rasterizer reads the vertices of the list in place. */
static int soft_begin(void *device, [[maybe_unused]] const MoTechGpuList *list) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)device;
    return motech_gpu_poses_begin(&soft->poses, soft->core.shared.skin_count)
               ? MOTECH_OK
               : motech_gpu_fail(&soft->core, MOTECH_ERR_NOMEM, "no memory for the poses");
}

/** Counts the pixels of every level of a surface. */
static uint64_t pixel_count(const MoTechGpuSurface *s) {
    uint64_t count = 0;
    for (uint32_t level = 0; level < s->levels; level++) {
        count += (uint64_t)motech_gpu_level_side(s->width, level) *
                 (uint64_t)motech_gpu_level_side(s->height, level);
    }
    return count;
}

/** Frees the pixels of a surface, or the vertices and indices of a mesh. */
static void soft_drop(void *device, MoTechGpuSurface *surface) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)device;
    if (surface->vertices) {
        motech_gpu_poses_forget(&soft->poses);
    }
    free(surface->color);
    free(surface->depth);
    free(surface->vertices);
    free(surface->indices);
    free(surface->skin);
    surface->color = nullptr;
    surface->depth = nullptr;
    surface->vertices = nullptr;
    surface->indices = nullptr;
    surface->skin = nullptr;
}

/** Allocates zeroed pixels and, for a target with depth, a zeroed depth plane. */
static int soft_make(void *device, MoTechGpuSurface *surface, [[maybe_unused]] bool is_target) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)device;
    uint64_t count = pixel_count(surface);
    if (count > 0 && count <= MAX_BYTES / sizeof(uint32_t)) {
        surface->color = (uint32_t *)calloc((size_t)count, sizeof(uint32_t));
        surface->depth =
            surface->with_depth ? (float *)calloc((size_t)count, sizeof(float)) : nullptr;
    }
    bool lost_depth = surface->with_depth && !surface->depth;
    if (!surface->color || lost_depth) {
        soft_drop(soft, surface);
        return motech_gpu_fail(&soft->core, MOTECH_ERR_NOMEM, "no memory for the pixels");
    }
    return MOTECH_OK;
}

/** Keeps a copy of the vertices, the indices and the skin vertices of a mesh. */
static int soft_make_mesh(void *device, MoTechGpuSurface *mesh, const MoTechGpuMeshCommand *c) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)device;
    mesh->vertices = (MoTechGpuVertex *)calloc(c->vertex_count, sizeof(MoTechGpuVertex));
    mesh->indices = (uint32_t *)calloc(c->index_count, sizeof(uint32_t));
    if (c->skin) {
        mesh->skin = (MoTechGpuSkinVertex *)calloc(c->vertex_count, sizeof(MoTechGpuSkinVertex));
    }
    bool lost_skin = c->skin && !mesh->skin;
    if (!mesh->vertices || !mesh->indices || lost_skin) {
        soft_drop(soft, mesh);
        return motech_gpu_fail(&soft->core, MOTECH_ERR_NOMEM, "no memory for the mesh");
    }
    memcpy(mesh->vertices, c->vertices, (size_t)c->vertex_count * sizeof(MoTechGpuVertex));
    memcpy(mesh->indices, c->indices, (size_t)c->index_count * sizeof(uint32_t));
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTEX_BYTES,
                         (uint64_t)c->vertex_count * sizeof(MoTechGpuVertex));
    if (c->skin) {
        memcpy(mesh->skin, c->skin, (size_t)c->vertex_count * sizeof(MoTechGpuSkinVertex));
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTEX_BYTES,
                             (uint64_t)c->vertex_count * sizeof(MoTechGpuSkinVertex));
    }
    return MOTECH_OK;
}

/** Writes new colors over those of a range of a mesh. */
static int soft_color_mesh(void *device, const MoTechGpuSurface *mesh,
                           const MoTechGpuMeshCommand *c) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)device;
    motech_gpu_poses_forget(&soft->poses);
    for (size_t i = 0; i < c->vertex_count; i++) {
        MoTechGpuVertex *v = &mesh->vertices[c->first_vertex + i];
        const float *rgba = c->colors + i * MOTECH_GPU_COLOR_CHANNELS;
        v->r = rgba[0];
        v->g = rgba[1];
        v->b = rgba[2];
        v->a = rgba[ALPHA];
    }
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTEX_BYTES,
                         (uint64_t)c->vertex_count * sizeof(float[MOTECH_GPU_COLOR_CHANNELS]));
    return MOTECH_OK;
}

/** Takes the pixels of the title in place. */
static int soft_borrow(void *device, MoTechGpuSurface *surface, const MoTechGpuBorrowCommand *c) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)device;
    if (!c->object || c->gl_texture != 0) {
        return motech_gpu_fail(&soft->core, MOTECH_ERR_INVALID,
                               "the software device borrows the pixels in object alone");
    }
    surface->color = (uint32_t *)c->object;
    return MOTECH_OK;
}

/** Copies the rows both sizes share. */
static int soft_keep([[maybe_unused]] void *device, const MoTechGpuSurface *old,
                     const MoTechGpuSurface *fresh) {
    size_t width = (size_t)(old->width < fresh->width ? old->width : fresh->width);
    int32_t height = old->height < fresh->height ? old->height : fresh->height;
    for (int32_t y = 0; y < height; y++) {
        size_t from = (size_t)y * (size_t)old->width;
        size_t to = (size_t)y * (size_t)fresh->width;
        memcpy(fresh->color + to, old->color + from, width * sizeof(uint32_t));
        if (old->depth) {
            memcpy(fresh->depth + to, old->depth + from, width * sizeof(float));
        }
    }
    return MOTECH_OK;
}

/** Writes an upload into a level of a texture or into a target. */
static int soft_upload([[maybe_unused]] void *device, const MoTechGpuSurface *surface,
                       const MoTechGpuUploadCommand *up, [[maybe_unused]] bool is_target) {
    uint32_t *pixels = surface->color;
    for (uint32_t level = 0; level < up->level; level++) {
        pixels += (size_t)motech_gpu_level_side(surface->width, level) *
                  (size_t)motech_gpu_level_side(surface->height, level);
    }
    size_t stride = (size_t)motech_gpu_level_side(surface->width, up->level);
    motech_gpu_stretch(up, pixels + (size_t)up->rect.y * stride + (size_t)up->rect.x, stride);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BYTES,
                         (uint64_t)up->rect.width * (uint64_t)up->rect.height * sizeof(uint32_t));
    return MOTECH_OK;
}

/** Copies rows of a rectangle of a surface to rows that are `stride` pixels apart. */
static void copy_rows(const MoTechGpuSurface *from, MoTechGpuRect rect, uint32_t *to,
                      size_t stride) {
    for (int32_t y = 0; y < rect.height; y++) {
        size_t at = (size_t)(rect.y + y) * (size_t)from->width + (size_t)rect.x;
        memcpy(to + (size_t)y * stride, from->color + at, (size_t)rect.width * sizeof(uint32_t));
    }
}

/** Copies pixels of a target into level 0 of a texture. */
static int soft_copy([[maybe_unused]] void *device, const MoTechGpuSurface *target,
                     const MoTechGpuSurface *texture, MoTechGpuRect rect) {
    copy_rows(target, rect, texture->color, (size_t)texture->width);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_COPIES, 1);
    return MOTECH_OK;
}

/** The place along a stretched axis that lies under the center of pixel `at` of `count`. */
static size_t under_center(int32_t first, int32_t length, int32_t at, int32_t count) {
    uint64_t halves = 2 * (uint64_t)at + 1;
    return (size_t)first + (size_t)(halves * (uint64_t)length / (2 * (uint64_t)count));
}

/** Fills a target with the depth of another one, each pixel from the one under its center. */
static int soft_show_depth([[maybe_unused]] void *device, const MoTechGpuSurface *color,
                           const MoTechGpuSurface *depth, MoTechGpuRect rect) {
    for (int32_t y = 0; y < color->height; y++) {
        size_t row = under_center(rect.y, rect.height, y, color->height);
        const float *from = depth->depth + row * (size_t)depth->width;
        uint32_t *to = color->color + (size_t)y * (size_t)color->width;
        for (int32_t x = 0; x < color->width; x++) {
            to[x] = motech_gpu_depth_color(from[under_center(rect.x, rect.width, x, color->width)]);
        }
    }
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_COPIES, 1);
    return MOTECH_OK;
}

/** Copies pixels of a target out. */
static int soft_read([[maybe_unused]] void *device, const MoTechGpuSurface *target,
                     const MoTechGpuReadback *readback) {
    copy_rows(target, readback->rect, readback->pixels, (size_t)readback->rect.width);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_READBACKS, 1);
    return MOTECH_OK;
}

/** A pass and the number of bands it is split into. */
typedef struct PassWork {
    const MoTechGpuSoft *soft;
    const MoTechGpuPass *pass;
    const Rows *spans; /* of each draw, or nullptr for a pass of one band */
    uint32_t bands;
} PassWork;

/** Clears the rows of a band. */
static void clear_band(const MoTechGpuPass *pass, Rows band) {
    const MoTechGpuPassCommand *c = pass->command;
    size_t width = (size_t)pass->color->width;
    size_t end = (size_t)band.last * width;
    for (size_t i = (size_t)band.first * width; c->clears_color && i < end; i++) {
        pass->color->color[i] = c->clear_color;
    }
    for (size_t i = (size_t)band.first * width; c->clears_depth && i < end; i++) {
        pass->depth->depth[i] = c->clear_depth;
    }
}

/** Rounds a place down the target to a row from 0 to the height. */
static int32_t row_within(double at, int32_t height) {
    if (!(at > 0.0)) {
        return 0;
    }
    return at < height ? (int32_t)at : height;
}

/** Puts a vertex of a mesh, or its posed one, where a placement says, in floats as the shader does.
 */
static void place_vertex(const MoTechGpuPlacement *at, MoTechGpuVertex *v) {
    motech_gpu_move_vertex(at->to_clip, v);
    v->r *= at->color[0];
    v->g *= at->color[1];
    v->b *= at->color[2];
    v->a *= at->color[ALPHA];
}

/** How far a corner lies inside the near plane, or inside the least w. */
static float inside_plane(const MoTechGpuVertex *v, size_t plane) {
    return plane == 0 ? v->z : v->w - LEAST_W;
}

/** The corner where the edge from a corner inside to one outside meets a plane. Both triangles of a
 * shared edge walk it from the inside, so they get the same bits. */
static MoTechGpuVertex cut_edge(const MoTechGpuVertex *in, const MoTechGpuVertex *out,
                                size_t plane) {
    float inside = inside_plane(in, plane);
    float share = inside / (inside - inside_plane(out, plane));
    float from[MOTECH_GPU_VERTEX_FLOATS];
    float to[MOTECH_GPU_VERTEX_FLOATS];
    memcpy(from, in, sizeof from);
    memcpy(to, out, sizeof to);
    for (size_t i = 0; i < MOTECH_GPU_VERTEX_FLOATS; i++) {
        from[i] += (to[i] - from[i]) * share;
    }
    MoTechGpuVertex made;
    memcpy(&made, from, sizeof made);
    return made;
}

/** Cuts a polygon by one plane and returns the number of its corners. */
static size_t cut_polygon(const MoTechGpuVertex *from, size_t count, size_t plane,
                          MoTechGpuVertex *to) {
    size_t kept = 0;
    for (size_t i = 0; i < count; i++) {
        const MoTechGpuVertex *a = &from[i];
        const MoTechGpuVertex *b = &from[(i + 1) % count];
        bool here = inside_plane(a, plane) >= 0.0f;
        bool there = inside_plane(b, plane) >= 0.0f;
        if (here) {
            to[kept++] = *a;
        }
        if (here != there) {
            const MoTechGpuVertex *in = here ? a : b;
            const MoTechGpuVertex *out = here ? b : a;
            to[kept++] = cut_edge(in, out, plane);
        }
    }
    return kept;
}

/** True when every corner of a placed triangle is finite, which a large matrix may overflow. */
static bool corners_finite(const MoTechGpuVertex *corners) {
    float sum = 0.0f;
    for (size_t i = 0; i < MOTECH_GPU_TRIANGLE_VERTICES; i++) {
        const MoTechGpuVertex *v = &corners[i];
        sum += v->x * 0.0f + v->y * 0.0f + v->z * 0.0f + v->w * 0.0f;
        sum += v->r * 0.0f + v->g * 0.0f + v->b * 0.0f + v->a * 0.0f;
    }
    return sum == 0.0f;
}

/** Makes room for some more cut vertices. */
static bool reserve_cut(MoTechGpuSoft *soft, size_t more) {
    if (soft->cut_count + more <= soft->cut_capacity) {
        return true;
    }
    size_t wanted = soft->cut_capacity > 0 ? soft->cut_capacity * 2 : FIRST_PLACED;
    wanted = wanted > soft->cut_count + more ? wanted : soft->cut_count + more;
    if (wanted > MAX_BYTES / sizeof(MoTechGpuVertex)) {
        return false;
    }
    MoTechGpuVertex *cut = (MoTechGpuVertex *)realloc(soft->cut, wanted * sizeof(MoTechGpuVertex));
    if (!cut) {
        return false;
    }
    soft->cut = cut;
    soft->cut_capacity = wanted;
    return true;
}

/** True when a placed triangle needs no cut. */
static bool wholly_inside(const MoTechGpuVertex corners[MOTECH_GPU_TRIANGLE_VERTICES]) {
    bool inside = true;
    for (size_t i = 0; i < MOTECH_GPU_TRIANGLE_VERTICES; i++) {
        for (size_t plane = 0; plane < CUT_PLANES; plane++) {
            inside = inside && inside_plane(&corners[i], plane) >= 0.0f;
        }
    }
    return inside;
}

/** Cuts a placed triangle, whose corners come first in `polygon`, and appends what is left. */
static bool append_triangle(MoTechGpuSoft *soft, MoTechGpuVertex polygon[CUT_CORNERS]) {
    size_t count = MOTECH_GPU_TRIANGLE_VERTICES;
    if (!corners_finite(polygon)) {
        return true;
    }
    if (!wholly_inside(polygon)) {
        MoTechGpuVertex other[CUT_CORNERS];
        count = cut_polygon(polygon, count, 0, other);
        count = cut_polygon(other, count, 1, polygon);
    }
    if (count < MOTECH_GPU_TRIANGLE_VERTICES) {
        return true;
    }
    if (!reserve_cut(soft, (count - 2) * MOTECH_GPU_TRIANGLE_VERTICES)) {
        return false;
    }
    for (size_t i = 2; i < count; i++) {
        soft->cut[soft->cut_count++] = polygon[0];
        soft->cut[soft->cut_count++] = polygon[i - 1];
        soft->cut[soft->cut_count++] = polygon[i];
    }
    return true;
}

/** A corner of a draw where its placement puts it. The first index that names a vertex places it.
 * `poses` holds the posed corners of a draw with a skin, or is nullptr. */
static MoTechGpuVertex placed_corner(MoTechGpuCorners *corners, const MoTechGpuPlacement *at,
                                     const MoTechGpuSurface *mesh, const MoTechGpuVertex *poses,
                                     uint32_t index) {
    const uint32_t before = corners->count;
    const uint32_t slot = motech_gpu_corner_slot(corners, index);
    if (slot == before) {
        corners->placed[slot] = poses ? poses[slot] : mesh->vertices[index];
        place_vertex(at, &corners->placed[slot]);
    }
    return corners->placed[slot];
}

/** Places each vertex that one draw of a mesh reaches once. Those of a skin are posed before, once
 * for all views. */
static bool place_draw(MoTechGpuSoft *soft, const MoTechGpuDraw *draw, Placed *out) {
    const MoTechGpuPlacement *at = draw->pipeline.placement;
    const MoTechGpuSurface *mesh = motech_gpu_find(&soft->core.meshes, at->mesh);
    const bool posed = at->skin && draw->vertex_count > 0;
    const MoTechGpuVertex *poses =
        posed ? motech_gpu_pose(&soft->poses, &soft->core.shared, mesh, draw) : nullptr;
    MoTechGpuCorners *corners = &soft->poses.corners;
    out->first = soft->cut_count;
    const bool lost = posed && !poses;
    if (lost || !motech_gpu_corners_begin(corners, mesh, draw)) {
        return false;
    }
    for (size_t i = 0; i < draw->vertex_count; i += MOTECH_GPU_TRIANGLE_VERTICES) {
        MoTechGpuVertex polygon[CUT_CORNERS];
        for (size_t k = 0; k < MOTECH_GPU_TRIANGLE_VERTICES; k++) {
            polygon[k] =
                placed_corner(corners, at, mesh, poses, mesh->indices[draw->first_vertex + i + k]);
        }
        if (!append_triangle(soft, polygon)) {
            return false;
        }
    }
    size_t count = soft->cut_count - out->first;
    out->count = (uint32_t)count;
    return count <= UINT32_MAX;
}

/** Places the meshes of a pass once for all of its bands. False without memory. */
static bool place_meshes(MoTechGpuSoft *soft, const MoTechGpuPass *pass) {
    size_t count = pass->command->draw_count;
    soft->cut_count = 0;
    for (size_t i = 0; i < count; i++) {
        const MoTechGpuDraw *draw = &pass->command->draws[i];
        if (!draw->pipeline.placement) {
            continue;
        }
        if (count > soft->placed_capacity) {
            if (count > MAX_BYTES / sizeof(Placed)) {
                return false;
            }
            Placed *placed = (Placed *)realloc(soft->placed, count * sizeof(Placed));
            if (!placed) {
                return false;
            }
            soft->placed = placed;
            soft->placed_capacity = count;
        }
        if (!place_draw(soft, draw, &soft->placed[i])) {
            return false;
        }
    }
    return true;
}

/** The triangles that draw `i` of a pass rasterizes: those of its list, or the placed ones. */
static const MoTechGpuVertex *triangles_of(const MoTechGpuSoft *soft, const MoTechGpuPass *pass,
                                           size_t i, uint32_t *count) {
    const MoTechGpuDraw *draw = &pass->command->draws[i];
    if (!draw->pipeline.placement) {
        *count = draw->vertex_count;
        return draw->vertex_count > 0 ? pass->list->vertices + draw->first_vertex : nullptr;
    }
    *count = soft->placed[i].count;
    return *count > 0 ? soft->cut + soft->placed[i].first : nullptr;
}

/** The rows that the triangles of a draw can touch. It places the vertices as the rasterizer does
 * and leaves one row of margin on each side. A draw without a place has no rows. */
static Rows rows_of_draw(const MoTechGpuSoft *soft, const MoTechGpuPass *pass, size_t index) {
    int32_t height = pass->color->height;
    uint32_t count = 0;
    const MoTechGpuVertex *vertices = triangles_of(soft, pass, index, &count);
    bool clip = pass->command->draws[index].pipeline.space == MOTECH_GPU_SPACE_CLIP;
    double top = HUGE_VAL;
    double bottom = -HUGE_VAL;
    for (uint32_t i = 0; i < count; i++) {
        double y = (double)vertices[i].y;
        if (clip) {
            y = (0.5 - y * (1.0 / (double)vertices[i].w) * 0.5) * height;
        }
        top = fmin(top, y);
        bottom = fmax(bottom, y);
    }
    return (Rows){row_within(top - 1.0, height), row_within(bottom + 2.0, height)};
}

/** Finds the rows of each draw of a pass once for all of its bands. False without memory. */
static bool find_spans(MoTechGpuSoft *soft, const MoTechGpuPass *pass) {
    size_t count = pass->command->draw_count;
    if (count > soft->span_capacity) {
        if (count > MAX_BYTES / sizeof(Rows)) {
            return false;
        }
        Rows *spans = (Rows *)realloc(soft->spans, count * sizeof(Rows));
        if (!spans) {
            return false;
        }
        soft->spans = spans;
        soft->span_capacity = count;
    }
    for (size_t i = 0; i < count; i++) {
        soft->spans[i] = rows_of_draw(soft, pass, i);
    }
    return true;
}

/** True when a draw of these rows leaves a band as it is. */
static bool misses_band(Rows draw, Rows band) {
    return draw.first >= band.last || draw.last <= band.first;
}

/** Runs the clears of a pass and then its draws in the rows of one band. */
static void pass_band(void *context, uint32_t part) {
    const PassWork *work = (const PassWork *)context;
    const MoTechGpuPass *pass = work->pass;
    const MoTechGpuSurfaces *textures = &work->soft->core.textures;
    Rows band = band_of(pass->color->height, part, work->bands);
    clear_band(pass, band);
    for (size_t i = 0; i < pass->command->draw_count; i++) {
        if (work->spans && misses_band(work->spans[i], band)) {
            continue;
        }
        const MoTechGpuPipeline *p = &pass->command->draws[i].pipeline;
        MoTechGpuRaster job = {.color = pass->color,
                               .depth = pass->depth,
                               .pipeline = p,
                               .first_row = band.first,
                               .last_row = band.last};
        job.vertices = triangles_of(work->soft, pass, i, &job.vertex_count);
        if (p->textured) {
            job.texture = motech_gpu_find(textures, p->sampler.texture);
        }
        if (p->lightmapped) {
            job.lightmap = motech_gpu_find(textures, p->lightmap.texture);
        }
        motech_gpu_raster(&job);
    }
}

/** Runs a pass on the lent threads and counts it. */
static int soft_pass(void *device, const MoTechGpuPass *pass) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)device;
    [[maybe_unused]] const MoTechGpuPassCommand *c = pass->command;
    PassWork work = {.soft = soft,
                     .pass = pass,
                     .bands = band_count(soft, pass->color->width, pass->color->height)};
    if (!place_meshes(soft, pass)) {
        return motech_gpu_fail(&soft->core, MOTECH_ERR_NOMEM, "no memory for the placed vertices");
    }
    if (work.bands > 1 && c->draw_count > 0) {
        if (!find_spans(soft, pass)) {
            return motech_gpu_fail(&soft->core, MOTECH_ERR_NOMEM, "no memory for the draw rows");
        }
        work.spans = soft->spans;
    }
    share(soft, pass_band, &work, work.bands);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PASSES, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_CLEARS, (c->clears_color != 0) + (c->clears_depth != 0));
    for (size_t i = 0; i < c->draw_count; i++) {
        if (c->draws[i].vertex_count > 0) {
            MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PIPELINE_CHANGES, 1);
            MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
            MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, c->draws[i].vertex_count);
        }
    }
    return MOTECH_OK;
}

/** Reads the output size. */
static void soft_output_size(void *device, int32_t *width, int32_t *height) {
    const MoTechGpuSoft *soft = (const MoTechGpuSoft *)device;
    *width = soft->output_width;
    *height = soft->output_height;
}

/* Show. */

/** The texture of an overlay run and how it is sampled. */
typedef struct Picture {
    const MoTechGpuSurface *surface;
    bool linear;
    bool repeat; /* a place outside the texture wraps around */
} Picture;

/** Limits an index to the pixels of a side. */
static int32_t limited(int32_t i, int32_t side) {
    if (i < 0) {
        return 0;
    }
    return i < side ? i : side - 1;
}

/** Wraps an index into the pixels of a side. */
static int32_t wrapped(int32_t i, int32_t side) {
    int32_t rest = i % side;
    return rest < 0 ? rest + side : rest;
}

/** Reads one pixel of a picture, limited to its sides or wrapped into them. */
static MoTechGpuColor picture_pixel(const Picture *p, int32_t x, int32_t y) {
    const MoTechGpuSurface *s = p->surface;
    int32_t column = p->repeat ? wrapped(x, s->width) : limited(x, s->width);
    int32_t row = p->repeat ? wrapped(y, s->height) : limited(y, s->height);
    return motech_gpu_unpack(s->color[(size_t)row * (size_t)s->width + (size_t)column]);
}

/** Rounds a place in pixels down to an index. */
static int32_t floor_index(float at) {
    float whole = floorf(at);
    return (int32_t)whole;
}

/** Samples a picture at a place in pixels, nearest or bilinear. */
static MoTechGpuColor picture_sample(const Picture *p, float x, float y) {
    if (!p->linear) {
        return picture_pixel(p, floor_index(x + MOTECH_GPU_TIE), floor_index(y + MOTECH_GPU_TIE));
    }
    x -= 0.5f;
    y -= 0.5f;
    int32_t x0 = floor_index(x);
    int32_t y0 = floor_index(y);
    float across = x - (float)x0;
    MoTechGpuColor top =
        motech_gpu_mix(picture_pixel(p, x0, y0), picture_pixel(p, x0 + 1, y0), across);
    MoTechGpuColor low =
        motech_gpu_mix(picture_pixel(p, x0, y0 + 1), picture_pixel(p, x0 + 1, y0 + 1), across);
    return motech_gpu_mix(top, low, y - (float)y0);
}

/** The part of the clip that lies inside a block of the output. */
static MoTechGpuRect clipped_part(const MoTechGpuFrame *f, MoTechGpuRect b) {
    MoTechGpuRect a = f->clip;
    int32_t x0 = a.x > b.x ? a.x : b.x;
    int32_t y0 = a.y > b.y ? a.y : b.y;
    int32_t x1 = a.x + a.width < b.x + b.width ? a.x + a.width : b.x + b.width;
    int32_t y1 = a.y + a.height < b.y + b.height ? a.y + a.height : b.y + b.height;
    bool empty = x1 <= x0 || y1 <= y0;
    return empty ? (MoTechGpuRect){0, 0, 0, 0} : (MoTechGpuRect){x0, y0, x1 - x0, y1 - y0};
}

/** The captured pixel of a place on the output. */
static uint32_t *captured(const MoTechGpuFrame *f, int32_t x, int32_t y) {
    const MoTechGpuReadback *c = f->show->capture;
    return &c->pixels[(size_t)(y - c->rect.y) * (size_t)c->rect.width + (size_t)(x - c->rect.x)];
}

/** Rounds a place on the output up to the first pixel whose center lies at or past it. */
static int32_t first_center(double at, int32_t low, int32_t high) {
    double pixel = ceil(at - 0.5);
    if (!(pixel > low)) {
        return low;
    }
    return pixel < high ? (int32_t)pixel : high;
}

/** An overlay quad placed on the output in pixels. Doubles hold every int32_t pixel and every
 *  finite float quad, which floats do not. */
typedef struct PlacedQuad {
    const MoTechGpuOverlayQuad *quad;
    const Picture *texture; /* nullptr for none */
    float range;            /* of a distance field, or 0 */
    double left, top, width, height;
} PlacedQuad;

/** Limits a value to 0 to 1. */
static float unit(float v) {
    return fminf(fmaxf(v, 0.0f), 1.0f);
}

/** One overlay run with what all of its shapes share. */
typedef struct RunLook {
    const MoTechGpuFrame *frame;
    const MoTechGpuOverlayRun *run;
    const MoTechGpuSurface *surface; /* nullptr for none */
    const Picture *texture;          /* over the surface, or nullptr */
    MoTechGpuRect part;              /* the captured pixels that it may change */
} RunLook;

/** A texture place that a run reads, from 0 to 1. Without a repeat it stops at the edges. */
static float texture_place(const Picture *texture, float at) {
    return unit(texture->repeat ? at - floorf(at) : at);
}

/** The texel or the cover of a quad at the center of an output pixel times its color. */
static MoTechGpuColor quad_color(const PlacedQuad *p, int32_t x, int32_t y) {
    const MoTechGpuOverlayQuad *q = p->quad;
    MoTechGpuColor c = {1.0f, 1.0f, 1.0f, 1.0f};
    if (p->texture) {
        float u = q->u0 + (float)((x + 0.5 - p->left) / p->width) * (q->u1 - q->u0);
        float v = q->v0 + (float)((y + 0.5 - p->top) / p->height) * (q->v1 - q->v0);
        c = picture_sample(p->texture,
                           texture_place(p->texture, u) * (float)p->texture->surface->width,
                           texture_place(p->texture, v) * (float)p->texture->surface->height);
    }
    if (p->range > 0.0f) {
        float cover = unit((c.a - MOTECH_GPU_FIELD_EDGE) * p->range + 0.5f);
        c = (MoTechGpuColor){1.0f, 1.0f, 1.0f, cover};
    }
    return (MoTechGpuColor){unit(c.r * q->color[0]), unit(c.g * q->color[1]),
                            unit(c.b * q->color[2]), unit(c.a * q->color[ALPHA])};
}

/** Combines the color of a quad with the pixel below it. The output stays opaque. */
static uint32_t overlaid(uint32_t pixel, MoTechGpuColor c, uint32_t blend) {
    MoTechGpuColor below = motech_gpu_unpack(pixel);
    MoTechGpuColor mixed = motech_gpu_mix(below, c, c.a);
    if (blend == MOTECH_GPU_OVERLAY_BLEND_ADDITIVE) {
        mixed =
            (MoTechGpuColor){below.r + c.r * c.a, below.g + c.g * c.a, below.b + c.b * c.a, 1.0f};
    }
    mixed.a = 1.0f;
    return motech_gpu_pack(mixed);
}

/** Draws one overlay quad into the captured pixels. */
static void draw_quad(const RunLook *look, const MoTechGpuOverlayQuad *q) {
    const MoTechGpuShow *show = look->frame->show;
    MoTechGpuRect part = look->part;
    double scale_x = (double)show->dest.width / show->design_width;
    double scale_y = (double)show->dest.height / show->design_height;
    PlacedQuad placed = {.quad = q,
                         .texture = look->texture,
                         .range = motech_gpu_field_range(show, look->run, look->surface, q),
                         .left = show->dest.x + (double)q->x * scale_x,
                         .top = show->dest.y + (double)q->y * scale_y,
                         .width = (double)q->width * scale_x,
                         .height = (double)q->height * scale_y};
    int32_t x0 = first_center(placed.left, part.x, part.x + part.width);
    int32_t y0 = first_center(placed.top, part.y, part.y + part.height);
    int32_t x1 = first_center(placed.left + placed.width, part.x, part.x + part.width);
    int32_t y1 = first_center(placed.top + placed.height, part.y, part.y + part.height);
    for (int32_t y = y0; y < y1; y++) {
        for (int32_t x = x0; x < x1; x++) {
            uint32_t *pixel = captured(look->frame, x, y);
            *pixel = overlaid(*pixel, quad_color(&placed, x, y), look->run->blend);
        }
    }
}

/** The pipeline that draws the triangles of a run as the overlay program does. */
static MoTechGpuPipeline mesh_pipeline(const RunLook *look) {
    const MoTechGpuRect *origin = &look->frame->show->capture->rect;
    const MoTechGpuRect *part = &look->part;
    bool adds = look->run->blend == MOTECH_GPU_OVERLAY_BLEND_ADDITIVE;
    uint32_t wrap = look->run->repeat != 0 ? MOTECH_GPU_WRAP_REPEAT : MOTECH_GPU_WRAP_CLAMP;
    return (MoTechGpuPipeline){
        .one = 1.0f,
        .blend = {.enabled = 1,
                  .source = MOTECH_GPU_FACTOR_SOURCE_ALPHA,
                  .destination =
                      adds ? MOTECH_GPU_FACTOR_ONE : MOTECH_GPU_FACTOR_ONE_MINUS_SOURCE_ALPHA,
                  .source_scale = 1.0f},
        .color_mask = COLOR_ONLY,
        .textured = (uint32_t)(look->surface != nullptr),
        .sampler = {.linear = look->run->linear,
                    .wrap_u = wrap,
                    .wrap_v = wrap,
                    .alpha_from_texture = 1,
                    .uv_scale = 1.0f},
        .scissor = {part->x - origin->x, part->y - origin->y, part->width, part->height}};
}

/** Draws the triangles of a run into the captured pixels. */
static void draw_mesh(const RunLook *look) {
    const MoTechGpuShow *show = look->frame->show;
    const MoTechGpuOverlayRun *run = look->run;
    const MoTechGpuReadback *capture = show->capture;
    if (look->part.width == 0) {
        return; /* a scissor without sides would be the whole capture */
    }
    MoTechGpuSurface pixels = {.width = capture->rect.width,
                               .height = capture->rect.height,
                               .levels = 1,
                               .color = capture->pixels};
    MoTechGpuPipeline pipeline = mesh_pipeline(look);
    /* a nearest sample between two texels takes the same one as in a quad */
    bool nearest = look->surface && !run->linear;
    float tie_u = nearest ? MOTECH_GPU_TIE / (float)look->surface->width : 0.0f;
    float tie_v = nearest ? MOTECH_GPU_TIE / (float)look->surface->height : 0.0f;
    for (size_t i = 0; i < run->index_count; i += MOTECH_GPU_TRIANGLE_VERTICES) {
        MoTechGpuVertex corners[MOTECH_GPU_TRIANGLE_VERTICES];
        for (size_t k = 0; k < MOTECH_GPU_TRIANGLE_VERTICES; k++) {
            const MoTechGpuOverlayVertex *v = &run->vertices[run->indices[i + k]];
            MoTechGpuPlace at = motech_gpu_place(show, v, capture->rect.x, capture->rect.y);
            corners[k] = (MoTechGpuVertex){.x = at.x,
                                           .y = at.y,
                                           .w = 1.0f,
                                           .s = v->u + tie_u,
                                           .t = v->v + tie_v,
                                           .q = 1.0f,
                                           .r = v->color[0],
                                           .g = v->color[1],
                                           .b = v->color[2],
                                           .a = v->color[ALPHA]};
        }
        motech_gpu_raster(&(MoTechGpuRaster){.color = &pixels,
                                             .texture = look->surface,
                                             .pipeline = &pipeline,
                                             .vertices = corners,
                                             .vertex_count = MOTECH_GPU_TRIANGLE_VERTICES,
                                             .last_row = pixels.height});
    }
}

/** Draws every overlay run into the captured pixels. */
static void draw_overlay(const MoTechGpuSoft *soft, const MoTechGpuFrame *f, MoTechGpuRect part) {
    for (size_t i = 0; i < f->show->overlay_count; i++) {
        const MoTechGpuOverlayRun *run = &f->show->overlay[i];
        const MoTechGpuSurface *s =
            run->key != 0 ? motech_gpu_find(&soft->core.overlays, run->key) : nullptr;
        Picture texture = {.surface = s,
                           .linear = run->linear != 0 || run->field_spread > 0.0f,
                           .repeat = run->repeat != 0};
        RunLook look = {
            .frame = f, .run = run, .surface = s, .texture = s ? &texture : nullptr, .part = part};
        for (size_t k = 0; k < run->quad_count; k++) {
            draw_quad(&look, &run->quads[k]);
        }
        draw_mesh(&look);
    }
}

/** A show with a capture and the number of bands it is split into. */
typedef struct ShowWork {
    const MoTechGpuSoft *soft;
    const MoTechGpuFrame *frame;
    uint32_t bands;
} ShowWork;

/** Computes the captured pixels of one band. */
static void show_band(void *context, uint32_t part) {
    const ShowWork *work = (const ShowWork *)context;
    const MoTechGpuFrame *f = work->frame;
    const MoTechGpuReadback *capture = f->show->capture;
    size_t width = (size_t)capture->rect.width;
    Rows band = band_of(capture->rect.height, part, work->bands);
    MoTechGpuRect block = {capture->rect.x, capture->rect.y + band.first, capture->rect.width,
                           band.last - band.first};
    MoTechGpuRect clipped = clipped_part(f, block);
    bool whole = clipped.width == block.width && clipped.height == block.height;
    size_t end = (size_t)band.last * width;
    for (size_t i = (size_t)band.first * width; !(f->shown && whole) && i < end; i++) {
        capture->pixels[i] = BLACK;
    }
    if (f->shown) {
        motech_gpu_scale(f, clipped);
    }
    draw_overlay(work->soft, f, clipped);
}

/** Computes the captured pixels of a frame whose capture is on the upright output. */
static void show_upright(const MoTechGpuSoft *soft, const MoTechGpuFrame *f) {
    const MoTechGpuReadback *capture = f->show->capture;
    ShowWork work = {soft, f, band_count(soft, capture->rect.width, capture->rect.height)};
    share(soft, show_band, &work, work.bands);
}

/** Computes the whole upright picture and takes each captured pixel from where its turn put it. */
static int show_turned(MoTechGpuSoft *soft, const MoTechGpuFrame *f) {
    const MoTechGpuReadback *wanted = f->show->capture;
    size_t count = (size_t)f->width * (size_t)f->height;
    uint32_t *upright = (uint32_t *)calloc(count, sizeof(uint32_t));
    if (!upright) {
        return motech_gpu_fail(&soft->core, MOTECH_ERR_NOMEM, "no memory for the upright picture");
    }
    MoTechGpuReadback whole = *wanted;
    whole.rect = (MoTechGpuRect){0, 0, f->width, f->height};
    whole.pixels = upright;
    whole.pixel_count = count;
    MoTechGpuShow show = *f->show;
    show.capture = &whole;
    MoTechGpuFrame frame = *f;
    frame.show = &show;
    show_upright(soft, &frame);
    const MoTechOrientationPoint glass = {(float)f->glass_width, (float)f->glass_height};
    for (int32_t y = 0; y < wanted->rect.height; y++) {
        for (int32_t x = 0; x < wanted->rect.width; x++) {
            const MoTechOrientationPoint center = {(float)(wanted->rect.x + x) + 0.5f,
                                                   (float)(wanted->rect.y + y) + 0.5f};
            MoTechOrientationPoint at = {0.0f, 0.0f};
            /* the center of a pixel of the output lands on the center of an upright one */
            (void)motech_orientation_point(f->show->turns, glass, center, &at);
            wanted->pixels[(size_t)y * (size_t)wanted->rect.width + (size_t)x] =
                upright[(size_t)at.y * (size_t)f->width + (size_t)at.x];
        }
    }
    free(upright);
    return MOTECH_OK;
}

/** Computes the pixels of the capture. A show without one has nothing to compute. */
static int soft_show(void *device, const MoTechGpuFrame *f) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)device;
    if (!f->show->capture) {
        return MOTECH_OK;
    }
    if (f->show->turns != 0) {
        return show_turned(soft, f);
    }
    show_upright(soft, f);
    return MOTECH_OK;
}

/** The CPU has no GPU timer. */
static int soft_gpu_time([[maybe_unused]] void *device, [[maybe_unused]] uint64_t *ns) {
    return MOTECH_ERR_UNSUPPORTED;
}

/** Nothing outside the surfaces is lost with a context. */
static void soft_forget([[maybe_unused]] void *device) {
}

/** The software backend of the core. */
static const MoTechGpuBackend SOFT_BACKEND = {.begin = soft_begin,
                                              .make = soft_make,
                                              .borrow = soft_borrow,
                                              .make_mesh = soft_make_mesh,
                                              .color_mesh = soft_color_mesh,
                                              .drop = soft_drop,
                                              .keep = soft_keep,
                                              .upload = soft_upload,
                                              .copy = soft_copy,
                                              .show_depth = soft_show_depth,
                                              .pass = soft_pass,
                                              .read = soft_read,
                                              .output_size = soft_output_size,
                                              .show = soft_show,
                                              .gpu_time = soft_gpu_time,
                                              .forget = soft_forget};

MoTechGpuSoft *motech_gpu_soft_create(void) {
    MoTechGpuSoft *soft = (MoTechGpuSoft *)calloc(1, sizeof(MoTechGpuSoft));
    if (soft) {
        motech_gpu_core_init(&soft->core, &SOFT_BACKEND, soft);
        soft->core.surface_side = INT32_MAX;
        soft->core.output_side = INT32_MAX;
    }
    return soft;
}

void motech_gpu_soft_destroy(MoTechGpuSoft *soft) {
    if (soft) {
        motech_gpu_core_clear(&soft->core);
        free(soft->spans);
        free(soft->placed);
        free(soft->cut);
        motech_gpu_poses_clear(&soft->poses);
        free(soft);
    }
}

const MoTechGpuApi *motech_gpu_soft_api(const MoTechGpuSoft *soft) {
    return soft ? &soft->core.api : nullptr;
}

int motech_gpu_soft_set_output(MoTechGpuSoft *soft, int32_t width, int32_t height) {
    if (!soft || width < 1 || height < 1) {
        return MOTECH_ERR_INVALID;
    }
    soft->output_width = width;
    soft->output_height = height;
    return MOTECH_OK;
}

int motech_gpu_soft_set_workers(MoTechGpuSoft *soft, const MoTechWorkers *workers) {
    if (!soft) {
        return MOTECH_ERR_INVALID;
    }
    if (!workers) {
        soft->workers = (MoTechWorkers){.threads = 0};
        return MOTECH_OK;
    }
    int rc = motech_table_check(&workers->table, MOTECH_TABLE_BYTES_THROUGH(MoTechWorkers, run));
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!workers->run || workers->threads < 1 || workers->threads > MOTECH_WORKERS_MOST) {
        return MOTECH_ERR_INVALID;
    }
    soft->workers = *workers;
    return MOTECH_OK;
}
