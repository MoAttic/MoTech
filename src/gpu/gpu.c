#include "motech/gpu.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "motech/orientation.h"
#include "motech/profiler.h"

constexpr size_t FIRST_ROWS = 16;
constexpr uint32_t ALL_CHANNELS = 0xfu;
constexpr size_t COLOR_CHANNELS = 4;
constexpr size_t SHOW_BYTES = offsetof(MoTechGpuShow, capture) + sizeof(void *);

/** Reasons that several commands share. */
static const char *const UNKNOWN_TARGET = "no target has this name";
static const char *const UNKNOWN_TEXTURE = "no texture has this name";
static const char *const OUTSIDE = "the rectangle is empty or leaves its surface";
static const char *const WRONG_COUNT = "the pixels are missing or their count is wrong";

int motech_gpu_api_check(const MoTechGpuApi *api) {
    if (!api) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&api->table, MOTECH_TABLE_BYTES_THROUGH(MoTechGpuApi, error));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool work = api->replay && api->show && api->limits;
    bool state = api->gpu_time && api->forget && api->error;
    return work && state ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

int motech_gpu_fail(MoTechGpuCore *core, int status, const char *reason) {
    size_t length = strlen(reason);
    if (length >= sizeof core->reason) {
        length = sizeof core->reason - 1;
    }
    memcpy(core->reason, reason, length);
    core->reason[length] = 0;
    return status;
}

/* Names. */

/** The first row whose name is not below `name`. */
static size_t lower_row(const MoTechGpuSurfaces *surfaces, uint64_t name) {
    size_t low = 0;
    size_t high = surfaces->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (surfaces->rows[middle].name < name) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

MoTechGpuSurface *motech_gpu_find(const MoTechGpuSurfaces *surfaces, uint64_t name) {
    size_t at = lower_row(surfaces, name);
    return at < surfaces->count && surfaces->rows[at].name == name ? &surfaces->rows[at] : nullptr;
}

MoTechGpuSurface *motech_gpu_find_drawn(MoTechGpuSurfaces *surfaces, uint64_t name) {
    uint32_t *recent = &surfaces->recent[name % MOTECH_GPU_RECENT_ROWS];
    if (*recent < surfaces->count && surfaces->rows[*recent].name == name) {
        return &surfaces->rows[*recent];
    }
    MoTechGpuSurface *row = motech_gpu_find(surfaces, name);
    if (row) {
        *recent = (uint32_t)(row - surfaces->rows);
    }
    return row;
}

bool motech_gpu_reserve_row(MoTechGpuSurfaces *surfaces) {
    if (surfaces->count < surfaces->capacity) {
        return true;
    }
    size_t wanted = surfaces->capacity > 0 ? surfaces->capacity * 2 : FIRST_ROWS;
    MoTechGpuSurface *rows =
        (MoTechGpuSurface *)realloc(surfaces->rows, wanted * sizeof(MoTechGpuSurface));
    if (!rows) {
        return false;
    }
    surfaces->rows = rows;
    surfaces->capacity = wanted;
    return true;
}

void motech_gpu_file_surface(MoTechGpuSurfaces *surfaces, MoTechGpuSurface fresh) {
    size_t at = lower_row(surfaces, fresh.name);
    memmove(surfaces->rows + at + 1, surfaces->rows + at,
            (surfaces->count - at) * sizeof(MoTechGpuSurface));
    surfaces->rows[at] = fresh;
    surfaces->count++;
}

/** Gives a described surface its storage, from the title for a loan, and files it. */
static int add_surface(MoTechGpuCore *core, MoTechGpuSurfaces *surfaces, MoTechGpuSurface fresh,
                       const MoTechGpuBorrowCommand *loan) {
    if (!motech_gpu_reserve_row(surfaces)) {
        return motech_gpu_fail(core, MOTECH_ERR_NOMEM, "no memory for another name");
    }
    int rc = loan ? core->backend->borrow(core->device, &fresh, loan)
                  : core->backend->make(core->device, &fresh, surfaces == &core->targets);
    if (rc == MOTECH_OK) {
        motech_gpu_file_surface(surfaces, fresh);
    }
    return rc;
}

/** Drops the storage of a surface. That of a loan belongs to the title and stays. */
static void drop_storage(MoTechGpuCore *core, MoTechGpuSurface *surface) {
    if (!surface->borrowed) {
        core->backend->drop(core->device, surface);
    }
    free(surface->index_bones);
    surface->index_bones = nullptr;
}

void motech_gpu_remove_surface(MoTechGpuCore *core, MoTechGpuSurfaces *surfaces,
                               MoTechGpuSurface *row) {
    drop_storage(core, row);
    size_t at = (size_t)(row - surfaces->rows);
    memmove(row, row + 1, (surfaces->count - at - 1) * sizeof(MoTechGpuSurface));
    surfaces->count--;
}

/** Drops every surface of one kind. */
static void clear_surfaces(MoTechGpuCore *core, MoTechGpuSurfaces *surfaces) {
    for (size_t i = 0; i < surfaces->count; i++) {
        drop_storage(core, &surfaces->rows[i]);
    }
    free(surfaces->rows);
    *surfaces = (MoTechGpuSurfaces){.rows = nullptr};
}

void motech_gpu_core_clear(MoTechGpuCore *core) {
    clear_surfaces(core, &core->targets);
    clear_surfaces(core, &core->textures);
    clear_surfaces(core, &core->overlays);
    clear_surfaces(core, &core->meshes);
    motech_gpu_share_clear(&core->shared);
}

/* Checks. */

int32_t motech_gpu_level_side(int32_t side, uint32_t level) {
    while (level > 0 && side > 1) {
        side /= 2;
        level--;
    }
    return side;
}

/** True when a rectangle has pixels and lies inside a surface of the given sides. */
static bool inside(MoTechGpuRect r, int32_t width, int32_t height) {
    bool placed = r.x >= 0 && r.y >= 0;
    bool sized = r.width >= 1 && r.height >= 1;
    bool fits = (int64_t)r.x + r.width <= width && (int64_t)r.y + r.height <= height;
    return placed && sized && fits;
}

/** True when `count` is exactly the pixels of a grid. */
static bool count_is(size_t count, int32_t width, int32_t height) {
    return width >= 1 && height >= 1 && count == (uint64_t)width * (uint64_t)height;
}

int motech_gpu_check_name(MoTechGpuCore *core, const MoTechGpuSurfaces *surfaces, uint64_t name) {
    if (name == MOTECH_GPU_NO_NAME) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the name 0 is reserved");
    }
    if (motech_gpu_find(surfaces, name)) {
        return motech_gpu_fail(core, MOTECH_ERR_EXISTS, "the name is taken");
    }
    return MOTECH_OK;
}

