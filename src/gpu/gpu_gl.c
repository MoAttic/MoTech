#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gl_api.h"
#include "gl_block.h"
#include "gl_look.h"
#include "gl_share.h"
#include "gl_skin.h"
#include "gl_state.h"
#include "gl_time.h"
#include "internal.h"
#include "motech/profiler.h"

/**
 * @module The OpenGL backend of the GPU device. The context MUST be current on the calling thread
 * for every call.
 */

/*
 * The OpenGL device: one source for OpenGL ES 3.0 and OpenGL 3.3 core. The core checked every
 * argument, so a failure here is one of the driver and gives MOTECH_ERR_IO.
 */

/** Counts and sizes of the device. */
enum {
    VECTOR = 4,
    STRIP_VERTICES = 4,
    LOG_BYTES = 1024,
    TEXT_BYTES = 128,
    ERROR_READS = 8 /* a lost context may report errors without end */
};
constexpr uint32_t ALPHA_BITS = 0xff000000u;
constexpr uint8_t ON = 1;
/** The reason of a framebuffer that the driver does not take. */
static const char *const INCOMPLETE = "the framebuffer is incomplete";

/** The slots of the vertex attributes, as the shaders number them. */
enum Slot : uint32_t { SLOT_PLACE, SLOT_TEXTURE, SLOT_COLOR, SLOT_FOG, SLOT_LIGHTMAP };
constexpr uint32_t SLOT_RANGE = SLOT_FOG; /* an overlay has no fog */

/**
 * What the passes of one list have set. Passes in a row keep it, so a pass on the target of the one
 * before binds nothing again. A list starts with none of it known, and every other command forgets
 * it, since that calls the driver too.
 */
typedef struct DrawState {
    MoTechGlHeld held;
    uint32_t texture;  /* bound to unit 0 */
    uint32_t lightmap; /* bound to unit 1 */
    uint32_t frame;    /* of the color target, or 0 when none is bound for draws */
    uint32_t depth;    /* the depth texture of another target, or 0 */
    uint32_t array;    /* the bound vertex array since the first pass, or 0 */
    uint32_t program;  /* in use while draws run */
} DrawState;

/** The OpenGL device. */
struct MoTechGpuGl {
    MoTechGpuCore core;
    MoTechGlFns fn;
    MoTechGlHost host;
    bool lost; /* forget ran, so no GL call is made any more */
    uint32_t programs[MOTECH_GL_PROGRAMS];
    uint32_t draw_array, draw_buffer;
    uint32_t overlay_array, overlay_buffer;
    uint32_t empty_array;
    uint32_t mixed_frame;     /* the framebuffer of a pass whose depth is another target */
    MoTechGpuSurface upright; /* the picture of a turned show before its turn */
    int32_t show_source, show_dest, show_look;
    int32_t copy_start, copy_look;
    int32_t depth_part, depth_size;
    int32_t overlay_output, overlay_kind;
    MoTechGlTime time;
    DrawState state;
    MoTechGlLooks looks;
    MoTechGlShare share;
};

/* Errors. */

/** Keeps the first GL error since the last check as the reason and drops the others. */
static int check_gl(MoTechGpuGl *gl) {
    uint32_t first = gl->fn.get_error();
    if (first == GLV_NO_ERROR) {
        return MOTECH_OK;
    }
    for (int i = 0; i < ERROR_READS && gl->fn.get_error() != GLV_NO_ERROR; i++) {
    }
    char text[TEXT_BYTES];
    int wrote = snprintf(text, sizeof text, "the driver reports GL error 0x%04x", first);
    return motech_gpu_fail(&gl->core, MOTECH_ERR_IO, wrote > 0 ? text : "GL error");
}

/** Refuses work after forget. */
static int check_context(MoTechGpuGl *gl) {
    return gl->lost ? motech_gpu_fail(&gl->core, MOTECH_ERR_IO, "the context is gone") : MOTECH_OK;
}

/** Forgets what the passes have set, before anything else calls the driver. */
static void forget_state(MoTechGpuGl *gl) {
    gl->state.held = (MoTechGlHeld){.pipeline = nullptr};
    gl->state.frame = 0;
    gl->looks.bound = nullptr;
    motech_gl_share_forget(&gl->share);
}

/** Leaves the vertex array of a mesh, so the title cannot change it. */
static void leave_mesh(MoTechGpuGl *gl) {
    if (gl->state.array != 0 && gl->state.array != gl->draw_array) {
        gl->fn.bind_vertex_array(gl->draw_array);
        gl->state.array = gl->draw_array;
    }
}

/** Gives the time of the last picture whose result has arrived. */
static int gl_gpu_time(void *device, uint64_t *ns) {
    const MoTechGpuGl *gl = (const MoTechGpuGl *)device;
    return motech_gl_time_read(&gl->time, ns);
}

/* Surfaces. */

/** Creates a texture without filters or mip selection and binds it. */
static uint32_t new_texture(const MoTechGlFns *fn, uint32_t levels) {
    uint32_t name = 0;
    fn->active_texture(GLV_TEXTURE0);
    fn->gen_textures(1, &name);
    fn->bind_texture(GLV_TEXTURE_2D, name);
    fn->tex_parameter_i(GLV_TEXTURE_2D, GLV_TEXTURE_MIN_FILTER, GLV_NEAREST);
    fn->tex_parameter_i(GLV_TEXTURE_2D, GLV_TEXTURE_MAG_FILTER, GLV_NEAREST);
    fn->tex_parameter_i(GLV_TEXTURE_2D, GLV_TEXTURE_WRAP_S, GLV_CLAMP_TO_EDGE);
    fn->tex_parameter_i(GLV_TEXTURE_2D, GLV_TEXTURE_WRAP_T, GLV_CLAMP_TO_EDGE);
    fn->tex_parameter_i(GLV_TEXTURE_2D, GLV_TEXTURE_MAX_LEVEL, (int32_t)levels - 1);
    return name;
}

/** Deletes the objects of a mesh. */
static void drop_mesh(const MoTechGlFns *fn, MoTechGpuSurface *s) {
    fn->delete_vertex_arrays(1, &s->gl_array);
    fn->delete_buffers(1, &s->gl_vertices);
    fn->delete_buffers(1, &s->gl_colors);
    fn->delete_buffers(1, &s->gl_indices);
    fn->delete_buffers(1, &s->gl_skin);
    s->gl_array = 0;
}

