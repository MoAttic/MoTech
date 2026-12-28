#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gl_api.h"
#include "gl_block.h"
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
    TIMER_SLOTS = 2,
    CORNERS_PER_QUAD = 6,
    STRIP_VERTICES = 4,
    LOG_BYTES = 1024,
    TEXT_BYTES = 128,
    ERROR_READS = 8 /* a lost context may report errors without end */
};
constexpr uint32_t ALPHA_BITS = 0xff000000u;
constexpr uint32_t ALPHA_CHANNEL = 3;
constexpr uint8_t ON = 1;

/** The slots of the vertex attributes, as the shaders number them. */
enum Slot : uint32_t { SLOT_PLACE, SLOT_TEXTURE, SLOT_COLOR, SLOT_FOG, SLOT_LIGHTMAP };
constexpr uint32_t SLOT_RANGE = SLOT_FOG; /* an overlay has no fog */

/**
 * What the draws of one pass have set. A pass starts with none of it known, since everything else
 * that calls the driver may change it between passes.
 */
typedef struct DrawState {
    const MoTechGpuPipeline *pipeline; /* of the last draw, or nullptr before the first */
    MoTechGlDrawBlock block;           /* in the uniform buffer */
    uint32_t texture;                  /* bound to unit 0 */
    uint32_t lightmap;                 /* bound to unit 1 */
} DrawState;

/** One corner of an overlay quad in output pixels. */
typedef struct OverlayVertex {
    float x, y, u, v;
    float color[VECTOR];
    float range; /* of a distance field, or 0 */
} OverlayVertex;

/** The OpenGL device. */
struct MoTechGpuGl {
    MoTechGpuCore core;
    MoTechGlFns fn;
    MoTechGlHost host;
    bool lost; /* forget ran, so no GL call is made any more */
    uint32_t programs[MOTECH_GL_PROGRAMS];
    uint32_t draw_array, draw_buffer, draw_uniforms;
    uint32_t overlay_array, overlay_buffer;
    uint32_t empty_array;
    uint32_t mixed_frame; /* the framebuffer of a pass whose depth is another target */
    int32_t show_source, show_dest, show_look;
    int32_t overlay_output, overlay_kind;
    bool timer;
    bool timer_open;
    uint32_t timer_slot;
    uint32_t queries[TIMER_SLOTS];
    bool pending[TIMER_SLOTS];
    bool timed;
    uint64_t gpu_ns;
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

/* Timer. */

/** Takes the result of a slot when the driver has it. */
static void take_time(MoTechGpuGl *gl, uint32_t slot) {
    int32_t ready = 0;
    if (!gl->pending[slot]) {
        return;
    }
    gl->fn.get_query_object_iv(gl->queries[slot], GLV_QUERY_RESULT_AVAILABLE, &ready);
    if (!ready) {
        return;
    }
    int32_t disjoint = 0;
    uint64_t ns = 0;
    if (gl->host.profile == MOTECH_GL_ES_30) {
        gl->fn.get_integer_v(GLV_GPU_DISJOINT, &disjoint);
    }
    gl->fn.get_query_object_ui64v(gl->queries[slot], GLV_QUERY_RESULT, &ns);
    gl->pending[slot] = false;
    if (!disjoint) {
        gl->gpu_ns = ns;
        gl->timed = true;
        MOTECH_PROFILE_GPU_TIME(ns);
    }
}

/** Starts to time the lists and the show of one picture. */
static void begin_time(MoTechGpuGl *gl) {
    if (!gl->timer || gl->timer_open) {
        return;
    }
    take_time(gl, gl->timer_slot); /* the older one, before its slot is used again */
    take_time(gl, (gl->timer_slot + 1) % TIMER_SLOTS);
    gl->pending[gl->timer_slot] = false;
    gl->fn.begin_query(GLV_TIME_ELAPSED, gl->queries[gl->timer_slot]);
    gl->timer_open = true;
}

/** Ends the time of one picture and moves to the other slot. */
static void end_time(MoTechGpuGl *gl) {
    if (gl->timer_open) {
        gl->fn.end_query(GLV_TIME_ELAPSED);
        gl->pending[gl->timer_slot] = true;
        gl->timer_slot = (gl->timer_slot + 1) % TIMER_SLOTS;
        gl->timer_open = false;
    }
}

/** Gives the time of the last picture whose result has arrived. */
static int gl_gpu_time(void *device, uint64_t *ns) {
    const MoTechGpuGl *gl = (const MoTechGpuGl *)device;
    if (!gl->timer) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    if (!gl->timed) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *ns = gl->gpu_ns;
    return MOTECH_OK;
}

/* Surfaces. */

/** Lets clears, blits and copies reach every pixel and channel. */
static void open_writes(const MoTechGlFns *fn) {
    fn->disable(GLV_SCISSOR_TEST);
    fn->color_mask(ON, ON, ON, ON);
    fn->depth_mask(ON);
}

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

/** Deletes the objects of a surface. */
static void gl_drop(void *device, MoTechGpuSurface *s) {
    const MoTechGpuGl *gl = (const MoTechGpuGl *)device;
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
    open_writes(fn);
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
    bool made = is_target ? make_target(&gl->fn, s) : make_texture(&gl->fn, s);
    int rc = check_gl(gl);
    if (rc == MOTECH_OK && !made) {
        rc = is_target ? motech_gpu_fail(&gl->core, MOTECH_ERR_IO, "the framebuffer is incomplete")
                       : motech_gpu_fail(&gl->core, MOTECH_ERR_NOMEM, "no memory for the texels");
    }
    if (rc != MOTECH_OK) {
        gl_drop(gl, s);
    }
    return rc;
}

/** Copies the overlap of two sizes of a target on the GPU. */
static int gl_keep(void *device, const MoTechGpuSurface *old, const MoTechGpuSurface *fresh) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    int32_t width = old->width < fresh->width ? old->width : fresh->width;
    int32_t height = old->height < fresh->height ? old->height : fresh->height;
    uint32_t planes = GLV_COLOR_BUFFER_BIT | (old->with_depth ? GLV_DEPTH_BUFFER_BIT : 0u);
    open_writes(&gl->fn);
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
    gl->fn.bind_framebuffer(GLV_FRAMEBUFFER, target->gl_frame);
    gl->fn.read_pixels(r->x, r->y, r->width, r->height, GLV_RGBA, GLV_UNSIGNED_BYTE,
                       readback->pixels);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TARGET_BINDS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_READBACKS, 1);
    return check_gl(gl);
}