/** Checks the name and the sides of a surface that a command creates. */
static int check_new(MoTechGpuCore *core, const MoTechGpuSurfaces *surfaces,
                     const MoTechGpuSurface *fresh) {
    int rc = motech_gpu_check_name(core, surfaces, fresh->name);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (fresh->width < 1 || fresh->height < 1) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "a side is below 1");
    }
    if (fresh->width > core->surface_side || fresh->height > core->surface_side) {
        return motech_gpu_fail(core, MOTECH_ERR_FULL, "a side is past the limit of the device");
    }
    return MOTECH_OK;
}

/** Counts the levels from a size down to 1 by 1. */
static uint32_t full_levels(int32_t width, int32_t height) {
    uint32_t levels = 1;
    for (int32_t side = width > height ? width : height; side > 1; side /= 2) {
        levels++;
    }
    return levels;
}

/** True when a blend names known terms and finite numbers. */
static bool blend_valid(const MoTechGpuBlend *b) {
    bool terms = b->equation <= MOTECH_GPU_BLEND_REVERSE_SUBTRACT &&
                 b->source <= MOTECH_GPU_FACTOR_DESTINATION_COLOR &&
                 b->destination <= MOTECH_GPU_FACTOR_DESTINATION_COLOR;
    return terms && isfinite(b->constant) && isfinite(b->source_scale);
}

/** True when a sampler names known modes, finite numbers and limits of 0 or more. */
static bool sampler_valid(const MoTechGpuSampler *s) {
    bool modes = s->wrap_u <= MOTECH_GPU_WRAP_REGION_REPEAT &&
                 s->wrap_v <= MOTECH_GPU_WRAP_REGION_REPEAT &&
                 s->function <= MOTECH_GPU_TEX_HIGHLIGHT2;
    bool across = s->min_u >= 0 && s->max_u >= 0;
    bool down = s->min_v >= 0 && s->max_v >= 0;
    bool numbers = isfinite(s->lod_bias) && isfinite(s->uv_scale) && s->uv_scale > 0.0f;
    bool limits = across && down;
    return modes && limits && numbers;
}

/** True when a sampler only modulates, which is all a lightmap does. */
static bool lightmap_valid(const MoTechGpuSampler *s) {
    bool modulates = s->function == MOTECH_GPU_TEX_MODULATE && !s->alpha_from_texture;
    return modulates && sampler_valid(s);
}

/** True when the samplers that a draw reads are in range. */
static bool samplers_valid(const MoTechGpuPipeline *p) {
    bool sampled = !p->textured || sampler_valid(&p->sampler);
    bool lit = !p->lightmapped || lightmap_valid(&p->lightmap);
    return sampled && lit;
}

/** True when every channel of the fog color is finite. */
static bool fog_finite(const MoTechGpuPipeline *p) {
    return isfinite(p->fog_color[0]) && isfinite(p->fog_color[1]) && isfinite(p->fog_color[2]);
}

/** True when every field of a pipeline that a draw reads is in range. */
static bool pipeline_valid(const MoTechGpuPipeline *p) {
    bool compares = p->alpha_compare <= MOTECH_GPU_COMPARE_NOT_EQUAL &&
                    p->depth_compare <= MOTECH_GPU_COMPARE_NOT_EQUAL;
    bool modes = p->space <= MOTECH_GPU_SPACE_CLIP && compares && p->color_mask <= ALL_CHANNELS;
    bool scaled = p->one > 0.0f && p->one <= 1.0f && isfinite(p->alpha_reference);
    bool scissor = p->scissor.width >= 0 && p->scissor.height >= 0;
    bool fields = modes && scaled && fog_finite(p);
    bool bounded = fields && scissor;
    return bounded && blend_valid(&p->blend) && samplers_valid(p);
}