/** Deletes the objects of a surface or a mesh. */
static void gl_drop(void *device, MoTechGpuSurface *s) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    forget_state(gl);
    if (s->gl_array != 0) {
        if (!gl->lost) {
            drop_mesh(&gl->fn, s);
        }
        return;
    }
    if (!gl->lost) {
        /* a deleted texture stays alive while the shared framebuffer holds it */
        gl->fn.bind_framebuffer(GLV_FRAMEBUFFER, gl->mixed_frame);
        gl->fn.framebuffer_texture_2d(GLV_FRAMEBUFFER, GLV_COLOR_ATTACHMENT0, GLV_TEXTURE_2D, 0, 0);
        gl->fn.framebuffer_texture_2d(GLV_FRAMEBUFFER, GLV_DEPTH_ATTACHMENT, GLV_TEXTURE_2D, 0, 0);
        gl->fn.delete_framebuffers(1, &s->gl_frame);
        gl->fn.delete_textures(1, &s->gl_color);
        gl->fn.delete_textures(1, &s->gl_depth);
    }
    s->gl_frame = 0;
    s->gl_color = 0;
    s->gl_depth = 0;
}

/** Attaches the textures of a pass to the bound framebuffer and checks it. */
static bool attach(const MoTechGlFns *fn, uint32_t color, uint32_t depth) {
    fn->framebuffer_texture_2d(GLV_FRAMEBUFFER, GLV_COLOR_ATTACHMENT0, GLV_TEXTURE_2D, color, 0);
    fn->framebuffer_texture_2d(GLV_FRAMEBUFFER, GLV_DEPTH_ATTACHMENT, GLV_TEXTURE_2D, depth, 0);
    return fn->check_framebuffer_status(GLV_FRAMEBUFFER) == GLV_FRAMEBUFFER_COMPLETE;
}

/** Creates the textures and the framebuffer of a target and clears both planes to 0. */
static bool make_target(const MoTechGlFns *fn, MoTechGpuSurface *s) {
    static const float zeros[VECTOR] = {0.0f, 0.0f, 0.0f, 0.0f};
    s->gl_color = new_texture(fn, 1);
    fn->tex_image_2d(GLV_TEXTURE_2D, 0, GLV_RGBA8, s->width, s->height, 0, GLV_RGBA,
                     GLV_UNSIGNED_BYTE, nullptr);
    if (s->with_depth) {
        s->gl_depth = new_texture(fn, 1);
        fn->tex_image_2d(GLV_TEXTURE_2D, 0, GLV_DEPTH_COMPONENT32F, s->width, s->height, 0,
                         GLV_DEPTH_COMPONENT, GLV_FLOAT, nullptr);
    }
    fn->gen_framebuffers(1, &s->gl_frame);
    fn->bind_framebuffer(GLV_FRAMEBUFFER, s->gl_frame);
    if (!attach(fn, s->gl_color, s->gl_depth)) {
        return false;
    }
    motech_gl_open_writes(fn);
    fn->clear_buffer_fv(GLV_COLOR, 0, zeros);
    if (s->with_depth) {
        fn->clear_buffer_fv(GLV_DEPTH, 0, zeros);
    }
    return true;
}

/** Creates a texture and uploads zeros into every level. */
static bool make_texture(const MoTechGlFns *fn, MoTechGpuSurface *s) {
    uint32_t *zeros = (uint32_t *)calloc((size_t)s->width * (size_t)s->height, sizeof(uint32_t));
    if (!zeros) {
        return false;
    }
    s->gl_color = new_texture(fn, s->levels);
    for (uint32_t level = 0; level < s->levels; level++) {
        fn->tex_image_2d(
            GLV_TEXTURE_2D, (int32_t)level, GLV_RGBA8, motech_gpu_level_side(s->width, level),
            motech_gpu_level_side(s->height, level), 0, GLV_RGBA, GLV_UNSIGNED_BYTE, zeros);
    }
    free(zeros);
    return true;
}

/** Gives a surface zeroed storage. */
static int gl_make(void *device, MoTechGpuSurface *s, bool is_target) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    forget_state(gl);
    bool made = is_target ? make_target(&gl->fn, s) : make_texture(&gl->fn, s);
    int rc = check_gl(gl);
    if (rc == MOTECH_OK && !made) {
        rc = is_target ? motech_gpu_fail(&gl->core, MOTECH_ERR_IO, INCOMPLETE)
                       : motech_gpu_fail(&gl->core, MOTECH_ERR_NOMEM, "no memory for the texels");
    }
    if (rc != MOTECH_OK) {
        gl_drop(gl, s);
    }
    return rc;
}

/** Points a vertex attribute at floats of the bound buffer. */
static void attribute(const MoTechGlFns *fn, uint32_t slot, int32_t floats, size_t stride,
                      size_t offset) {
    fn->enable_vertex_attrib_array(slot);
    fn->vertex_attrib_pointer(slot, floats, GLV_FLOAT, 0, (int32_t)stride,
                              (const void *)(uintptr_t)offset);
}

/** Fills a buffer that stays and leaves it bound. */
static void static_buffer(const MoTechGlFns *fn, uint32_t target, uint32_t *name, size_t bytes,
                          const void *data) {
    fn->gen_buffers(1, name);
    fn->bind_buffer(target, *name);
    fn->buffer_data(target, (ptrdiff_t)bytes, data, GLV_STATIC_DRAW);
}

/** Uploads a mesh into buffers of its own. The colors have one apart, so new ones go up alone. */
static int gl_make_mesh(void *device, MoTechGpuSurface *s, const MoTechGpuMeshCommand *c) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    const MoTechGlFns *fn = &gl->fn;
    constexpr size_t vertex = sizeof(MoTechGpuVertex);
    constexpr size_t rgba = sizeof(float[VECTOR]);
    float *colors = (float *)calloc(c->vertex_count, rgba);
    if (!colors) {
        return motech_gpu_fail(&gl->core, MOTECH_ERR_NOMEM, "no memory for the colors");
    }
    for (size_t i = 0; i < c->vertex_count; i++) {
        memcpy(colors + i * VECTOR, &c->vertices[i].r, rgba);
    }
    forget_state(gl);
    fn->gen_vertex_arrays(1, &s->gl_array);
    fn->bind_vertex_array(s->gl_array);
    static_buffer(fn, GLV_ARRAY_BUFFER, &s->gl_vertices, c->vertex_count * vertex, c->vertices);
    attribute(fn, SLOT_PLACE, VECTOR, vertex, offsetof(MoTechGpuVertex, x));
    attribute(fn, SLOT_TEXTURE, VECTOR - 1, vertex, offsetof(MoTechGpuVertex, s));
    attribute(fn, SLOT_FOG, 1, vertex, offsetof(MoTechGpuVertex, fog));
    attribute(fn, SLOT_LIGHTMAP, 2, vertex, offsetof(MoTechGpuVertex, u2));
    static_buffer(fn, GLV_ARRAY_BUFFER, &s->gl_colors, c->vertex_count * rgba, colors);
    attribute(fn, SLOT_COLOR, VECTOR, rgba, 0);
    if (c->skin) {
        motech_gl_skin_vertices(fn, s, c);
    }
    static_buffer(fn, GLV_ELEMENT_ARRAY_BUFFER, &s->gl_indices, c->index_count * sizeof(uint32_t),
                  c->indices);
    fn->bind_vertex_array(0); /* so the title cannot change the array of the mesh */
    free(colors);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTEX_BYTES, c->vertex_count * (vertex + rgba));
    int rc = check_gl(gl);
    if (rc != MOTECH_OK) {
        gl_drop(gl, s);
    }
    return rc;
}