/* Pass. */

/** Uploads the vertices of a list. */
static int gl_begin(void *device, const MoTechGpuList *list) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    int rc = check_context(gl);
    if (rc != MOTECH_OK) {
        return rc;
    }
    begin_time(gl);
    if (list->vertex_count > 0) {
        gl->fn.bind_buffer(GLV_ARRAY_BUFFER, gl->draw_buffer);
        gl->fn.buffer_data(GLV_ARRAY_BUFFER,
                           (ptrdiff_t)(list->vertex_count * sizeof(MoTechGpuVertex)),
                           list->vertices, GLV_STREAM_DRAW);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTEX_BYTES,
                             list->vertex_count * sizeof(MoTechGpuVertex));
    }
    return check_gl(gl);
}

/** True when two blends combine alike. */
static bool same_blend(const MoTechGpuBlend *a, const MoTechGpuBlend *b) {
    bool inputs = a->enabled == b->enabled && a->equation == b->equation && a->source == b->source;
    bool outputs = a->destination == b->destination && a->constant == b->constant &&
                   a->source_scale == b->source_scale;
    return inputs && outputs;
}

/** True when two samplers read the same part of their texture. */
static bool same_part(const MoTechGpuSampler *a, const MoTechGpuSampler *b) {
    bool across = a->min_u == b->min_u && a->max_u == b->max_u;
    return across && a->min_v == b->min_v && a->max_v == b->max_v;
}

/** True when two samplers read one texture alike. */
static bool same_sampler(const MoTechGpuSampler *a, const MoTechGpuSampler *b) {
    bool filtered =
        a->texture == b->texture && a->linear == b->linear && a->mip_linear == b->mip_linear;
    bool wrapped = a->wrap_u == b->wrap_u && a->wrap_v == b->wrap_v;
    bool sampled = a->function == b->function && a->alpha_from_texture == b->alpha_from_texture;
    bool scaled = a->lod_bias == b->lod_bias && a->uv_scale == b->uv_scale;
    bool modes = filtered && wrapped && sampled;
    return modes && scaled && same_part(a, b);
}