/** Checks the range of a draw against its list, or its placement. */
static int check_range(MoTechGpuCore *core, const MoTechGpuPass *pass, const MoTechGpuDraw *draw) {
    if (draw->pipeline.placement) {
        return motech_gpu_check_placed(core, draw);
    }
    if (draw->vertex_count % MOTECH_GPU_TRIANGLE_VERTICES != 0 ||
        (uint64_t)draw->first_vertex + draw->vertex_count > pass->list->vertex_count) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "a draw leaves the vertices of its list or cuts a triangle");
    }
    return MOTECH_OK;
}

/** Checks one draw against the list and the surfaces it needs. */
static int check_draw(MoTechGpuCore *core, const MoTechGpuPass *pass, const MoTechGpuDraw *draw) {
    const MoTechGpuPipeline *p = &draw->pipeline;
    int rc = check_range(core, pass, draw);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!pipeline_valid(p)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "a pipeline field is out of range");
    }
    bool uses_depth = p->depth_test || p->depth_write;
    if (uses_depth && !pass->depth) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "a draw needs depth and the pass has none");
    }
    bool lost = p->textured && !motech_gpu_find_drawn(&core->textures, p->sampler.texture);
    bool unlit = p->lightmapped && !motech_gpu_find_drawn(&core->textures, p->lightmap.texture);
    if (lost || unlit) {
        return motech_gpu_fail(core, MOTECH_ERR_NOT_FOUND, UNKNOWN_TEXTURE);
    }
    return MOTECH_OK;
}

/** Checks the clears of a pass and every draw. */
static int check_pass(MoTechGpuCore *core, const MoTechGpuPass *pass) {
    const MoTechGpuPassCommand *c = pass->command;
    bool in_range = c->clear_depth >= 0.0f && c->clear_depth <= 1.0f;
    bool unusable = !pass->depth || !in_range;
    if (c->clears_depth && unusable) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "a depth clear has no depth target or is not from 0 to 1");
    }
    if (c->draw_count > 0 && !c->draws) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the draws are missing");
    }
    for (size_t i = 0; i < c->draw_count; i++) {
        int rc = check_draw(core, pass, &c->draws[i]);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

/* Commands. */

/** Finds a target that the device made, which is the only kind that a command reads or writes. */
static int find_owned(MoTechGpuCore *core, uint32_t name, MoTechGpuSurface **out) {
    *out = motech_gpu_find(&core->targets, name);
    if (!*out) {
        return motech_gpu_fail(core, MOTECH_ERR_NOT_FOUND, UNKNOWN_TARGET);
    }
    if ((*out)->borrowed) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "a borrowed target is only shown");
    }
    return MOTECH_OK;
}

/** Names a target over a texture of the title. */
static int borrow_target(MoTechGpuCore *core, const MoTechGpuBorrowCommand *c) {
    MoTechGpuSurface fresh = {.name = c->target,
                              .width = c->width,
                              .height = c->height,
                              .levels = 1,
                              .borrowed = true,
                              .bottom_up = c->bottom_up != 0};
    int rc = check_new(core, &core->targets, &fresh);
    if (rc == MOTECH_OK && c->bottom_up > 1) {
        rc = motech_gpu_fail(core, MOTECH_ERR_INVALID, "bottom_up is not 0 or 1");
    }
    return rc == MOTECH_OK ? add_surface(core, &core->targets, fresh, c) : rc;
}

/** Creates a target. */
static int create_target(MoTechGpuCore *core, const MoTechGpuTargetCommand *c) {
    MoTechGpuSurface fresh = {.name = c->target,
                              .width = c->width,
                              .height = c->height,
                              .levels = 1,
                              .with_depth = c->with_depth != 0};
    int rc = check_new(core, &core->targets, &fresh);
    return rc == MOTECH_OK ? add_surface(core, &core->targets, fresh, nullptr) : rc;
}