/** Uploads new colors over a range of a mesh. */
static int gl_color_mesh(void *device, const MoTechGpuSurface *s, const MoTechGpuMeshCommand *c) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    constexpr size_t rgba = sizeof(float[VECTOR]);
    forget_state(gl);
    gl->fn.bind_buffer(GLV_ARRAY_BUFFER, s->gl_colors);
    gl->fn.buffer_sub_data(GLV_ARRAY_BUFFER, (ptrdiff_t)(c->first_vertex * rgba),
                           (ptrdiff_t)(c->vertex_count * rgba), c->colors);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTEX_BYTES, c->vertex_count * rgba);
    return check_gl(gl);
}

/** Takes the texture of the title. Binding it proves that the name is one of this kind. */
static int gl_borrow(void *device, MoTechGpuSurface *s, const MoTechGpuBorrowCommand *c) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    if (c->gl_texture == 0 || c->object) {
        return motech_gpu_fail(&gl->core, MOTECH_ERR_INVALID,
                               "the OpenGL device borrows the name in gl_texture alone");
    }
    forget_state(gl);
    gl->fn.active_texture(GLV_TEXTURE0);
    gl->fn.bind_texture(GLV_TEXTURE_2D, c->gl_texture);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BINDS, 1);
    s->gl_color = c->gl_texture;
    return check_gl(gl);
}

/** Copies the overlap of two sizes of a target on the GPU. */
static int gl_keep(void *device, const MoTechGpuSurface *old, const MoTechGpuSurface *fresh) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    int32_t width = old->width < fresh->width ? old->width : fresh->width;
    int32_t height = old->height < fresh->height ? old->height : fresh->height;
    uint32_t planes = GLV_COLOR_BUFFER_BIT | (old->with_depth ? GLV_DEPTH_BUFFER_BIT : 0u);
    forget_state(gl);
    motech_gl_open_writes(&gl->fn);
    gl->fn.bind_framebuffer(GLV_READ_FRAMEBUFFER, old->gl_frame);
    gl->fn.bind_framebuffer(GLV_DRAW_FRAMEBUFFER, fresh->gl_frame);
    gl->fn.blit_framebuffer(0, 0, width, height, 0, 0, width, height, planes, GLV_NEAREST);
    return check_gl(gl);
}

/** Uploads into a level of a texture or, stretched, into a target. */
static int gl_upload(void *device, const MoTechGpuSurface *s, const MoTechGpuUploadCommand *up,
                     [[maybe_unused]] bool is_target) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    const uint32_t *pixels = up->pixels;
    uint32_t *stretched = nullptr;
    if (up->grid_width != up->rect.width || up->grid_height != up->rect.height) {
        size_t stride = (size_t)up->rect.width;
        /* calloc refuses a byte count past size_t, which a 32 bit product would wrap */
        stretched = (uint32_t *)calloc(stride * (size_t)up->rect.height, sizeof(uint32_t));
        if (!stretched) {
            return motech_gpu_fail(&gl->core, MOTECH_ERR_NOMEM, "no memory to stretch the pixels");
        }
        motech_gpu_stretch(up, stretched, stride);
        pixels = stretched;
    }
    forget_state(gl);
    gl->fn.active_texture(GLV_TEXTURE0);
    gl->fn.bind_texture(GLV_TEXTURE_2D, s->gl_color);
    gl->fn.tex_sub_image_2d(GLV_TEXTURE_2D, (int32_t)up->level, up->rect.x, up->rect.y,
                            up->rect.width, up->rect.height, GLV_RGBA, GLV_UNSIGNED_BYTE, pixels);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BINDS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BYTES,
                         (uint64_t)up->rect.width * (uint64_t)up->rect.height * sizeof(uint32_t));
    free(stretched);
    return check_gl(gl);
}

/** Copies pixels of a target into level 0 of a texture. */
static int gl_copy(void *device, const MoTechGpuSurface *target, const MoTechGpuSurface *texture,
                   MoTechGpuRect rect) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    forget_state(gl);
    gl->fn.bind_framebuffer(GLV_FRAMEBUFFER, target->gl_frame);
    gl->fn.active_texture(GLV_TEXTURE0);
    gl->fn.bind_texture(GLV_TEXTURE_2D, texture->gl_color);
    gl->fn.copy_tex_sub_image_2d(GLV_TEXTURE_2D, 0, 0, 0, rect.x, rect.y, rect.width, rect.height);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TARGET_BINDS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BINDS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_COPIES, 1);
    return check_gl(gl);
}

/** Copies pixels of a target out. */
static int gl_read(void *device, const MoTechGpuSurface *target,
                   const MoTechGpuReadback *readback) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    const MoTechGpuRect *r = &readback->rect;
    leave_mesh(gl); /* the title is called back after this */
    forget_state(gl);
    gl->fn.bind_framebuffer(GLV_FRAMEBUFFER, target->gl_frame);
    /* the read returns once the GPU has drawn everything before it */
    MOTECH_PROFILE_BEGIN(read_zone, "Readback Wait", MOTECH_PROFILE_TAG_GPU, MOTECH_PROFILE_WAIT);
    gl->fn.read_pixels(r->x, r->y, r->width, r->height, GLV_RGBA, GLV_UNSIGNED_BYTE,
                       readback->pixels);
    MOTECH_PROFILE_END(read_zone);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TARGET_BINDS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_READBACKS, 1);
    return check_gl(gl);
}

/* Pass. */