/** True when two pipelines test and write depth alike. */
static bool same_depth(const MoTechGpuPipeline *a, const MoTechGpuPipeline *b) {
    return a->depth_test == b->depth_test && a->depth_compare == b->depth_compare &&
           a->depth_write == b->depth_write;
}

/** True when two rectangles cover the same pixels. */
static bool same_rect(const MoTechGpuRect *a, const MoTechGpuRect *b) {
    bool placed = a->x == b->x && a->y == b->y;
    return placed && a->width == b->width && a->height == b->height;
}

/** True when two pipelines run the same tests and write the same channels and pixels. */
static bool same_tests(const MoTechGpuPipeline *a, const MoTechGpuPipeline *b) {
    bool tested = a->alpha_test == b->alpha_test && a->alpha_compare == b->alpha_compare;
    bool forced = a->alpha_reference == b->alpha_reference && a->force_alpha == b->force_alpha;
    bool alike = tested && forced && same_depth(a, b);
    return alike && same_rect(&a->scissor, &b->scissor) && a->color_mask == b->color_mask;
}

/** True when two pipelines fade into the same fog. */
static bool same_fog(const MoTechGpuPipeline *a, const MoTechGpuPipeline *b) {
    bool fog = a->fog == b->fog && a->fog_color[0] == b->fog_color[0];
    return fog && a->fog_color[1] == b->fog_color[1] && a->fog_color[2] == b->fog_color[2];
}

/** True when two pipelines draw alike, so neighbors share one call. */
static bool same_pipeline(const MoTechGpuPipeline *a, const MoTechGpuPipeline *b) {
    bool sampled = !a->textured || same_sampler(&a->sampler, &b->sampler);
    bool lit = !a->lightmapped || same_sampler(&a->lightmap, &b->lightmap);
    bool albedo = a->textured == b->textured && sampled;
    bool texture = albedo && a->lightmapped == b->lightmapped && lit;
    bool shaped = a->space == b->space && a->one == b->one && same_fog(a, b);
    bool drawn = shaped && texture && same_tests(a, b);
    return drawn && same_blend(&a->blend, &b->blend);
}

/*
 * Each setter takes the pipeline of the draw before in the same pass, or nullptr, and calls the
 * driver only when its state differs.
 */

/** Sets the depth test. A write needs the test on, so it runs with a compare that always passes. */
static void set_depth(const MoTechGlFns *fn, const MoTechGpuPipeline *last,
                      const MoTechGpuPipeline *p) {
    static const uint32_t compares[] = {GLV_NEVER, GLV_ALWAYS, GLV_LESS,    GLV_LEQUAL,
                                        GLV_EQUAL, GLV_GEQUAL, GLV_GREATER, GLV_NOTEQUAL};
    if (last && same_depth(last, p)) {
        return;
    }
    if (!p->depth_test && !p->depth_write) {
        fn->disable(GLV_DEPTH_TEST);
        return;
    }
    fn->enable(GLV_DEPTH_TEST);
    fn->depth_func(p->depth_test ? compares[p->depth_compare] : GLV_ALWAYS);
    fn->depth_mask(p->depth_write ? ON : 0);
}

/** True when the driver state of one blend already serves the next. */
static bool blend_is_set(const MoTechGpuBlend *a, const MoTechGpuBlend *b) {
    if (!b->enabled) {
        return !a->enabled;
    }
    bool inputs = a->enabled && a->equation == b->equation && a->source == b->source;
    return inputs && a->destination == b->destination && a->constant == b->constant;
}