/** Gives a target another size and keeps what both sizes share. */
static int resize_target(MoTechGpuCore *core, const MoTechGpuTargetCommand *c) {
    MoTechGpuSurface *old = nullptr;
    int rc = find_owned(core, c->target, &old);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechGpuSurfaces none = {.rows = nullptr};
    MoTechGpuSurface fresh = {.name = old->name,
                              .width = c->width,
                              .height = c->height,
                              .levels = 1,
                              .with_depth = old->with_depth};
    rc = check_new(core, &none, &fresh);
    if (rc == MOTECH_OK) {
        rc = core->backend->make(core->device, &fresh, true);
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = core->backend->keep(core->device, old, &fresh);
    core->backend->drop(core->device, rc == MOTECH_OK ? old : &fresh);
    if (rc == MOTECH_OK) {
        *old = fresh;
    }
    return rc;
}

/** Destroys a target or a texture. */
static int destroy(MoTechGpuCore *core, MoTechGpuSurfaces *surfaces, uint32_t name) {
    MoTechGpuSurface *row = motech_gpu_find(surfaces, name);
    if (!row) {
        return motech_gpu_fail(core, MOTECH_ERR_NOT_FOUND,
                               surfaces == &core->targets ? UNKNOWN_TARGET : UNKNOWN_TEXTURE);
    }
    motech_gpu_remove_surface(core, surfaces, row);
    return MOTECH_OK;
}

/** Creates a texture with its levels. */
static int create_texture(MoTechGpuCore *core, const MoTechGpuTextureCommand *c) {
    MoTechGpuSurface fresh = {
        .name = c->texture, .width = c->width, .height = c->height, .levels = c->levels};
    int rc = check_new(core, &core->textures, &fresh);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (c->levels < 1 || c->levels > full_levels(c->width, c->height)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the size does not have that many levels");
    }
    return add_surface(core, &core->textures, fresh, nullptr);
}

/** Uploads into one level of a texture. */
static int upload_texture(MoTechGpuCore *core, const MoTechGpuUploadCommand *c) {
    const MoTechGpuSurface *texture = motech_gpu_find(&core->textures, c->name);
    if (!texture) {
        return motech_gpu_fail(core, MOTECH_ERR_NOT_FOUND, UNKNOWN_TEXTURE);
    }
    if (c->level >= texture->levels) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the texture has no such level");
    }
    if (!inside(c->rect, motech_gpu_level_side(texture->width, c->level),
                motech_gpu_level_side(texture->height, c->level))) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, OUTSIDE);
    }
    if (!c->pixels || !count_is(c->pixel_count, c->rect.width, c->rect.height)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, WRONG_COUNT);
    }
    MoTechGpuUploadCommand whole = *c;
    whole.grid_width = c->rect.width;
    whole.grid_height = c->rect.height;
    return core->backend->upload(core->device, texture, &whole, false);
}

/** Uploads a grid that is stretched over a rectangle of a target. */
static int upload_target(MoTechGpuCore *core, const MoTechGpuUploadCommand *c) {
    MoTechGpuSurface *target = nullptr;
    int rc = find_owned(core, c->name, &target);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!inside(c->rect, target->width, target->height)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, OUTSIDE);
    }
    if (!c->pixels || !count_is(c->pixel_count, c->grid_width, c->grid_height)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, WRONG_COUNT);
    }
    MoTechGpuUploadCommand whole = *c;
    whole.level = 0;
    return core->backend->upload(core->device, target, &whole, true);
}

/** Copies pixels of a target into a texture. */
static int copy_target(MoTechGpuCore *core, const MoTechGpuCopyCommand *c) {
    MoTechGpuSurface *target = nullptr;
    int rc = find_owned(core, c->target, &target);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechGpuSurface *texture = motech_gpu_find(&core->textures, c->texture);
    if (!texture) {
        return motech_gpu_fail(core, MOTECH_ERR_NOT_FOUND, UNKNOWN_TEXTURE);
    }
    if (!inside(c->rect, target->width, target->height) || c->rect.width > texture->width ||
        c->rect.height > texture->height) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, OUTSIDE);
    }
    return core->backend->copy(core->device, target, texture, c->rect);
}

/** Shows the depth plane of a target in the color of another one. */
static int show_depth(MoTechGpuCore *core, const MoTechGpuDepthCommand *c) {
    MoTechGpuSurface *color = nullptr;
    MoTechGpuSurface *depth = nullptr;
    int rc = find_owned(core, c->color, &color);
    if (rc == MOTECH_OK) {
        rc = find_owned(core, c->depth, &depth);
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!depth->with_depth || depth == color) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "the depth target has no depth or is the color target");
    }
    if (!inside(c->rect, depth->width, depth->height)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, OUTSIDE);
    }
    return core->backend->show_depth(core->device, color, depth, c->rect);
}

/** True when a surface can hold the depth of a color target. */
static bool depth_fits(const MoTechGpuSurface *depth, const MoTechGpuSurface *color) {
    return depth->with_depth && depth->width == color->width && depth->height == color->height;
}

/** Checks a pass and runs it. */
static int run_pass(MoTechGpuCore *core, const MoTechGpuPassCommand *c, const MoTechGpuList *list) {
    MoTechGpuSurface *color = nullptr;
    MoTechGpuSurface *depth = nullptr;
    int rc = find_owned(core, c->color, &color);
    if (rc == MOTECH_OK && c->depth != MOTECH_GPU_NO_NAME) {
        rc = find_owned(core, c->depth, &depth);
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechGpuPass pass = {.command = c, .list = list, .color = color, .depth = depth};
    if (pass.depth && !depth_fits(pass.depth, pass.color)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "the depth target has no depth or another size");
    }
    rc = check_pass(core, &pass);
    return rc == MOTECH_OK ? core->backend->pass(core->device, &pass) : rc;
}

/** Checks the destination of a readback against the surface it reads. */
static int check_readback(MoTechGpuCore *core, const MoTechGpuReadback *c, int32_t width,
                          int32_t height) {
    if (!c->done) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the readback has no done callback");
    }
    if (!inside(c->rect, width, height)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, OUTSIDE);
    }
    if (!c->pixels || !count_is(c->pixel_count, c->rect.width, c->rect.height)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, WRONG_COUNT);
    }
    return MOTECH_OK;
}