/** Uploads the vertices of a list and what its draws share. */
static int gl_begin(void *device, const MoTechGpuList *list) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    int rc = check_context(gl);
    if (rc != MOTECH_OK) {
        return rc;
    }
    motech_gl_time_begin(&gl->time);
    forget_state(gl); /* the title may have called the driver since the last list */
    if (list->vertex_count > 0) {
        gl->fn.bind_buffer(GLV_ARRAY_BUFFER, gl->draw_buffer);
        gl->fn.buffer_data(GLV_ARRAY_BUFFER,
                           (ptrdiff_t)(list->vertex_count * sizeof(MoTechGpuVertex)),
                           list->vertices, GLV_STREAM_DRAW);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTEX_BYTES,
                             list->vertex_count * sizeof(MoTechGpuVertex));
    }
    if (!motech_gl_share_upload(&gl->fn, &gl->share, &gl->core.shared)) {
        return motech_gpu_fail(&gl->core, MOTECH_ERR_NOMEM, "no memory for the placements");
    }
    return check_gl(gl);
}

/** Leaves nothing of a mesh bound and asks for the errors of the passes, once for all of them. */
static int gl_end(void *device) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    leave_mesh(gl);
    return check_gl(gl);
}

/** Picks the program of a draw and binds its placement with its skin, if it has one. */
static void prepare_place(MoTechGpuGl *gl, const MoTechGpuPlacement *placement, DrawState *state) {
    bool skinned = placement && placement->skin;
    uint32_t program = gl->programs[skinned ? MOTECH_GL_PROGRAM_SKINNED : MOTECH_GL_PROGRAM_DRAW];
    if (program != state->program) {
        gl->fn.use_program(program);
        state->program = program;
    }
    motech_gl_share_bind(&gl->fn, &gl->share, &gl->core.shared, placement);
}

/** Binds the lightmap to unit 1 and leaves unit 0 active. The first draw of a list also unbinds
 * what a show left there, so no pass draws into a texture that a sampler still holds. */
static void bind_lightmap(const MoTechGlFns *fn, uint32_t name, DrawState *state) {
    if (state->held.pipeline && name == state->lightmap) {
        return;
    }
    fn->active_texture(GLV_TEXTURE0 + 1);
    fn->bind_texture(GLV_TEXTURE_2D, name);
    fn->active_texture(GLV_TEXTURE0);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BINDS, 1);
    state->lightmap = name;
}

/** Binds the uniforms and the textures of a draw. */
static void prepare_look(MoTechGpuGl *gl, const MoTechGpuSurface *target,
                         const MoTechGpuPipeline *p, DrawState *state) {
    const MoTechGpuSurface *texture =
        p->textured ? motech_gpu_find_drawn(&gl->core.textures, p->sampler.texture) : nullptr;
    const MoTechGpuSurface *lightmap =
        p->lightmapped ? motech_gpu_find_drawn(&gl->core.textures, p->lightmap.texture) : nullptr;
    const MoTechGlDrawBlock block = motech_gl_draw_block(target, p, texture, lightmap);
    motech_gl_look_bind(&gl->fn, &gl->looks, &block);
    uint32_t name = texture ? texture->gl_color : 0;
    if (!state->held.pipeline || name != state->texture) {
        gl->fn.bind_texture(GLV_TEXTURE_2D, name);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BINDS, 1);
        state->texture = name;
    }
    bind_lightmap(&gl->fn, lightmap ? lightmap->gl_color : 0, state);
}

/** Gives the driver what the next draw needs and the draws before it have not set. */
static void prepare_draw(MoTechGpuGl *gl, const MoTechGpuSurface *target, const MoTechGpuDraw *draw,
                         DrawState *state) {
    const MoTechGpuPipeline *p = &draw->pipeline;
    const MoTechGpuSurface *mesh =
        p->placement ? motech_gpu_find_drawn(&gl->core.meshes, p->placement->mesh) : nullptr;
    motech_gl_set_state(&gl->fn, target, &state->held, p);
    if (!motech_gl_same_look(&state->held, p)) {
        prepare_look(gl, target, p, state);
    }
    prepare_place(gl, p->placement, state);
    uint32_t array = mesh ? mesh->gl_array : gl->draw_array;
    if (array != state->array) {
        gl->fn.bind_vertex_array(array);
        state->array = array;
    }
    state->held = (MoTechGlHeld){.pipeline = p};
}

/** True when a draw goes on where `count` vertices of another one end, with all else equal. */
static bool goes_on(const MoTechGpuDraw *draw, uint32_t count, const MoTechGpuDraw *next) {
    bool placed = next->pipeline.placement == draw->pipeline.placement;
    bool joined = next->first_vertex == draw->first_vertex + count;
    return placed && joined && motech_gl_same_pipeline(&draw->pipeline, &next->pipeline);
}

/** Issues the draws of a pass in order. Neighbors with one pipeline and placement share a call. */
static void run_draws(MoTechGpuGl *gl, const MoTechGpuPass *pass) {
    const MoTechGpuPassCommand *c = pass->command;
    size_t i = 0;
    while (i < c->draw_count) {
        const MoTechGpuDraw *draw = &c->draws[i];
        uint32_t count = draw->vertex_count;
        motech_gl_share_step(&gl->share, &gl->core.shared, draw->pipeline.placement);
        for (i++; i < c->draw_count && goes_on(draw, count, &c->draws[i]); i++) {
            count += c->draws[i].vertex_count;
        }
        if (count == 0) {
            continue;
        }
        prepare_draw(gl, pass->color, draw, &gl->state);
        if (draw->pipeline.placement) {
            const uintptr_t start = (uintptr_t)draw->first_vertex * sizeof(uint32_t);
            gl->fn.draw_elements(GLV_TRIANGLES, (int32_t)count, GLV_UNSIGNED_INT,
                                 (const void *)start);
        } else {
            gl->fn.draw_arrays(GLV_TRIANGLES, (int32_t)draw->first_vertex, (int32_t)count);
        }
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PIPELINE_CHANGES, 1);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, count);
    }
}

/**
 * A depth as a fragment of that depth arrives: through a clip space of -1 to 1, which rounds some
 * values below 0.25. A clear stores this, so a draw at the depth of the clear compares as equal.
 */
static float carried_depth(float depth) {
    float clip = depth * 2.0f - 1.0f;
    return clip * 0.5f + 0.5f;
}