/** Sets the blend. The alpha of the fragment replaces the stored one. */
static void set_blend(const MoTechGlFns *fn, const MoTechGpuPipeline *last,
                      const MoTechGpuPipeline *p) {
    static const uint32_t equations[] = {GLV_FUNC_ADD, GLV_FUNC_SUBTRACT,
                                         GLV_FUNC_REVERSE_SUBTRACT};
    static const uint32_t factors[] = {GLV_ZERO,           GLV_ONE,
                                       GLV_SRC_ALPHA,      GLV_ONE_MINUS_SRC_ALPHA,
                                       GLV_DST_ALPHA,      GLV_ONE_MINUS_DST_ALPHA,
                                       GLV_CONSTANT_COLOR, GLV_ONE_MINUS_CONSTANT_COLOR,
                                       GLV_DST_COLOR};
    const MoTechGpuBlend *b = &p->blend;
    const MoTechGpuBlend *a = last ? &last->blend : nullptr;
    /* the source scale is a uniform, and a disabled blend reads none of its terms */
    if (a && blend_is_set(a, b)) {
        return;
    }
    if (!b->enabled) {
        fn->disable(GLV_BLEND);
        return;
    }
    float k = 0.0f;
    if (b->constant > 0.0f) {
        k = b->constant < 1.0f ? b->constant : 1.0f;
    }
    fn->enable(GLV_BLEND);
    fn->blend_color(k, k, k, k);
    fn->blend_equation_separate(equations[b->equation], GLV_FUNC_ADD);
    fn->blend_func_separate(factors[b->source], factors[b->destination], GLV_ONE, GLV_ZERO);
}

/** Sets the channels a draw may write. */
static void set_color_mask(const MoTechGlFns *fn, const MoTechGpuPipeline *last,
                           const MoTechGpuPipeline *p) {
    if (last && last->color_mask == p->color_mask) {
        return;
    }
    uint8_t mask[VECTOR];
    for (uint32_t i = 0; i < VECTOR; i++) {
        mask[i] = (uint8_t)((p->color_mask >> i) & 1u);
    }
    fn->color_mask(mask[0], mask[1], mask[2], mask[ALPHA_CHANNEL]);
}

/** Limits an edge of a scissor to a side of its target. */
static int32_t on_side(int64_t edge, int32_t side) {
    if (edge < 0) {
        return 0;
    }
    return edge < side ? (int32_t)edge : side;
}

/** Sets the pixels a draw may write. A driver adds the sides of a scissor in 32 bits, so the box it
 * gets lies inside the target. */
static void set_scissor(const MoTechGlFns *fn, const MoTechGpuSurface *target,
                        const MoTechGpuPipeline *last, const MoTechGpuPipeline *p) {
    if (last && same_rect(&last->scissor, &p->scissor)) {
        return;
    }
    if (p->scissor.width == 0 || p->scissor.height == 0) {
        fn->disable(GLV_SCISSOR_TEST);
        return;
    }
    int32_t x = on_side(p->scissor.x, target->width);
    int32_t y = on_side(p->scissor.y, target->height);
    int32_t right = on_side((int64_t)p->scissor.x + p->scissor.width, target->width);
    int32_t bottom = on_side((int64_t)p->scissor.y + p->scissor.height, target->height);
    fn->enable(GLV_SCISSOR_TEST);
    fn->scissor(x, y, right - x, bottom - y);
}

/** Puts a block into the uniform buffer. The first one of a pass also binds the buffer. */
static void upload_block(const MoTechGpuGl *gl, const MoTechGlDrawBlock *block, bool first) {
    if (first) {
        gl->fn.bind_buffer(GLV_UNIFORM_BUFFER, gl->draw_uniforms);
    }
    gl->fn.buffer_data(GLV_UNIFORM_BUFFER, (ptrdiff_t)sizeof *block, block, GLV_STREAM_DRAW);
    if (first) {
        gl->fn.bind_buffer_base(GLV_UNIFORM_BUFFER, 0, gl->draw_uniforms);
    }
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_UNIFORM_BYTES, sizeof *block);
}

/** Binds the lightmap to unit 1 and leaves unit 0 active. The first draw of a pass also unbinds
 * what a show left there, so no pass draws into a texture that a sampler still holds. */
static void bind_lightmap(const MoTechGlFns *fn, uint32_t name, DrawState *state) {
    if (state->pipeline && name == state->lightmap) {
        return;
    }
    fn->active_texture(GLV_TEXTURE0 + 1);
    fn->bind_texture(GLV_TEXTURE_2D, name);
    fn->active_texture(GLV_TEXTURE0);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BINDS, 1);
    state->lightmap = name;
}