/** Copies pixels of a target out and calls back on success. The caller calls back on failure. */
static int read_target(MoTechGpuCore *core, const MoTechGpuReadback *c) {
    MoTechGpuSurface *target = nullptr;
    int rc = find_owned(core, c->target, &target);
    if (rc == MOTECH_OK) {
        rc = check_readback(core, c, target->width, target->height);
    }
    if (rc == MOTECH_OK) {
        rc = core->backend->read(core->device, target, c);
    }
    if (rc == MOTECH_OK) {
        c->done(c->user, MOTECH_OK);
    }
    return rc;
}

/** True for a command that a device which only shows also runs. */
static bool serves_shows(uint32_t kind) {
    return kind == MOTECH_GPU_BORROW_TARGET || kind == MOTECH_GPU_DESTROY_TARGET;
}

/** Runs a command that moves pixels into a surface, or passes on one of a static mesh. */
static int run_transfer(MoTechGpuCore *core, const MoTechGpuCommand *c) {
    switch (c->kind) {
    case MOTECH_GPU_UPLOAD_TEXTURE:
        return upload_texture(core, &c->as.upload);
    case MOTECH_GPU_UPLOAD_TARGET:
        return upload_target(core, &c->as.upload);
    case MOTECH_GPU_COPY_TARGET:
        return copy_target(core, &c->as.copy);
    case MOTECH_GPU_SHOW_DEPTH:
        return show_depth(core, &c->as.depth);
    default:
        return motech_gpu_run_mesh(core, c);
    }
}

/** Runs one command that the device serves. */
static int run_served(MoTechGpuCore *core, const MoTechGpuCommand *c, const MoTechGpuList *list) {
    switch (c->kind) {
    case MOTECH_GPU_BORROW_TARGET:
        return borrow_target(core, &c->as.borrow);
    case MOTECH_GPU_CREATE_TARGET:
        return create_target(core, &c->as.target);
    case MOTECH_GPU_RESIZE_TARGET:
        return resize_target(core, &c->as.target);
    case MOTECH_GPU_DESTROY_TARGET:
        return destroy(core, &core->targets, c->as.target.target);
    case MOTECH_GPU_CREATE_TEXTURE:
        return create_texture(core, &c->as.texture);
    case MOTECH_GPU_DESTROY_TEXTURE:
        return destroy(core, &core->textures, c->as.texture.texture);
    case MOTECH_GPU_PASS:
        return run_pass(core, &c->as.pass, list);
    case MOTECH_GPU_READBACK:
        return read_target(core, &c->as.readback);
    default:
        return run_transfer(core, c);
    }
}

/** Runs one command, or refuses one that the device does not serve. */
static int run_command(MoTechGpuCore *core, const MoTechGpuCommand *c, const MoTechGpuList *list) {
    if (core->backend->shows_only && !serves_shows(c->kind)) {
        return motech_gpu_fail(core, MOTECH_ERR_UNSUPPORTED,
                               "this device only shows borrowed targets");
    }
    return run_served(core, c, list);
}

/** Says in plain words what a command of a kind does, for the error text. */
static const char *command_words(uint32_t kind) {
    static const char *const words[MOTECH_GPU_SHOW_DEPTH + 1] = {
        "command",         "create target",  "resize target", "destroy target", "create texture",
        "destroy texture", "upload texture", "upload target", "copy target",    "pass",
        "readback",        "borrow target",  "create mesh",   "color mesh",     "destroy mesh",
        "show depth"};
    return words[kind <= MOTECH_GPU_SHOW_DEPTH ? kind : 0];
}

/** Writes the error text of a refusal from the place it happened and the kept reason. */
static void write_error(MoTechGpuCore *core, const char *place, size_t index) {
    int wrote = snprintf(core->error, sizeof core->error, "%s at index %zu: %s", place, index,
                         core->reason);
    if (wrote < 0) {
        core->error[0] = 0;
    }
}

/** Calls every readback from `first` on back with the failure that keeps it from running. */
static void fail_readbacks(const MoTechGpuList *list, size_t first, int status) {
    for (size_t i = first; i < list->command_count; i++) {
        const MoTechGpuCommand *c = &list->commands[i];
        if (c->kind == MOTECH_GPU_READBACK && c->as.readback.done) {
            c->as.readback.done(c->as.readback.user, status);
        }
    }
}

/** Checks the vertices of a list, gathers what its draws share and hands both to the backend. */
static int begin_list(MoTechGpuCore *core, const MoTechGpuList *list) {
    if (list->vertex_count > 0 && !list->vertices) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the vertices are missing");
    }
    if (list->vertex_count > INT32_MAX) {
        return motech_gpu_fail(core, MOTECH_ERR_FULL, "one list holds too many vertices");
    }
    int rc = motech_gpu_check_vertices(core, list->vertices, list->vertex_count);
    if (rc == MOTECH_OK && !core->backend->shows_only && !motech_gpu_share(&core->shared, list)) {
        rc = motech_gpu_fail(core, MOTECH_ERR_NOMEM, "no memory for what the draws share");
    }
    return rc == MOTECH_OK ? core->backend->begin(core->device, list) : rc;
}