/** Binds the planes of a pass and all that its draws share, unless the pass before left them. */
static bool bind_target(MoTechGpuGl *gl, const MoTechGpuPass *pass) {
    const MoTechGlFns *fn = &gl->fn;
    bool mixed = pass->depth && pass->depth != pass->color;
    uint32_t depth = mixed ? pass->depth->gl_depth : 0;
    if (gl->state.frame == pass->color->gl_frame && gl->state.depth == depth) {
        return true;
    }
    fn->bind_framebuffer(GLV_FRAMEBUFFER, mixed ? gl->mixed_frame : pass->color->gl_frame);
    if (mixed && !attach(fn, pass->color->gl_color, depth)) {
        forget_state(gl);
        return false;
    }
    fn->viewport(0, 0, pass->color->width, pass->color->height);
    fn->use_program(gl->programs[MOTECH_GL_PROGRAM_DRAW]);
    fn->bind_vertex_array(gl->draw_array);
    fn->active_texture(GLV_TEXTURE0);
    gl->state.array = gl->draw_array;
    gl->state.program = gl->programs[MOTECH_GL_PROGRAM_DRAW];
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TARGET_BINDS, 1);
    gl->state.frame = pass->color->gl_frame;
    gl->state.depth = depth;
    gl->state.held.writes_opened = true; /* a scissor is cut to the sides of its target */
    return true;
}

/** Binds the planes of a pass, clears what it asks for and draws. */
static int draw_pass(MoTechGpuGl *gl, const MoTechGpuPass *pass) {
    const MoTechGlFns *fn = &gl->fn;
    const MoTechGpuPassCommand *c = pass->command;
    if (!bind_target(gl, pass)) {
        return motech_gpu_fail(&gl->core, MOTECH_ERR_IO, INCOMPLETE);
    }
    if (c->clears_color || c->clears_depth) {
        motech_gl_open_writes(fn);
        gl->state.held.writes_opened = true;
    }
    if (c->clears_color) {
        MoTechGpuColor clear = motech_gpu_unpack(c->clear_color);
        const float color[VECTOR] = {clear.r, clear.g, clear.b, clear.a};
        fn->clear_buffer_fv(GLV_COLOR, 0, color);
    }
    if (c->clears_depth) {
        const float depth = carried_depth(c->clear_depth);
        fn->clear_buffer_fv(GLV_DEPTH, 0, &depth);
    }
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PASSES, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_CLEARS, (c->clears_color != 0) + (c->clears_depth != 0));
    run_draws(gl, pass);
    return MOTECH_OK; /* the next other command or the end of the list asks for an error */
}

/** Shows a part of the depth plane of a target in the color of another one with one strip. */
static int gl_show_depth(void *device, const MoTechGpuSurface *color, const MoTechGpuSurface *depth,
                         MoTechGpuRect rect) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    const MoTechGlFns *fn = &gl->fn;
    forget_state(gl);
    fn->bind_framebuffer(GLV_FRAMEBUFFER, color->gl_frame);
    fn->viewport(0, 0, color->width, color->height);
    motech_gl_open_writes(fn);
    fn->disable(GLV_DEPTH_TEST);
    fn->disable(GLV_BLEND);
    fn->use_program(gl->programs[MOTECH_GL_PROGRAM_DEPTH]);
    fn->active_texture(GLV_TEXTURE0);
    fn->bind_texture(GLV_TEXTURE_2D, depth->gl_depth);
    fn->uniform_4i(gl->depth_part, rect.x, rect.y, rect.width, rect.height);
    fn->uniform_4i(gl->depth_size, color->width, color->height, 0, 0);
    fn->bind_vertex_array(gl->empty_array);
    fn->draw_arrays(GLV_TRIANGLE_STRIP, 0, STRIP_VERTICES);
    fn->bind_texture(GLV_TEXTURE_2D, 0); /* so no later pass draws into a plane that is bound */
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TARGET_BINDS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BINDS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, STRIP_VERTICES);
    return check_gl(gl);
}

/** Runs a pass, which a profile build times. */
static int gl_pass(void *device, const MoTechGpuPass *pass) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    MOTECH_GL_TIME_PASS_BEGIN(&gl->time, pass_site, "Pass Draw");
    const int rc = draw_pass(gl, pass);
    MOTECH_GL_TIME_PASS_END(&gl->time);
    return rc;
}

/* Show. */

/** Asks the host for the output size. */
static void gl_output_size(void *device, int32_t *width, int32_t *height) {
    const MoTechGpuGl *gl = (const MoTechGpuGl *)device;
    gl->host.output_size(gl->host.self, width, height);
}

/** Sets up the copy of the shown target to dest. */
static void copy_shown(const MoTechGpuGl *gl, const MoTechGpuFrame *f) {
    const MoTechGlFns *fn = &gl->fn;
    const MoTechGlCopyStart start = motech_gl_copy_start(f);
    fn->use_program(gl->programs[MOTECH_GL_PROGRAM_COPY]);
    fn->active_texture(GLV_TEXTURE0);
    fn->bind_texture(GLV_TEXTURE_2D, f->shown->gl_color);
    fn->uniform_4i(gl->copy_start, start.column, start.row, start.step, 0);
    fn->uniform_4f(gl->copy_look, f->show->brightness, 0.0f, 0.0f, 0.0f);
}

/** Sets up the stretch of the shown target over dest. */
static void stretch_shown(const MoTechGpuGl *gl, const MoTechGpuFrame *f) {
    const MoTechGlFns *fn = &gl->fn;
    const MoTechGpuShow *show = f->show;
    bool swapped = show->parity != 0;
    float turned = f->shown->bottom_up ? (float)f->shown->height : 0.0f;
    fn->use_program(gl->programs[MOTECH_GL_PROGRAM_SHOW]);
    fn->active_texture(GLV_TEXTURE0 + 1);
    fn->bind_texture(GLV_TEXTURE_2D, swapped ? f->shown->gl_color : f->other->gl_color);
    fn->active_texture(GLV_TEXTURE0);
    fn->bind_texture(GLV_TEXTURE_2D, swapped ? f->other->gl_color : f->shown->gl_color);
    fn->uniform_4i(gl->show_source, show->source.x, show->source.y, show->source.width,
                   show->source.height);
    fn->uniform_4i(gl->show_dest, show->dest.x, show->dest.y, show->dest.width, show->dest.height);
    fn->uniform_4f(gl->show_look, show->brightness, show->linear ? 1.0f : 0.0f, (float)f->height,
                   turned);
}

/** Draws the shown target over dest. The scissor holds the visible part of dest. */
static void draw_shown(const MoTechGpuGl *gl, const MoTechGpuFrame *f) {
    if (motech_gl_keeps_pixels(f)) {
        copy_shown(gl, f);
    } else {
        stretch_shown(gl, f);
    }
    gl->fn.bind_vertex_array(gl->empty_array);
    gl->fn.draw_arrays(GLV_TRIANGLE_STRIP, 0, STRIP_VERTICES);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, STRIP_VERTICES);
}