/** Gives the driver what the next draw needs and the draws before it have not set. */
static void prepare_draw(const MoTechGpuGl *gl, const MoTechGpuSurface *target,
                         const MoTechGpuPipeline *p, DrawState *state) {
    const MoTechGlFns *fn = &gl->fn;
    const MoTechGpuPipeline *last = state->pipeline;
    const MoTechGpuSurface *texture =
        p->textured ? motech_gpu_find(&gl->core.textures, p->sampler.texture) : nullptr;
    const MoTechGpuSurface *lightmap =
        p->lightmapped ? motech_gpu_find(&gl->core.textures, p->lightmap.texture) : nullptr;
    set_depth(fn, last, p);
    set_blend(fn, last, p);
    set_color_mask(fn, last, p);
    set_scissor(fn, target, last, p);
    MoTechGlDrawBlock block = motech_gl_draw_block(target, p, texture, lightmap);
    if (!last || memcmp((const unsigned char *)&block, (const unsigned char *)&state->block,
                        sizeof block) != 0) {
        upload_block(gl, &block, !last);
        state->block = block;
    }
    uint32_t name = texture ? texture->gl_color : 0;
    if (!last || name != state->texture) {
        fn->bind_texture(GLV_TEXTURE_2D, name);
        MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BINDS, 1);
        state->texture = name;
    }
    bind_lightmap(fn, lightmap ? lightmap->gl_color : 0, state);
    state->pipeline = p;
}

/** Issues the draws of a pass in order. Neighbors with one pipeline share a call. */
static void run_draws(const MoTechGpuGl *gl, const MoTechGpuPass *pass) {
    const MoTechGpuPassCommand *c = pass->command;
    DrawState state = {0};
    size_t i = 0;
    while (i < c->draw_count) {
        const MoTechGpuDraw *draw = &c->draws[i];
        uint32_t count = draw->vertex_count;
        for (i++; i < c->draw_count && c->draws[i].first_vertex == draw->first_vertex + count &&
                  same_pipeline(&draw->pipeline, &c->draws[i].pipeline);
             i++) {
            count += c->draws[i].vertex_count;
        }
        if (count == 0) {
            continue;
        }
        prepare_draw(gl, pass->color, &draw->pipeline, &state);
        gl->fn.draw_arrays(GLV_TRIANGLES, (int32_t)draw->first_vertex, (int32_t)count);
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

/** Binds the planes of a pass, clears what it asks for and draws. */
static int gl_pass(void *device, const MoTechGpuPass *pass) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    const MoTechGlFns *fn = &gl->fn;
    const MoTechGpuPassCommand *c = pass->command;
    bool mixed = pass->depth && pass->depth != pass->color;
    fn->bind_framebuffer(GLV_FRAMEBUFFER, mixed ? gl->mixed_frame : pass->color->gl_frame);
    if (mixed && !attach(fn, pass->color->gl_color, pass->depth->gl_depth)) {
        return motech_gpu_fail(&gl->core, MOTECH_ERR_IO, "the framebuffer is incomplete");
    }
    open_writes(fn);
    if (c->clears_color) {
        MoTechGpuColor clear = motech_gpu_unpack(c->clear_color);
        const float color[VECTOR] = {clear.r, clear.g, clear.b, clear.a};
        fn->clear_buffer_fv(GLV_COLOR, 0, color);
    }
    if (c->clears_depth) {
        const float depth = carried_depth(c->clear_depth);
        fn->clear_buffer_fv(GLV_DEPTH, 0, &depth);
    }
    fn->viewport(0, 0, pass->color->width, pass->color->height);
    fn->use_program(gl->programs[MOTECH_GL_PROGRAM_DRAW]);
    fn->bind_vertex_array(gl->draw_array);
    fn->active_texture(GLV_TEXTURE0);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_PASSES, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TARGET_BINDS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_CLEARS, (c->clears_color != 0) + (c->clears_depth != 0));
    run_draws(gl, pass);
    return check_gl(gl);
}

/* Show. */

/** Asks the host for the output size. */
static void gl_output_size(void *device, int32_t *width, int32_t *height) {
    const MoTechGpuGl *gl = (const MoTechGpuGl *)device;
    gl->host.output_size(gl->host.self, width, height);
}