/** Runs the commands of a list that began, then ends it. The first failure is the one told. */
static int run_list(MoTechGpuCore *core, const MoTechGpuList *list) {
    int rc = MOTECH_OK;
    for (size_t i = 0; i < list->command_count && rc == MOTECH_OK; i++) {
        rc = run_command(core, &list->commands[i], list);
        if (rc != MOTECH_OK) {
            write_error(core, command_words(list->commands[i].kind), i);
            fail_readbacks(list, i, rc);
        }
    }
    int ended = core->backend->end ? core->backend->end(core->device) : MOTECH_OK;
    if (rc == MOTECH_OK && ended != MOTECH_OK) {
        rc = ended;
        write_error(core, "the end of a list", list->command_count);
    }
    return rc;
}

/** Checks the prefix of a list and that its commands are there. */
static int check_list(const MoTechGpuList *list) {
    if (!list) {
        return MOTECH_ERR_INVALID;
    }
    int rc =
        motech_table_check(&list->table, MOTECH_TABLE_BYTES_THROUGH(MoTechGpuList, vertex_count));
    if (rc == MOTECH_OK && list->command_count > 0 && !list->commands) {
        return MOTECH_ERR_INVALID;
    }
    return rc;
}

/** The replay callback of every device. */
static int core_replay(void *self, const MoTechGpuList *list) {
    MoTechGpuCore *core = (MoTechGpuCore *)self;
    if (!core) {
        return MOTECH_ERR_INVALID;
    }
    int rc = check_list(list);
    if (!list || rc != MOTECH_OK) {
        (void)motech_gpu_fail(core, rc, "the list, its commands or its prefix are refused");
        write_error(core, "list", 0);
        return rc;
    }
    rc = begin_list(core, list);
    if (rc != MOTECH_OK) {
        write_error(core, "list", 0);
        fail_readbacks(list, 0, rc);
        return rc;
    }
    MOTECH_PROFILE_BEGIN(replay_zone, "List Replay", MOTECH_PROFILE_TAG_GPU, MOTECH_PROFILE_CPU);
    rc = run_list(core, list);
    MOTECH_PROFILE_END(replay_zone);
    return rc;
}

/* Show. */

/** Looks up the targets of a show and checks what it reads of them. */
static int check_shown(MoTechGpuCore *core, MoTechGpuFrame *frame) {
    const MoTechGpuShow *show = frame->show;
    if (show->target == MOTECH_GPU_NO_NAME) {
        return MOTECH_OK;
    }
    frame->shown = motech_gpu_find(&core->targets, show->target);
    frame->other = show->other_field == MOTECH_GPU_NO_NAME
                       ? frame->shown
                       : motech_gpu_find(&core->targets, show->other_field);
    if (!frame->shown || !frame->other) {
        return motech_gpu_fail(core, MOTECH_ERR_NOT_FOUND, UNKNOWN_TARGET);
    }
    bool same_size =
        frame->other->width == frame->shown->width && frame->other->height == frame->shown->height;
    bool woven = same_size && frame->other->bottom_up == frame->shown->bottom_up;
    if (!woven || show->parity > 1) {
        return motech_gpu_fail(
            core, MOTECH_ERR_INVALID,
            "the other field has another size or row order, or the parity is not 0 or 1");
    }
    if (!inside(show->source, frame->shown->width, frame->shown->height)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, OUTSIDE);
    }
    if (!(show->brightness >= 0.0f && show->brightness <= 1.0f)) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the brightness is not from 0 to 1");
    }
    return MOTECH_OK;
}

/** True when a quad is finite and has no negative side. */
static bool quad_valid(const MoTechGpuOverlayQuad *q) {
    float sum = q->x * 0.0f + q->y * 0.0f + q->width * 0.0f + q->height * 0.0f;
    sum += q->u0 * 0.0f + q->v0 * 0.0f + q->u1 * 0.0f + q->v1 * 0.0f;
    for (size_t i = 0; i < COLOR_CHANNELS; i++) {
        sum += q->color[i] * 0.0f;
    }
    return sum == 0.0f && q->width >= 0.0f && q->height >= 0.0f;
}

/** True when every field of a mesh corner is finite. */
static bool corner_valid(const MoTechGpuOverlayVertex *v) {
    float sum = v->x * 0.0f + v->y * 0.0f + v->u * 0.0f + v->v * 0.0f;
    for (size_t i = 0; i < COLOR_CHANNELS; i++) {
        sum += v->color[i] * 0.0f;
    }
    return sum == 0.0f;
}