/** Draws one overlay run. */
static int draw_run(MoTechGpuGl *gl, const MoTechGpuFrame *f, const MoTechGpuOverlayRun *run) {
    size_t count = motech_gpu_corner_count(run);
    bool fits = count <= INT32_MAX;
    if (count == 0) {
        return MOTECH_OK;
    }
    MoTechGpuCorner *corners =
        fits ? (MoTechGpuCorner *)calloc(count, sizeof(MoTechGpuCorner)) : nullptr;
    if (!corners) {
        return motech_gpu_fail(&gl->core, MOTECH_ERR_NOMEM, "no memory for the overlay run");
    }
    const MoTechGpuSurface *texture =
        run->key != 0 ? motech_gpu_find(&gl->core.overlays, run->key) : nullptr;
    motech_gpu_place_run(f, run, texture, corners);
    bool adds = run->blend == MOTECH_GPU_OVERLAY_BLEND_ADDITIVE;
    gl->fn.blend_func_separate(GLV_SRC_ALPHA, adds ? GLV_ONE : GLV_ONE_MINUS_SRC_ALPHA, GLV_ONE,
                               GLV_ZERO);
    bool linear = run->linear != 0 || run->field_spread > 0.0f;
    gl->fn.bind_texture(GLV_TEXTURE_2D, texture ? texture->gl_color : 0);
    gl->fn.uniform_4i(gl->overlay_kind, texture != nullptr, linear, run->repeat != 0, 0);
    gl->fn.buffer_data(GLV_ARRAY_BUFFER, (ptrdiff_t)(count * sizeof(MoTechGpuCorner)), corners,
                       GLV_STREAM_DRAW);
    gl->fn.draw_arrays(GLV_TRIANGLES, 0, (int32_t)count);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BINDS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTEX_BYTES, count * sizeof(MoTechGpuCorner));
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, count);
    free(corners);
    return MOTECH_OK;
}

/** Draws the overlay over dest and keeps the alpha of the output at 1. */
static int draw_overlay(MoTechGpuGl *gl, const MoTechGpuFrame *f) {
    const MoTechGlFns *fn = &gl->fn;
    fn->use_program(gl->programs[MOTECH_GL_PROGRAM_OVERLAY]);
    fn->bind_vertex_array(gl->overlay_array);
    fn->bind_buffer(GLV_ARRAY_BUFFER, gl->overlay_buffer);
    fn->uniform_4f(gl->overlay_output, (float)f->width, (float)f->height, 0.0f, 0.0f);
    fn->active_texture(GLV_TEXTURE0);
    fn->enable(GLV_BLEND);
    fn->blend_equation_separate(GLV_FUNC_ADD, GLV_FUNC_ADD);
    fn->color_mask(ON, ON, ON, 0);
    int rc = MOTECH_OK;
    for (size_t i = 0; i < f->show->overlay_count && rc == MOTECH_OK; i++) {
        rc = draw_run(gl, f, &f->show->overlay[i]);
    }
    return rc;
}

/** Reads the finished output, whose first row in GL is the lowest. */
static void capture_output(const MoTechGpuGl *gl, const MoTechGpuFrame *f) {
    const MoTechGpuReadback *c = f->show->capture;
    const MoTechGpuRect *r = &c->rect;
    size_t width = (size_t)r->width;
    size_t height = (size_t)r->height;
    gl->fn.read_pixels(r->x, f->glass_height - r->y - r->height, r->width, r->height, GLV_RGBA,
                       GLV_UNSIGNED_BYTE, c->pixels);
    for (size_t y = 0; y < height / 2; y++) {
        uint32_t *upper = c->pixels + y * width;
        uint32_t *lower = c->pixels + (height - 1 - y) * width;
        for (size_t x = 0; x < width; x++) {
            uint32_t kept = upper[x];
            upper[x] = lower[x];
            lower[x] = kept;
        }
    }
    for (size_t i = 0; i < c->pixel_count; i++) {
        c->pixels[i] |= ALPHA_BITS; /* an output without alpha is opaque */
    }
}

/** Binds what the picture is drawn into: the output, or for a turned show a target aside that has
 * the size of the upright output. */
static int bind_upright(MoTechGpuGl *gl, const MoTechGpuFrame *f) {
    const MoTechGlFns *fn = &gl->fn;
    MoTechGpuSurface *upright = &gl->upright;
    if (f->show->turns == 0) {
        fn->bind_framebuffer(GLV_FRAMEBUFFER, 0);
        return MOTECH_OK;
    }
    if (upright->width != f->width || upright->height != f->height) {
        gl_drop(gl, upright);
        *upright = (MoTechGpuSurface){.width = f->width, .height = f->height, .levels = 1};
        if (!make_target(fn, upright)) {
            gl_drop(gl, upright);
            upright->width = 0;
            return motech_gpu_fail(&gl->core, MOTECH_ERR_IO, INCOMPLETE);
        }
    }
    fn->bind_framebuffer(GLV_FRAMEBUFFER, upright->gl_frame);
    return MOTECH_OK;
}

/** Draws the upright picture turned over the whole output. */
static void draw_turned(const MoTechGpuGl *gl, const MoTechGpuFrame *f) {
    const MoTechGlFns *fn = &gl->fn;
    MoTechGpuCorner corners[MOTECH_GPU_TURN_CORNERS];
    motech_gpu_turn_corners(f, true, corners);
    fn->bind_framebuffer(GLV_FRAMEBUFFER, 0);
    fn->viewport(0, 0, f->glass_width, f->glass_height);
    fn->disable(GLV_SCISSOR_TEST);
    fn->disable(GLV_BLEND);
    motech_gl_open_writes(fn);
    fn->use_program(gl->programs[MOTECH_GL_PROGRAM_OVERLAY]);
    fn->bind_vertex_array(gl->overlay_array);
    fn->bind_buffer(GLV_ARRAY_BUFFER, gl->overlay_buffer);
    fn->uniform_4f(gl->overlay_output, (float)f->glass_width, (float)f->glass_height, 0.0f, 0.0f);
    fn->active_texture(GLV_TEXTURE0);
    fn->bind_texture(GLV_TEXTURE_2D, gl->upright.gl_color);
    fn->uniform_4i(gl->overlay_kind, 1, 0, 0, 0);
    fn->buffer_data(GLV_ARRAY_BUFFER, (ptrdiff_t)sizeof corners, corners, GLV_STREAM_DRAW);
    fn->draw_arrays(GLV_TRIANGLES, 0, MOTECH_GPU_TURN_CORNERS);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, MOTECH_GPU_TURN_CORNERS);
}