/** Stretches the shown target over dest. The scissor holds the visible part of dest. */
static void draw_shown(const MoTechGpuGl *gl, const MoTechGpuFrame *f) {
    const MoTechGlFns *fn = &gl->fn;
    const MoTechGpuShow *show = f->show;
    bool swapped = show->parity != 0;
    fn->use_program(gl->programs[MOTECH_GL_PROGRAM_SHOW]);
    fn->bind_vertex_array(gl->empty_array);
    fn->active_texture(GLV_TEXTURE0 + 1);
    fn->bind_texture(GLV_TEXTURE_2D, swapped ? f->shown->gl_color : f->other->gl_color);
    fn->active_texture(GLV_TEXTURE0);
    fn->bind_texture(GLV_TEXTURE_2D, swapped ? f->other->gl_color : f->shown->gl_color);
    fn->uniform_4i(gl->show_source, show->source.x, show->source.y, show->source.width,
                   show->source.height);
    fn->uniform_4i(gl->show_dest, show->dest.x, show->dest.y, show->dest.width, show->dest.height);
    fn->uniform_4f(gl->show_look, show->brightness, show->linear ? 1.0f : 0.0f, (float)f->height,
                   0.0f);
    fn->draw_arrays(GLV_TRIANGLE_STRIP, 0, STRIP_VERTICES);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_DRAWS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTICES, STRIP_VERTICES);
}

/** One side of a quad on one axis: the pixel edges it covers and the texture places at them. */
typedef struct Span {
    float low, high, from, to;
} Span;

/**
 * The pixels from 0 to `side` whose centers lie in a quad from `start` on, as the software device
 * picks them. A driver snaps a corner to its own grid, so it gets whole pixel edges, which no
 * center lies near, with the texture places that belong to them.
 */
static Span span_of(float start, float length, float from, float to, int32_t side) {
    float low = fminf(fmaxf(ceilf(start - 0.5f), 0.0f), (float)side);
    float high = fminf(fmaxf(ceilf(start + length - 0.5f), 0.0f), (float)side);
    if (!(high > low)) {
        return (Span){0.0f, 0.0f, from, from}; /* covers no center, so nothing is drawn */
    }
    return (Span){low, high, from + (low - start) / length * (to - from),
                  from + (high - start) / length * (to - from)};
}

/** Writes the two triangles of a quad placed over dest, limited to the output. */
static void place_quad(const MoTechGpuFrame *f, const MoTechGpuOverlayQuad *q, float range,
                       OverlayVertex out[CORNERS_PER_QUAD]) {
    static const uint8_t right[CORNERS_PER_QUAD] = {0, 1, 1, 0, 1, 0};
    static const uint8_t below[CORNERS_PER_QUAD] = {0, 0, 1, 0, 1, 1};
    const MoTechGpuShow *show = f->show;
    float scale_x = (float)show->dest.width / (float)show->design_width;
    float scale_y = (float)show->dest.height / (float)show->design_height;
    Span across =
        span_of((float)show->dest.x + q->x * scale_x, q->width * scale_x, q->u0, q->u1, f->width);
    Span down =
        span_of((float)show->dest.y + q->y * scale_y, q->height * scale_y, q->v0, q->v1, f->height);
    for (size_t i = 0; i < CORNERS_PER_QUAD; i++) {
        out[i].x = right[i] ? across.high : across.low;
        out[i].y = below[i] ? down.high : down.low;
        out[i].u = right[i] ? across.to : across.from;
        out[i].v = below[i] ? down.to : down.from;
        memcpy(out[i].color, q->color, sizeof out[i].color);
        out[i].range = range;
    }
}

/** Writes the corners of every quad and then those of every triangle of a run. */
static void place_run(const MoTechGpuFrame *f, const MoTechGpuOverlayRun *run,
                      const MoTechGpuSurface *texture, OverlayVertex *out) {
    for (size_t i = 0; run->quads && i < run->quad_count; i++, out += CORNERS_PER_QUAD) {
        const MoTechGpuOverlayQuad *q = &run->quads[i];
        place_quad(f, q, motech_gpu_field_range(f->show, run, texture, q), out);
    }
    for (size_t i = 0; i < run->index_count; i++, out++) {
        const MoTechGpuOverlayVertex *v = &run->vertices[run->indices[i]];
        MoTechGpuPlace at = motech_gpu_place(f->show, v, 0, 0);
        *out = (OverlayVertex){.x = at.x, .y = at.y, .u = v->u, .v = v->v};
        memcpy(out->color, v->color, sizeof out->color);
    }
}