/** Checks the triangles of one overlay run. */
static int check_mesh(MoTechGpuCore *core, const MoTechGpuOverlayRun *run) {
    bool lost_vertices = run->vertex_count > 0 && !run->vertices;
    bool lost_indices = run->index_count > 0 && !run->indices;
    if (lost_vertices || lost_indices) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "the vertices or the indices of an overlay run are missing");
    }
    if (run->index_count % MOTECH_GPU_TRIANGLE_VERTICES != 0) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "the indices of an overlay run are not three for each triangle");
    }
    if (run->index_count > 0 && run->field_spread > 0.0f) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "an overlay run has a field spread and triangles");
    }
    for (size_t i = 0; i < run->index_count; i++) {
        if (run->indices[i] >= run->vertex_count) {
            return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                                   "an index of an overlay run is past its vertices");
        }
    }
    for (size_t i = 0; i < run->vertex_count; i++) {
        if (!corner_valid(&run->vertices[i])) {
            return motech_gpu_fail(core, MOTECH_ERR_INVALID, "an overlay vertex is not finite");
        }
    }
    return MOTECH_OK;
}

/** Checks the quads of one overlay run. */
static int check_quads(MoTechGpuCore *core, const MoTechGpuOverlayRun *run) {
    if (run->quad_count > 0 && !run->quads) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the quads of an overlay run are missing");
    }
    for (size_t i = 0; i < run->quad_count; i++) {
        if (!quad_valid(&run->quads[i])) {
            return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                                   "an overlay quad is not finite or has a negative side");
        }
    }
    return MOTECH_OK;
}

/** Checks one overlay run: its field, its blend, its shapes and the texture it brings or names. */
static int check_run(MoTechGpuCore *core, const MoTechGpuOverlayRun *run) {
    if (!isfinite(run->field_spread) || run->field_spread < 0.0f) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "the field spread of an overlay run is negative or not finite");
    }
    if (run->field_spread > 0.0f && run->key == 0) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "an overlay run has a field spread and no texture");
    }
    if (run->blend > MOTECH_GPU_OVERLAY_BLEND_ADDITIVE) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the blend of an overlay run is unknown");
    }
    int rc = check_quads(core, run);
    if (rc == MOTECH_OK) {
        rc = check_mesh(core, run);
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (run->key == 0 || motech_gpu_find(&core->overlays, run->key)) {
        return MOTECH_OK;
    }
    if (!run->texels) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "an overlay run brings no texels for a new key");
    }
    MoTechGpuSurface fresh = {
        .name = run->key, .width = run->texture_width, .height = run->texture_height};
    return check_new(core, &core->overlays, &fresh);
}

/** Checks the overlay of a show. */
static int check_overlay(MoTechGpuCore *core, const MoTechGpuShow *show) {
    if (show->overlay_count == 0) {
        return MOTECH_OK;
    }
    if (!show->overlay || show->design_width < 1 || show->design_height < 1) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID,
                               "the overlay is missing or its design space is empty");
    }
    for (size_t i = 0; i < show->overlay_count; i++) {
        int rc = check_run(core, &show->overlay[i]);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

/** Uploads the texture of one run unless the device holds its key. */
static int load_run(MoTechGpuCore *core, const MoTechGpuOverlayRun *run) {
    if (run->key == 0 || motech_gpu_find(&core->overlays, run->key)) {
        return MOTECH_OK;
    }
    MoTechGpuSurface fresh = {
        .name = run->key, .width = run->texture_width, .height = run->texture_height, .levels = 1};
    int rc = add_surface(core, &core->overlays, fresh, nullptr);
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechGpuUploadCommand up = {.rect = {0, 0, fresh.width, fresh.height},
                                 .grid_width = fresh.width,
                                 .grid_height = fresh.height,
                                 .pixels = run->texels,
                                 .pixel_count = (size_t)fresh.width * (size_t)fresh.height};
    MoTechGpuSurface *held = motech_gpu_find(&core->overlays, run->key);
    rc = core->backend->upload(core->device, held, &up, false);
    if (rc != MOTECH_OK) {
        motech_gpu_remove_surface(core, &core->overlays,
                                  held); /* the key stays new for the next show */
    }
    return rc;
}

/** Uploads the texture of every new key of a show. */
static int load_overlay(MoTechGpuCore *core, const MoTechGpuShow *show) {
    for (size_t i = 0; i < show->overlay_count; i++) {
        int rc = load_run(core, &show->overlay[i]);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

/** The part of dest that lies on the output, or zero sides. */
static MoTechGpuRect clip_dest(MoTechGpuRect dest, int32_t width, int32_t height) {
    int64_t right = (int64_t)dest.x + dest.width;
    int64_t bottom = (int64_t)dest.y + dest.height;
    int64_t x0 = dest.x > 0 ? dest.x : 0;
    int64_t y0 = dest.y > 0 ? dest.y : 0;
    int64_t x1 = right < width ? right : width;
    int64_t y1 = bottom < height ? bottom : height;
    if (x1 <= x0 || y1 <= y0) {
        return (MoTechGpuRect){0, 0, 0, 0};
    }
    return (MoTechGpuRect){(int32_t)x0, (int32_t)y0, (int32_t)(x1 - x0), (int32_t)(y1 - y0)};
}

/** Reads the size of the output and gives the frame that of the upright one. */
static int size_show(MoTechGpuCore *core, MoTechGpuFrame *frame) {
    const MoTechGpuShow *show = frame->show;
    core->backend->output_size(core->device, &frame->glass_width, &frame->glass_height);
    if (frame->glass_width < 1 || frame->glass_height < 1) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the output has no size");
    }
    if (motech_orientation_size(show->turns, frame->glass_width, frame->glass_height, &frame->width,
                                &frame->height) != MOTECH_OK) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "the turns are not from 0 to 3");
    }
    if (frame->width > core->output_side || frame->height > core->output_side) {
        return motech_gpu_fail(core, MOTECH_ERR_FULL, "the output is past the limit of the device");
    }
    return MOTECH_OK;
}