/** Draws the picture into the output, reads the capture and swaps. */
static int gl_show(void *device, const MoTechGpuFrame *f) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    const MoTechGlFns *fn = &gl->fn;
    int rc = check_context(gl);
    if (rc != MOTECH_OK) {
        return rc;
    }
    motech_gl_time_begin(&gl->time);
    MOTECH_GL_TIME_PASS_BEGIN(&gl->time, show_site, "Picture Show");
    forget_state(gl);
    rc = bind_upright(gl, f);
    if (rc != MOTECH_OK) {
        motech_gl_time_end(&gl->time);
        return rc;
    }
    fn->viewport(0, 0, f->width, f->height);
    motech_gl_open_writes(fn);
    fn->disable(GLV_DEPTH_TEST);
    fn->disable(GLV_BLEND);
    /* a driver may not map draw buffer 0 of a single buffered output, and this clear asks for none
     */
    fn->clear_color(0.0f, 0.0f, 0.0f, 1.0f);
    fn->clear(GLV_COLOR_BUFFER_BIT);
    if (f->clip.width > 0) {
        fn->enable(GLV_SCISSOR_TEST);
        fn->scissor(f->clip.x, f->height - f->clip.y - f->clip.height, f->clip.width,
                    f->clip.height);
        if (f->shown) {
            draw_shown(gl, f);
        }
        rc = draw_overlay(gl, f);
    }
    if (rc == MOTECH_OK && f->show->turns != 0) {
        draw_turned(gl, f);
    }
    if (rc == MOTECH_OK && f->show->capture) {
        capture_output(gl, f);
    }
    motech_gl_time_end(&gl->time);
    if (rc == MOTECH_OK) {
        rc = check_gl(gl);
    }
    if (rc == MOTECH_OK) {
        MOTECH_PROFILE_BEGIN(swap_zone, "Picture Swap", MOTECH_PROFILE_TAG_GPU,
                             MOTECH_PROFILE_WAIT);
        gl->host.swap(gl->host.self);
        MOTECH_PROFILE_END(swap_zone);
    }
    return rc;
}

/** Marks the context as gone. */
static void gl_forget(void *device) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    gl->lost = true;
    motech_gl_time_forget(&gl->time);
}

/** The OpenGL backend of the core. */
static const MoTechGpuBackend GL_BACKEND = {.begin = gl_begin,
                                            .end = gl_end,
                                            .make = gl_make,
                                            .borrow = gl_borrow,
                                            .make_mesh = gl_make_mesh,
                                            .color_mesh = gl_color_mesh,
                                            .drop = gl_drop,
                                            .keep = gl_keep,
                                            .upload = gl_upload,
                                            .copy = gl_copy,
                                            .show_depth = gl_show_depth,
                                            .pass = gl_pass,
                                            .read = gl_read,
                                            .output_size = gl_output_size,
                                            .show = gl_show,
                                            .gpu_time = gl_gpu_time,
                                            .forget = gl_forget};

/* Creation. */

/** Creates the buffers and the vertex layouts of the programs. */
static void make_buffers(MoTechGpuGl *gl) {
    const MoTechGlFns *fn = &gl->fn;
    constexpr size_t vertex = sizeof(MoTechGpuVertex);
    fn->gen_framebuffers(1, &gl->mixed_frame);
    fn->gen_buffers(1, &gl->draw_buffer);
    fn->gen_buffers(1, &gl->overlay_buffer);
    fn->gen_vertex_arrays(1, &gl->empty_array);
    fn->gen_vertex_arrays(1, &gl->draw_array);
    fn->gen_vertex_arrays(1, &gl->overlay_array);
    fn->bind_vertex_array(gl->draw_array);
    fn->bind_buffer(GLV_ARRAY_BUFFER, gl->draw_buffer);
    attribute(fn, SLOT_PLACE, VECTOR, vertex, offsetof(MoTechGpuVertex, x));
    attribute(fn, SLOT_TEXTURE, VECTOR - 1, vertex, offsetof(MoTechGpuVertex, s));
    attribute(fn, SLOT_COLOR, VECTOR, vertex, offsetof(MoTechGpuVertex, r));
    attribute(fn, SLOT_FOG, 1, vertex, offsetof(MoTechGpuVertex, fog));
    attribute(fn, SLOT_LIGHTMAP, 2, vertex, offsetof(MoTechGpuVertex, u2));
    fn->bind_vertex_array(gl->overlay_array);
    fn->bind_buffer(GLV_ARRAY_BUFFER, gl->overlay_buffer);
    attribute(fn, SLOT_PLACE, 2, sizeof(MoTechGpuCorner), offsetof(MoTechGpuCorner, x));
    attribute(fn, SLOT_TEXTURE, 2, sizeof(MoTechGpuCorner), offsetof(MoTechGpuCorner, u));
    attribute(fn, SLOT_COLOR, VECTOR, sizeof(MoTechGpuCorner), offsetof(MoTechGpuCorner, color));
    attribute(fn, SLOT_RANGE, 1, sizeof(MoTechGpuCorner), offsetof(MoTechGpuCorner, range));
}

/** Points the samplers at their units and finds the uniforms. */
static bool find_uniforms(MoTechGpuGl *gl) {
    const MoTechGlFns *fn = &gl->fn;
    uint32_t show = gl->programs[MOTECH_GL_PROGRAM_SHOW];
    uint32_t copy = gl->programs[MOTECH_GL_PROGRAM_COPY];
    uint32_t overlay = gl->programs[MOTECH_GL_PROGRAM_OVERLAY];
    uint32_t depth = gl->programs[MOTECH_GL_PROGRAM_DEPTH];
    if (!motech_gl_point_draw(fn, gl->programs[MOTECH_GL_PROGRAM_DRAW], false) ||
        !motech_gl_point_draw(fn, gl->programs[MOTECH_GL_PROGRAM_SKINNED], true)) {
        return false;
    }
    fn->use_program(show);
    fn->uniform_1i(fn->get_uniform_location(show, "even"), 0);
    fn->uniform_1i(fn->get_uniform_location(show, "odd"), 1);
    gl->show_source = fn->get_uniform_location(show, "u_source");
    gl->show_dest = fn->get_uniform_location(show, "u_dest");
    gl->show_look = fn->get_uniform_location(show, "u_look");
    fn->use_program(copy);
    fn->uniform_1i(fn->get_uniform_location(copy, "shown"), 0);
    gl->copy_start = fn->get_uniform_location(copy, "u_start");
    gl->copy_look = fn->get_uniform_location(copy, "u_look");
    fn->use_program(overlay);
    fn->uniform_1i(fn->get_uniform_location(overlay, "atlas"), 0);
    gl->overlay_output = fn->get_uniform_location(overlay, "u_output");
    gl->overlay_kind = fn->get_uniform_location(overlay, "u_kind");
    fn->use_program(depth);
    fn->uniform_1i(fn->get_uniform_location(depth, "u_plane"), 0);
    gl->depth_part = fn->get_uniform_location(depth, "u_part");
    gl->depth_size = fn->get_uniform_location(depth, "u_size");
    return true;
}