/** Draws one overlay run. */
static int draw_run(MoTechGpuGl *gl, const MoTechGpuFrame *f, const MoTechGpuOverlayRun *run) {
    constexpr size_t most = INT32_MAX;
    bool fits = run->quad_count <= most / CORNERS_PER_QUAD &&
                run->index_count <= most - run->quad_count * CORNERS_PER_QUAD;
    size_t count = fits ? run->quad_count * CORNERS_PER_QUAD + run->index_count : most;
    if (count == 0) {
        return MOTECH_OK;
    }
    OverlayVertex *corners = fits ? (OverlayVertex *)calloc(count, sizeof(OverlayVertex)) : nullptr;
    if (!corners) {
        return motech_gpu_fail(&gl->core, MOTECH_ERR_NOMEM, "no memory for the overlay run");
    }
    const MoTechGpuSurface *texture =
        run->key != 0 ? motech_gpu_find(&gl->core.overlays, run->key) : nullptr;
    place_run(f, run, texture, corners);
    bool adds = run->blend == MOTECH_GPU_OVERLAY_BLEND_ADDITIVE;
    gl->fn.blend_func_separate(GLV_SRC_ALPHA, adds ? GLV_ONE : GLV_ONE_MINUS_SRC_ALPHA, GLV_ONE,
                               GLV_ZERO);
    bool linear = run->linear != 0 || run->field_spread > 0.0f;
    gl->fn.bind_texture(GLV_TEXTURE_2D, texture ? texture->gl_color : 0);
    gl->fn.uniform_4i(gl->overlay_kind, texture != nullptr, linear, run->repeat != 0, 0);
    gl->fn.buffer_data(GLV_ARRAY_BUFFER, (ptrdiff_t)(count * sizeof(OverlayVertex)), corners,
                       GLV_STREAM_DRAW);
    gl->fn.draw_arrays(GLV_TRIANGLES, 0, (int32_t)count);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_TEXTURE_BINDS, 1);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_VERTEX_BYTES, count * sizeof(OverlayVertex));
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
    gl->fn.read_pixels(r->x, f->height - r->y - r->height, r->width, r->height, GLV_RGBA,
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

/** Draws the picture into the output, reads the capture and swaps. */
static int gl_show(void *device, const MoTechGpuFrame *f) {
    MoTechGpuGl *gl = (MoTechGpuGl *)device;
    const MoTechGlFns *fn = &gl->fn;
    int rc = check_context(gl);
    if (rc != MOTECH_OK) {
        return rc;
    }
    begin_time(gl);
    fn->bind_framebuffer(GLV_FRAMEBUFFER, 0);
    fn->viewport(0, 0, f->width, f->height);
    open_writes(fn);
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
    if (rc == MOTECH_OK && f->show->capture) {
        capture_output(gl, f);
    }
    end_time(gl);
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
    gl->timer_open = false;
    gl->timed = false;
}

/** The OpenGL backend of the core. */
static const MoTechGpuBackend GL_BACKEND = {.begin = gl_begin,
                                            .make = gl_make,
                                            .drop = gl_drop,
                                            .keep = gl_keep,
                                            .upload = gl_upload,
                                            .copy = gl_copy,
                                            .pass = gl_pass,
                                            .read = gl_read,
                                            .output_size = gl_output_size,
                                            .show = gl_show,
                                            .gpu_time = gl_gpu_time,
                                            .forget = gl_forget};

/* Creation. */

/** Points a vertex attribute at floats of the bound buffer. */
static void attribute(const MoTechGlFns *fn, uint32_t slot, int32_t floats, size_t stride,
                      size_t offset) {
    fn->enable_vertex_attrib_array(slot);
    fn->vertex_attrib_pointer(slot, floats, GLV_FLOAT, 0, (int32_t)stride,
                              (const void *)(uintptr_t)offset);
}

/** Creates the buffers and the vertex layouts of the three programs. */
static void make_buffers(MoTechGpuGl *gl) {
    const MoTechGlFns *fn = &gl->fn;
    constexpr size_t vertex = sizeof(MoTechGpuVertex);
    fn->gen_framebuffers(1, &gl->mixed_frame);
    fn->gen_buffers(1, &gl->draw_uniforms);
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
    attribute(fn, SLOT_PLACE, 2, sizeof(OverlayVertex), offsetof(OverlayVertex, x));
    attribute(fn, SLOT_TEXTURE, 2, sizeof(OverlayVertex), offsetof(OverlayVertex, u));
    attribute(fn, SLOT_COLOR, VECTOR, sizeof(OverlayVertex), offsetof(OverlayVertex, color));
    attribute(fn, SLOT_RANGE, 1, sizeof(OverlayVertex), offsetof(OverlayVertex, range));
}

/** Points the samplers at their units and finds the uniforms. */
static bool find_uniforms(MoTechGpuGl *gl) {
    const MoTechGlFns *fn = &gl->fn;
    uint32_t draw = gl->programs[MOTECH_GL_PROGRAM_DRAW];
    uint32_t show = gl->programs[MOTECH_GL_PROGRAM_SHOW];
    uint32_t overlay = gl->programs[MOTECH_GL_PROGRAM_OVERLAY];
    uint32_t block = fn->get_uniform_block_index(draw, "Draw");
    if (block == GLV_INVALID_INDEX) {
        return false;
    }
    fn->uniform_block_binding(draw, block, 0);
    fn->use_program(draw);
    fn->uniform_1i(fn->get_uniform_location(draw, "tex"), 0);
    fn->uniform_1i(fn->get_uniform_location(draw, "light"), 1);
    fn->use_program(show);
    fn->uniform_1i(fn->get_uniform_location(show, "even"), 0);
    fn->uniform_1i(fn->get_uniform_location(show, "odd"), 1);
    gl->show_source = fn->get_uniform_location(show, "u_source");
    gl->show_dest = fn->get_uniform_location(show, "u_dest");
    gl->show_look = fn->get_uniform_location(show, "u_look");
    fn->use_program(overlay);
    fn->uniform_1i(fn->get_uniform_location(overlay, "atlas"), 0);
    gl->overlay_output = fn->get_uniform_location(overlay, "u_output");
    gl->overlay_kind = fn->get_uniform_location(overlay, "u_kind");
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
    if (!find_uniforms(gl)) {
        return motech_gpu_fail(&gl->core, MOTECH_ERR_IO, "the draw program has no Draw block");
    }
    read_limits(gl);
    fn->disable(GLV_DITHER);
    fn->pixel_store_i(GLV_UNPACK_ALIGNMENT, (int32_t)sizeof(uint32_t));
    fn->pixel_store_i(GLV_PACK_ALIGNMENT, (int32_t)sizeof(uint32_t));
    gl->timer = motech_gl_load_timer(&gl->fn, &gl->host);
    if (gl->timer) {
        fn->gen_queries(TIMER_SLOTS, gl->queries);
    }
    return check_gl(gl);
}

/** Checks the table of a host. */
static int check_host(const MoTechGlHost *host) {
    if (!host) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&host->table, MOTECH_TABLE_BYTES_THROUGH(MoTechGlHost, swap));
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!host->load || !host->output_size || !host->swap) {
        return MOTECH_ERR_CONTRACT;
    }
    bool known = host->profile == MOTECH_GL_ES_30 || host->profile == MOTECH_GL_CORE_33;
    return known ? MOTECH_OK : MOTECH_ERR_INVALID;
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
    int rc = check_host(host);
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
    if (gl->timer_open) {
        fn->end_query(GLV_TIME_ELAPSED);
    }
    if (gl->timer) {
        fn->delete_queries(TIMER_SLOTS, gl->queries);
    }
    fn->delete_framebuffers(1, &gl->mixed_frame);
    fn->delete_buffers(1, &gl->draw_uniforms);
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
        delete_objects(gl);
    }
    free(gl);
}

const MoTechGpuApi *motech_gpu_gl_api(const MoTechGpuGl *gl) {
    return gl ? &gl->core.api : nullptr;
}