/** Checks everything a show names and fills the frame for the backend. */
static int check_show(MoTechGpuCore *core, MoTechGpuFrame *frame) {
    const MoTechGpuShow *show = frame->show;
    int rc = size_show(core, frame);
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool draws = show->target != MOTECH_GPU_NO_NAME || show->overlay_count > 0;
    bool flat = show->dest.width < 1 || show->dest.height < 1;
    if (draws && flat) {
        return motech_gpu_fail(core, MOTECH_ERR_INVALID, "dest has no size");
    }
    frame->clip = clip_dest(show->dest, frame->width, frame->height);
    rc = check_shown(core, frame);
    if (rc == MOTECH_OK) {
        rc = check_overlay(core, show);
    }
    if (rc == MOTECH_OK && show->capture) {
        rc = check_readback(core, show->capture, frame->glass_width, frame->glass_height);
    }
    return rc;
}

/** The show callback of every device. */
static int core_show(void *self, const MoTechGpuShow *show) {
    MoTechGpuCore *core = (MoTechGpuCore *)self;
    if (!core) {
        return MOTECH_ERR_INVALID;
    }
    int rc = show ? motech_table_check(&show->table, SHOW_BYTES) : MOTECH_ERR_INVALID;
    if (!show || rc != MOTECH_OK) {
        (void)motech_gpu_fail(core, rc, "the show is missing or its prefix is refused");
        write_error(core, "show", 0);
        return rc;
    }
    MoTechGpuFrame frame = {.show = show};
    rc = check_show(core, &frame);
    if (rc == MOTECH_OK) {
        rc = load_overlay(core, show);
    }
    if (rc == MOTECH_OK) {
        MOTECH_PROFILE_BEGIN(show_zone, "Picture Show", MOTECH_PROFILE_TAG_GPU, MOTECH_PROFILE_CPU);
        rc = core->backend->show(core->device, &frame);
        MOTECH_PROFILE_END(show_zone);
    }
    if (rc != MOTECH_OK) {
        write_error(core, "show", 0);
    }
    if (show->capture && show->capture->done) {
        show->capture->done(show->capture->user, rc);
    }
    return rc;
}

/* The other callbacks. */

/** The limits callback of every device. */
static int core_limits(void *self, MoTechGpuLimits *out) {
    const MoTechGpuCore *core = (const MoTechGpuCore *)self;
    if (!core || !out) {
        return MOTECH_ERR_INVALID;
    }
    int rc =
        motech_table_check(&out->table, MOTECH_TABLE_BYTES_THROUGH(MoTechGpuLimits, output_side));
    if (rc == MOTECH_OK) {
        out->surface_side = core->surface_side;
        out->output_side = core->output_side;
    }
    return rc;
}

/** The gpu_time callback of every device. */
static int core_gpu_time(void *self, uint64_t *ns) {
    const MoTechGpuCore *core = (const MoTechGpuCore *)self;
    return core && ns ? core->backend->gpu_time(core->device, ns) : MOTECH_ERR_INVALID;
}

/** The forget callback of every device. */
static void core_forget(void *self) {
    MoTechGpuCore *core = (MoTechGpuCore *)self;
    if (core) {
        core->backend->forget(core->device);
        motech_gpu_core_clear(core);
    }
}

/** The error callback of every device. */
static const char *core_error(void *self) {
    const MoTechGpuCore *core = (const MoTechGpuCore *)self;
    return core ? core->error : "";
}

void motech_gpu_core_init(MoTechGpuCore *core, const MoTechGpuBackend *backend, void *device) {
    *core = (MoTechGpuCore){.backend = backend, .device = device};
    core->api = (MoTechGpuApi){.table = MOTECH_TABLE_HEADER(MoTechGpuApi),
                               .self = core,
                               .replay = core_replay,
                               .show = core_show,
                               .limits = core_limits,
                               .gpu_time = core_gpu_time,
                               .forget = core_forget,
                               .error = core_error};
}

void motech_gpu_stretch(const MoTechGpuUploadCommand *up, uint32_t *to, size_t stride) {
    int32_t width = up->rect.width;
    int32_t height = up->rect.height;
    for (int32_t y = 0; y < height; y++) {
        size_t row = (size_t)((int64_t)y * up->grid_height / height) * (size_t)up->grid_width;
        uint32_t *line = to + (size_t)y * stride;
        if (up->grid_width == width) {
            memcpy(line, up->pixels + row, (size_t)width * sizeof(uint32_t));
            continue;
        }
        for (int32_t x = 0; x < width; x++) {
            line[x] = up->pixels[row + (size_t)((int64_t)x * up->grid_width / width)];
        }
    }
}