/** Reads the limits of the driver. A target is drawn into, so the viewport limits it too. */
static void read_limits(MoTechGpuGl *gl) {
    int32_t texture = 0;
    int32_t view[2] = {0, 0};
    gl->fn.get_integer_v(GLV_MAX_TEXTURE_SIZE, &texture);
    gl->fn.get_integer_v(GLV_MAX_VIEWPORT_DIMS, view);
    gl->core.output_side = view[0] < view[1] ? view[0] : view[1];
    gl->core.surface_side = texture < gl->core.output_side ? texture : gl->core.output_side;
}

/** Builds everything the device draws with. */
static int build_device(MoTechGpuGl *gl) {
    char log[LOG_BYTES] = {0};
    const MoTechGlFns *fn = &gl->fn;
    for (int i = 0; i < ERROR_READS && fn->get_error() != GLV_NO_ERROR; i++) {
    }
    for (uint32_t i = 0; i < MOTECH_GL_PROGRAMS; i++) {
        gl->programs[i] =
            motech_gl_build(fn, gl->host.profile, (MoTechGlProgram)i, log, sizeof log);
        if (gl->programs[i] == 0) {
            return motech_gpu_fail(&gl->core, MOTECH_ERR_IO,
                                   log[0] != 0 ? log : "a shader failed without a log");
        }
    }
    make_buffers(gl);
    motech_gl_share_open(fn, &gl->share);
    if (!find_uniforms(gl)) {
        return motech_gpu_fail(&gl->core, MOTECH_ERR_IO, "a draw program lacks a uniform block");
    }
    read_limits(gl);
    fn->disable(GLV_DITHER);
    fn->pixel_store_i(GLV_UNPACK_ALIGNMENT, (int32_t)sizeof(uint32_t));
    fn->pixel_store_i(GLV_PACK_ALIGNMENT, (int32_t)sizeof(uint32_t));
    motech_gl_time_open(&gl->time, &gl->fn, &gl->host);
    return check_gl(gl);
}

/** Writes the reason of a refused creation and returns its status. */
static int refuse(char *error, size_t error_bytes, int status, const char *reason) {
    if (error && error_bytes > 0) {
        size_t length = strlen(reason);
        length = length < error_bytes ? length : error_bytes - 1;
        memcpy(error, reason, length);
        error[length] = 0;
    }
    return status;
}

int motech_gpu_gl_create(const MoTechGlHost *host, MoTechGpuGl **out, char *error,
                         size_t error_bytes) {
    int rc = motech_gl_check_host(host);
    if (!host || !out || rc != MOTECH_OK) {
        return refuse(error, error_bytes, rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID,
                      "the host table or the place of the device is refused");
    }
    MoTechGpuGl *gl = (MoTechGpuGl *)calloc(1, sizeof(MoTechGpuGl));
    if (!gl) {
        return refuse(error, error_bytes, MOTECH_ERR_NOMEM, "no memory for the device");
    }
    motech_gpu_core_init(&gl->core, &GL_BACKEND, gl);
    gl->host = *host;
    const char *missing = motech_gl_load(&gl->fn, host);
    if (missing) {
        free(gl);
        char text[TEXT_BYTES];
        int wrote = snprintf(text, sizeof text, "the context has no function %s", missing);
        return refuse(error, error_bytes, MOTECH_ERR_UNSUPPORTED, wrote > 0 ? text : missing);
    }
    rc = build_device(gl);
    if (rc != MOTECH_OK) {
        rc = refuse(error, error_bytes, rc, gl->core.reason);
        motech_gpu_gl_destroy(gl);
        return rc;
    }
    *out = gl;
    return MOTECH_OK;
}

/** Deletes what the device drew with. Deleting the name 0 does nothing. */
static void delete_objects(const MoTechGpuGl *gl) {
    const MoTechGlFns *fn = &gl->fn;
    for (uint32_t i = 0; i < MOTECH_GL_PROGRAMS; i++) {
        fn->delete_program(gl->programs[i]);
    }
    fn->delete_framebuffers(1, &gl->mixed_frame);
    fn->delete_buffers(1, &gl->draw_buffer);
    fn->delete_buffers(1, &gl->overlay_buffer);
    fn->delete_vertex_arrays(1, &gl->empty_array);
    fn->delete_vertex_arrays(1, &gl->draw_array);
    fn->delete_vertex_arrays(1, &gl->overlay_array);
}

void motech_gpu_gl_destroy(MoTechGpuGl *gl) {
    if (!gl) {
        return;
    }
    motech_gpu_core_clear(&gl->core);
    if (!gl->lost) {
        gl_drop(gl, &gl->upright);
        motech_gl_time_close(&gl->time);
        motech_gl_look_close(&gl->fn, &gl->looks);
        delete_objects(gl);
    }
    motech_gl_share_close(&gl->fn, &gl->share, gl->lost);
    free(gl);
}

int motech_gpu_gl_end_scene(MoTechGpuGl *gl, const MoTechGlScene *scene) {
    if (!gl || !scene) {
        return MOTECH_ERR_INVALID;
    }
    bool named = scene->drawn != 0 && scene->picture != 0;
    bool sized = scene->width >= 1 && scene->height >= 1;
    if (!named || !sized) {
        return MOTECH_ERR_INVALID;
    }
    int rc = check_context(gl);
    if (rc != MOTECH_OK) {
        return rc;
    }
    forget_state(gl);
    motech_gl_end_scene(&gl->fn, scene);
    return check_gl(gl);
}

const MoTechGpuApi *motech_gpu_gl_api(const MoTechGpuGl *gl) {
    return gl ? &gl->core.api : nullptr;
}
