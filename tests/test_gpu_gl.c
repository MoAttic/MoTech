#include <math.h>
#include <stdlib.h>

#include "check.h"
#include "motech/gpu.h"
#include "motech/gpu_scene.h"
#include "motech/profiler.h"
#include "motech/viewport.h"
#include "weird.h"

/*
 * The GL device on a fake driver that counts calls and fails on demand. It proves the paths a real
 * driver does not reach at will. gpu_gl_check runs the device on a real one.
 */

/* The calls of a draw pass that change state, by the state they change. */
enum Made : uint32_t {
    MADE_PROGRAM,
    MADE_ARRAY,
    MADE_DEPTH,
    MADE_BLEND,
    MADE_MASK,
    MADE_SCISSOR,
    MADE_BUFFER,
    MADE_UNIFORM,
    MADE_TEXTURE,
    MADE_KINDS
};

constexpr uint32_t CAP_DEPTH = 0x0B71;
constexpr uint32_t CAP_BLEND = 0x0BE2;
constexpr uint32_t CAP_SCISSOR = 0x0C11;
constexpr uint32_t UNIFORM_TARGET = 0x8A11;
enum {
    BLOCK_BYTES = 256, /* the look of a draw and then its placement, which have a buffer each */
    SKIN_BYTES = 400,
    PLACE_BYTES = 176,
    TINT_BYTES = 240,
    DRAWS_KEPT = 256,
    QUERIES_KEPT = 4096,
    POINTS = 3, /* of the uniform blocks: the look, the skin and the placement */
    POINT_SKIN = 1,
    POINT_PLACE = 2,
    BUFFERS_KEPT = 4096,
    ALIGNMENT = 64 /* of a range of a uniform buffer */
};

/* The state a draw reads. Every member has 4 byte alignment, so equal states have equal bytes. */
typedef struct State {
    uint32_t frame; /* the framebuffer */
    int32_t view[4];
    uint32_t program, array, texture, lightmap; /* bound to unit 0 and unit 1 */
    uint32_t depth, depth_func, depth_mask;
    uint32_t blend, equation, source, destination, constant;
    uint32_t color_mask, scissor;
    int32_t box[4];
    unsigned char uniforms[BLOCK_BYTES];
} State;

enum { LIGHT_PLACE = 100 }; /* of the sampler named light, which no other uniform gets */

static State g_state;
static uint32_t g_unit;           /* the active texture unit */
static State g_drawn[DRAWS_KEPT]; /* what each draw read */

/* What the fake driver counts and how it fails. */
typedef struct Fake {
    const char *missing;  /* the function the loader does not find */
    bool bad_shader;      /* every shader fails with a log */
    bool bad_frame;       /* every framebuffer is incomplete */
    uint32_t error;       /* the next answer of glGetError */
    uint32_t late_error;  /* becomes that with the next draw */
    uint32_t next_name;   /* the last object name given out */
    int32_t live_objects; /* created and not deleted */
    uint32_t calls;       /* of any function */
    uint32_t draws;
    uint32_t made[MADE_KINDS];
    int32_t last_count; /* the vertices of the last draw */
    uint32_t swaps;
    int32_t width, height; /* of the output */
    bool timer;
    bool late;                    /* a query is ready only after a newer one has begun */
    uint32_t begins;              /* queries begun */
    uint32_t began[QUERIES_KEPT]; /* the number of the last begin of each query */
    uint64_t times[QUERIES_KEPT]; /* the result of each query */
    uint64_t now;                 /* the clock of the GPU */
    uint64_t open_since;
    uint32_t open_query;     /* the elapsed time query that runs */
    bool disjoint;           /* the clock broke, until this is read */
    bool no_moments;         /* the clock tells elapsed times alone */
    bool tiled;              /* every part of a picture takes the time of all before it too */
    uint64_t scene;          /* the start of the picture on such a GPU */
    bool startless;          /* the next query does not see its start */
    int32_t side;            /* every size limit of the driver, or 0 for the usual small ones */
    bool stuck;              /* glGetError never runs out of errors, as on a lost context */
    uint32_t vertex_uploads; /* into a vertex or an index buffer */
    uint32_t uniform_uploads;
    uint32_t elements;       /* draws of a mesh */
    uintptr_t element_start; /* of the last one, in bytes */
    ptrdiff_t sub_start, sub_bytes;
} Fake;

static Fake g_fake;

constexpr uint32_t CONTEXT_LOST = 0x0507; /* what a lost context answers */

static void touch(void) {
    g_fake.calls++;
}
static void f_u(uint32_t a) {
    (void)a;
    touch();
}
static void f_uu(uint32_t a, uint32_t b) {
    (void)a;
    (void)b;
    touch();
}
static void f_uuu(uint32_t a, uint32_t b, uint32_t c) {
    (void)a;
    (void)b;
    (void)c;
    touch();
}
static void f_uuuu(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    (void)d;
    f_uuu(a, b, c);
}
static void f_iiii(int32_t a, int32_t b, int32_t c, int32_t d) {
    (void)a;
    (void)b;
    (void)c;
    (void)d;
    touch();
}
static void make(enum Made kind) {
    g_fake.made[kind]++;
    touch();
}
static void set_cap(uint32_t cap, uint32_t on) {
    if (cap == CAP_DEPTH) {
        g_state.depth = on;
        make(MADE_DEPTH);
    } else if (cap == CAP_BLEND) {
        g_state.blend = on;
        make(MADE_BLEND);
    } else if (cap == CAP_SCISSOR) {
        g_state.scissor = on;
        make(MADE_SCISSOR);
    } else {
        touch();
    }
}
static void f_enable(uint32_t cap) {
    set_cap(cap, 1);
}
static void f_disable(uint32_t cap) {
    set_cap(cap, 0);
}
static void f_mask(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    g_state.color_mask = (uint32_t)r | (uint32_t)g << 1u | (uint32_t)b << 2u | (uint32_t)a << 3u;
    make(MADE_MASK);
}
static void f_depth_mask(uint8_t on) {
    g_state.depth_mask = on;
    make(MADE_DEPTH);
}
static void f_depth_func(uint32_t compare) {
    g_state.depth_func = compare;
    make(MADE_DEPTH);
}
static void f_equation(uint32_t color, uint32_t alpha) {
    (void)alpha;
    g_state.equation = color;
    make(MADE_BLEND);
}
static void f_blend_func(uint32_t source, uint32_t destination, uint32_t a, uint32_t b) {
    (void)a;
    (void)b;
    g_state.source = source;
    g_state.destination = destination;
    make(MADE_BLEND);
}
static void f_blend_color(float r, float g, float b, float a) {
    (void)g;
    (void)b;
    (void)a;
    memcpy(&g_state.constant, &r, sizeof r);
    make(MADE_BLEND);
}
static void f_scissor(int32_t x, int32_t y, int32_t width, int32_t height) {
    g_state.box[0] = x;
    g_state.box[1] = y;
    g_state.box[2] = width;
    g_state.box[3] = height;
    make(MADE_SCISSOR);
}
static void f_use_program(uint32_t program) {
    g_state.program = program;
    make(MADE_PROGRAM);
}
static void f_bind_array(uint32_t array) {
    g_state.array = array;
    make(MADE_ARRAY);
}
static void f_bind_texture(uint32_t target, uint32_t name) {
    (void)target;
    if (g_unit == 0) {
        g_state.texture = name;
    } else {
        g_state.lightmap = name;
    }
    make(MADE_TEXTURE);
}
static void f_active_texture(uint32_t unit) {
    constexpr uint32_t first = 0x84C0;
    g_unit = unit - first;
    CHECK(g_unit < 2);
    touch();
}
/* The bytes of each uniform buffer, the one that an upload fills, and the range at each point. */
static struct {
    unsigned char *bytes;
    size_t size;
} g_uniforms[BUFFERS_KEPT];
static uint32_t g_filled;
static struct {
    uint32_t name;
    size_t start;
} g_points[POINTS];

static void f_bind_buffer(uint32_t target, uint32_t name) {
    if (target == UNIFORM_TARGET) {
        g_filled = name;
    }
    touch();
}
static void f_bind_base(uint32_t target, uint32_t index, uint32_t name) {
    CHECK_EQ(target, UNIFORM_TARGET);
    CHECK(index < POINTS && name != 0);
    g_points[index].name = name;
    g_points[index].start = 0;
    make(index == 0 ? MADE_UNIFORM : MADE_BUFFER);
}
static void f_bind_range(uint32_t target, uint32_t index, uint32_t name, ptrdiff_t start,
                         ptrdiff_t bytes) {
    f_bind_base(target, index, name);
    CHECK(start >= 0 && start % (g_fake.side != 0 ? g_fake.side : ALIGNMENT) == 0);
    CHECK((size_t)start + (size_t)bytes <= g_uniforms[name % BUFFERS_KEPT].size);
    g_points[index].start = (size_t)start;
}
/* Copies what a shader reads at a point, or leaves it where nothing is bound. */
static void read_point(uint32_t index, void *out, size_t bytes) {
    const uint32_t name = g_points[index].name % BUFFERS_KEPT;
    if (g_points[index].name != 0 && g_points[index].start + bytes <= g_uniforms[name].size) {
        memcpy(out, g_uniforms[name].bytes + g_points[index].start, bytes);
    }
}
static void f_color(float r, float g, float b, float a) {
    (void)r;
    (void)g;
    (void)b;
    (void)a;
    touch();
}
/* What the last scene dropped, and the framebuffers that were bound then. */
static struct {
    uint32_t target, planes[2], drawn, picture;
    int32_t count;
    uint32_t drops;
    uint32_t bound[2]; /* for reads and for draws */
} g_scene;
static void f_invalidate(uint32_t target, int32_t count, const uint32_t *planes) {
    f_u(target);
    CHECK(count >= 1 && count <= 2);
    g_scene.target = target;
    g_scene.count = count;
    g_scene.planes[0] = planes[0];
    g_scene.planes[1] = count > 1 ? planes[1] : 0;
    g_scene.drawn = g_scene.bound[0];
    g_scene.picture = g_scene.bound[1];
    g_scene.drops++;
}
static void f_bind_frame(uint32_t target, uint32_t name) {
    enum : uint32_t { reads = 0x8CA8, draws = 0x8CA9 };
    g_scene.bound[0] = target == draws ? g_scene.bound[0] : name;
    g_scene.bound[1] = target == reads ? g_scene.bound[1] : name;
    g_state.frame = name;
    touch();
}
static void f_viewport(int32_t x, int32_t y, int32_t width, int32_t height) {
    const int32_t view[4] = {x, y, width, height};
    memcpy(g_state.view, view, sizeof view);
    touch();
}
static float g_cleared_depth;

static void f_clear(uint32_t plane, int32_t index, const float *value) {
    constexpr uint32_t depth_plane = 0x1801;
    (void)index;
    if (plane == depth_plane) {
        g_cleared_depth = value[0];
    }
    /* a clear reaches every pixel and channel, whatever the draws before it have set */
    CHECK(g_state.scissor == 0 && g_state.color_mask == 15 && g_state.depth_mask == 1);
    f_u(plane);
}
static uint32_t f_get_error(void) {
    uint32_t error = g_fake.stuck ? CONTEXT_LOST : g_fake.error;
    g_fake.error = 0;
    touch();
    return error;
}
static void f_get_integer(uint32_t name, int32_t *out) {
    constexpr uint32_t view = 0x0D3A;
    constexpr uint32_t disjoint = 0x8FBB;
    touch();
    out[0] = 64;
    if (name == disjoint) {
        out[0] = g_fake.disjoint ? 1 : 0;
        g_fake.disjoint = false;
    }
    if (name == view) {
        out[1] = 48;
    }
    if (g_fake.side != 0 && name != disjoint) {
        out[0] = g_fake.side;
        if (name == view) {
            out[1] = g_fake.side;
        }
    }
}
static const uint8_t *f_get_string(uint32_t name) {
    static const uint8_t with[] = "GL_A GL_EXT_disjoint_timer_query GL_B";
    static const uint8_t without[] = "GL_A GL_B";
    f_u(name);
    return g_fake.timer ? with : without;
}
static void f_gen(int32_t count, uint32_t *names) {
    touch();
    for (int32_t i = 0; i < count; i++) {
        names[i] = ++g_fake.next_name;
        g_fake.live_objects++;
    }
}
static void f_delete(int32_t count, const uint32_t *names) {
    touch();
    for (int32_t i = 0; i < count; i++) {
        g_fake.live_objects -= names[i] != 0 ? 1 : 0;
    }
}
static void f_tex_image(uint32_t target, int32_t level, int32_t a, int32_t b, int32_t c, int32_t d,
                        uint32_t format, uint32_t type, const void *pixels) {
    (void)pixels;
    f_iiii(level, a, b, c + d);
    f_uuu(target, format, type);
}
static void f_tex_parameter(uint32_t target, uint32_t name, int32_t value) {
    (void)value;
    f_uu(target, name);
}
static void f_pixel_store(uint32_t name, int32_t value) {
    (void)value;
    f_u(name);
}
static void f_copy(uint32_t target, int32_t level, int32_t a, int32_t b, int32_t c, int32_t d,
                   int32_t e, int32_t f) {
    f_u(target);
    f_iiii(level + a, b + c, d, e + f);
}
static void f_attach(uint32_t a, uint32_t b, uint32_t c, uint32_t d, int32_t level) {
    (void)level;
    f_uuuu(a, b, c, d);
}
static uint32_t f_frame_status(uint32_t target) {
    f_u(target);
    return g_fake.bad_frame ? 0 : 0x8CD5;
}
static void f_blit(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f, int32_t g,
                   int32_t h, uint32_t planes, uint32_t filter) {
    f_iiii(a + b, c + d, e + f, g + h);
    f_uu(planes, filter);
}
static void f_read(int32_t x, int32_t y, int32_t width, int32_t height, uint32_t format,
                   uint32_t type, void *out) {
    f_uu(format, type);
    f_iiii(x, y, width, height);
    uint32_t *pixels = (uint32_t *)out;
    for (int32_t i = 0; i < width * height; i++) {
        pixels[i] = (uint32_t)(y + i / width); /* the row that GL counts from the bottom */
    }
}
static uint32_t f_create_shader(uint32_t kind) {
    f_u(kind);
    g_fake.live_objects++;
    return ++g_fake.next_name;
}
static uint32_t f_create_program(void) {
    return f_create_shader(0);
}
static void f_delete_object(uint32_t name) {
    f_delete(1, &name);
}
static void f_source(uint32_t shader, int32_t count, const char *const *parts,
                     const int32_t *lengths) {
    f_u(shader);
    CHECK(count > 1 && lengths == nullptr);
    CHECK(strncmp(parts[0], "#version 3", 10) == 0);
}
static void f_status(uint32_t object, uint32_t name, int32_t *out) {
    f_uu(object, name);
    *out = g_fake.bad_shader ? 0 : 1;
}
static void f_log(uint32_t object, int32_t bytes, int32_t *length, char *out) {
    static const char text[] = "line 1: no such thing";
    f_u(object);
    CHECK(length == nullptr && bytes > (int32_t)sizeof text);
    memcpy(out, text, sizeof text);
}
static int32_t f_location(uint32_t program, const char *name) {
    f_u(program);
    size_t length = strlen(name);
    return strcmp(name, "light") == 0 ? LIGHT_PLACE : (int32_t)length;
}
static uint32_t f_block(uint32_t program, const char *name) {
    f_u(program);
    if (strcmp(name, "Skin") == 0) {
        return POINT_SKIN;
    }
    if (strcmp(name, "Place") == 0) {
        return POINT_PLACE;
    }
    return strcmp(name, "Draw") == 0 ? 0 : UINT32_MAX;
}
static int32_t g_light_unit; /* what the sampler named light was last pointed at */

static void f_uniform_1i(int32_t at, int32_t value) {
    if (at == LIGHT_PLACE) {
        g_light_unit = value;
    }
    f_iiii(at, value, 0, 0);
}
enum { START_PLACE = 7 };  /* of u_start, as f_location gives it */
static int32_t g_start[3]; /* what u_start was last set to */

static void f_uniform_4i(int32_t at, int32_t a, int32_t b, int32_t c, int32_t d) {
    if (at == START_PLACE) {
        const int32_t start[3] = {a, b, c};
        memcpy(g_start, start, sizeof start);
    }
    f_iiii(a, b, c, d);
}
enum { LOOK_PLACE = 6 }; /* of u_look, as f_location gives it */
static float g_look[4];  /* what u_look was last set to */

static void f_uniform_4f(int32_t at, float a, float b, float c, float d) {
    if (at == LOOK_PLACE) {
        const float look[4] = {a, b, c, d};
        memcpy(g_look, look, sizeof look);
    }
    f_color(a, b, c, d);
}
static float g_skin[SKIN_BYTES / sizeof(float)]; /* of the last draw */

static void f_buffer_data(uint32_t target, ptrdiff_t bytes, const void *data, uint32_t usage) {
    CHECK(bytes > 0 && data != nullptr);
    f_uu(target, usage);
    if (target != UNIFORM_TARGET) {
        g_fake.vertex_uploads++;
        return;
    }
    g_fake.uniform_uploads++;
    CHECK(g_filled != 0 && g_filled < BUFFERS_KEPT);
    unsigned char *kept = realloc(g_uniforms[g_filled % BUFFERS_KEPT].bytes, (size_t)bytes);
    CHECK(kept != nullptr);
    if (kept && data) {
        memcpy(kept, data, (size_t)bytes);
        g_uniforms[g_filled % BUFFERS_KEPT].bytes = kept;
        g_uniforms[g_filled % BUFFERS_KEPT].size = (size_t)bytes;
    }
}
/* Frees the bytes of the uniform buffers, which the names of every device shared. */
static void drop_uniforms(void) {
    for (size_t i = 0; i < BUFFERS_KEPT; i++) {
        free(g_uniforms[i].bytes);
        g_uniforms[i].bytes = nullptr;
        g_uniforms[i].size = 0;
    }
}
enum { LIGHTMAP_SLOT = 4 };
static int32_t g_light_floats, g_light_stride;
static uintptr_t g_light_start;

static void f_attribute(uint32_t slot, int32_t floats, uint32_t type, uint8_t normal,
                        int32_t stride, const void *start) {
    if (slot == LIGHTMAP_SLOT) {
        g_light_floats = floats;
        g_light_stride = stride;
        g_light_start = (uintptr_t)start;
    }
    f_uuu(slot, type, normal);
    CHECK(floats > 0 && stride > 0);
}
static void f_draw(uint32_t mode, int32_t first, int32_t count) {
    (void)first;
    f_u(mode);
    read_point(0, g_state.uniforms, PLACE_BYTES);
    read_point(POINT_PLACE, g_state.uniforms + PLACE_BYTES, BLOCK_BYTES - PLACE_BYTES);
    read_point(POINT_SKIN, g_skin, sizeof g_skin);
    State *seen = &g_drawn[g_fake.draws % DRAWS_KEPT];
    *seen = g_state;
    /* a test that is off reads none of its terms */
    if (!seen->depth) {
        seen->depth_func = seen->depth_mask = 0;
    }
    if (!seen->blend) {
        seen->equation = seen->source = seen->destination = seen->constant = 0;
    }
    if (!seen->scissor) {
        memset(seen->box, 0, sizeof seen->box);
    }
    g_fake.error = g_fake.late_error != 0 ? g_fake.late_error : g_fake.error;
    g_fake.late_error = 0;
    g_fake.draws++;
    g_fake.now += 10;
    g_fake.last_count = count;
}
static void f_draw_elements(uint32_t mode, int32_t count, uint32_t type, const void *start) {
    constexpr uint32_t whole = 0x1405;
    CHECK_EQ(type, whole);
    g_fake.elements++;
    g_fake.element_start = (uintptr_t)start;
    f_draw(mode, 0, count);
}
static void f_sub_data(uint32_t target, ptrdiff_t start, ptrdiff_t bytes, const void *data) {
    CHECK(start >= 0 && bytes > 0 && data != nullptr);
    f_u(target);
    g_fake.sub_start = start;
    g_fake.sub_bytes = bytes;
}
static void f_begin_query(uint32_t target, uint32_t query) {
    f_uu(target, query);
    CHECK_EQ(g_fake.open_query, 0u); /* a second one is an error of the driver */
    g_fake.open_query = query;
    g_fake.open_since = g_fake.startless ? 0 : g_fake.now;
    g_fake.startless = false;
    g_fake.now += 1001;
    g_fake.began[query % QUERIES_KEPT] = ++g_fake.begins;
}
static void f_end_query(uint32_t target) {
    f_u(target);
    CHECK(g_fake.open_query != 0);
    const uint64_t since = g_fake.tiled ? g_fake.scene : g_fake.open_since;
    g_fake.times[g_fake.open_query % QUERIES_KEPT] = g_fake.now - since;
    g_fake.open_query = 0;
}
static void f_query_ready(uint32_t query, uint32_t name, int32_t *out) {
    f_uu(query, name);
    *out = !g_fake.late || g_fake.began[query % QUERIES_KEPT] < g_fake.begins ? 1 : 0;
}
static void f_query_time(uint32_t query, uint32_t name, uint64_t *out) {
    f_uu(query, name);
    *out = g_fake.times[query % QUERIES_KEPT];
}
#if MOTECH_PROFILE
static void f_query_counter(uint32_t query, uint32_t target) {
    f_uu(query, target);
    g_fake.times[query % QUERIES_KEPT] = g_fake.now;
    g_fake.began[query % QUERIES_KEPT] = g_fake.begins;
}
static void f_get_query(uint32_t target, uint32_t name, int32_t *out) {
    f_uu(target, name);
    *out = g_fake.no_moments ? 0 : 64;
}
static void f_get_integer_64(uint32_t name, int64_t *out) {
    f_u(name);
    *out = (int64_t)g_fake.now;
}
#endif

/* The functions of the fake by name. */
typedef struct FakeRow {
    const char *name;
    MoTechGlFn fn;
} FakeRow;

#define FAKE(name, function) {name, (MoTechGlFn)(function)}

static const FakeRow g_rows[] = {FAKE("glEnable", f_enable),
                                 FAKE("glDisable", f_disable),
                                 FAKE("glViewport", f_viewport),
                                 FAKE("glScissor", f_scissor),
                                 FAKE("glColorMask", f_mask),
                                 FAKE("glDepthMask", f_depth_mask),
                                 FAKE("glDepthFunc", f_depth_func),
                                 FAKE("glBlendEquationSeparate", f_equation),
                                 FAKE("glBlendFuncSeparate", f_blend_func),
                                 FAKE("glBlendColor", f_blend_color),
                                 FAKE("glClear", f_u),
                                 FAKE("glClearColor", f_color),
                                 FAKE("glClearBufferfv", f_clear),
                                 FAKE("glGetError", f_get_error),
                                 FAKE("glGetIntegerv", f_get_integer),
                                 FAKE("glGetString", f_get_string),
                                 FAKE("glGenTextures", f_gen),
                                 FAKE("glDeleteTextures", f_delete),
                                 FAKE("glBindTexture", f_bind_texture),
                                 FAKE("glActiveTexture", f_active_texture),
                                 FAKE("glTexImage2D", f_tex_image),
                                 FAKE("glTexSubImage2D", f_tex_image),
                                 FAKE("glTexParameteri", f_tex_parameter),
                                 FAKE("glPixelStorei", f_pixel_store),
                                 FAKE("glCopyTexSubImage2D", f_copy),
                                 FAKE("glGenFramebuffers", f_gen),
                                 FAKE("glDeleteFramebuffers", f_delete),
                                 FAKE("glBindFramebuffer", f_bind_frame),
                                 FAKE("glFramebufferTexture2D", f_attach),
                                 FAKE("glCheckFramebufferStatus", f_frame_status),
                                 FAKE("glBlitFramebuffer", f_blit),
                                 FAKE("glInvalidateFramebuffer", f_invalidate),
                                 FAKE("glReadPixels", f_read),
                                 FAKE("glCreateShader", f_create_shader),
                                 FAKE("glShaderSource", f_source),
                                 FAKE("glCompileShader", f_u),
                                 FAKE("glGetShaderiv", f_status),
                                 FAKE("glGetShaderInfoLog", f_log),
                                 FAKE("glDeleteShader", f_delete_object),
                                 FAKE("glCreateProgram", f_create_program),
                                 FAKE("glAttachShader", f_uu),
                                 FAKE("glLinkProgram", f_u),
                                 FAKE("glGetProgramiv", f_status),
                                 FAKE("glGetProgramInfoLog", f_log),
                                 FAKE("glDeleteProgram", f_delete_object),
                                 FAKE("glUseProgram", f_use_program),
                                 FAKE("glGetUniformLocation", f_location),
                                 FAKE("glUniform1i", f_uniform_1i),
                                 FAKE("glUniform4i", f_uniform_4i),
                                 FAKE("glUniform4f", f_uniform_4f),
                                 FAKE("glGetUniformBlockIndex", f_block),
                                 FAKE("glUniformBlockBinding", f_uuu),
                                 FAKE("glBindBufferBase", f_bind_base),
                                 FAKE("glBindBufferRange", f_bind_range),
                                 FAKE("glGenBuffers", f_gen),
                                 FAKE("glDeleteBuffers", f_delete),
                                 FAKE("glBindBuffer", f_bind_buffer),
                                 FAKE("glBufferData", f_buffer_data),
                                 FAKE("glGenVertexArrays", f_gen),
                                 FAKE("glDeleteVertexArrays", f_delete),
                                 FAKE("glBindVertexArray", f_bind_array),
                                 FAKE("glEnableVertexAttribArray", f_u),
                                 FAKE("glVertexAttribPointer", f_attribute),
                                 FAKE("glDrawArrays", f_draw),
                                 FAKE("glDrawElements", f_draw_elements),
                                 FAKE("glBufferSubData", f_sub_data),
                                 FAKE("glGenQueriesEXT", f_gen),
                                 FAKE("glDeleteQueriesEXT", f_delete),
                                 FAKE("glBeginQueryEXT", f_begin_query),
                                 FAKE("glEndQueryEXT", f_end_query),
                                 FAKE("glGetQueryObjectivEXT", f_query_ready),
#if MOTECH_PROFILE
                                 FAKE("glQueryCounterEXT", f_query_counter),
                                 FAKE("glGetQueryivEXT", f_get_query),
                                 FAKE("glGetInteger64v", f_get_integer_64),
#endif
                                 FAKE("glGetQueryObjectui64vEXT", f_query_time)};

static MoTechGlFn load(void *self, const char *name) {
    const Fake *fake = (const Fake *)self;
    if (fake->missing && strcmp(name, fake->missing) == 0) {
        return nullptr;
    }
    for (size_t i = 0; i < sizeof g_rows / sizeof g_rows[0]; i++) {
        if (strcmp(name, g_rows[i].name) == 0) {
            return g_rows[i].fn;
        }
    }
    return nullptr;
}

static void output_size(void *self, int32_t *width, int32_t *height) {
    const Fake *fake = (const Fake *)self;
    *width = fake->width;
    *height = fake->height;
}

static void swap(void *self) {
    Fake *fake = (Fake *)self;
    fake->swaps++;
}

static MoTechGlHost host(void) {
    return (MoTechGlHost){.table = MOTECH_TABLE_HEADER(MoTechGlHost),
                          .self = &g_fake,
                          .profile = MOTECH_GL_ES_30,
                          .load = load,
                          .output_size = output_size,
                          .swap = swap};
}

static MoTechGpuGl *open_device(bool timer) {
    MoTechGpuGl *gl = nullptr;
    char error[256] = {0};
    MoTechGlHost h = host();
    g_fake = (Fake){.width = 32, .height = 16, .timer = timer};
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, error, sizeof error), MOTECH_OK);
    CHECK_STR(error, "");
    return gl;
}

static int g_calls;
static int g_status;

static void done(void *user, int status) {
    (void)user;
    g_calls++;
    g_status = status;
}

static void test_refused_creation(void) {
    char error[256];
    MoTechGpuGl *gl = nullptr;
    MoTechGlHost h = host();
    /* every function but those of the timer is required, and the refusal names it */
    for (size_t i = 0; i < sizeof g_rows / sizeof g_rows[0]; i++) {
        bool optional = strstr(g_rows[i].name, "EXT") != nullptr ||
                        strcmp(g_rows[i].name, "glGetInteger64v") == 0;
        g_fake = (Fake){.missing = g_rows[i].name, .timer = true};
        error[0] = 0;
        int rc = motech_gpu_gl_create(&h, &gl, error, sizeof error);
        CHECK_EQ(rc, optional ? MOTECH_OK : MOTECH_ERR_UNSUPPORTED);
        CHECK(optional || strstr(error, g_rows[i].name) != nullptr);
        CHECK_EQ(gl != nullptr, optional);
        motech_gpu_gl_destroy(gl);
        gl = nullptr;
        CHECK_EQ(g_fake.live_objects, 0);
    }
    g_fake = (Fake){.bad_shader = true};
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, error, sizeof error), MOTECH_ERR_IO);
    CHECK_STR(error, "line 1: no such thing");
    CHECK(gl == nullptr);
    CHECK_EQ(g_fake.live_objects, 0);
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, nullptr, 0), MOTECH_ERR_IO);

    CHECK_EQ(motech_gpu_gl_create(nullptr, &gl, error, sizeof error), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gpu_gl_create(&h, nullptr, error, sizeof error), MOTECH_ERR_INVALID);
    h.profile = 0;
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, error, sizeof error), MOTECH_ERR_INVALID);
    h = host();
    h.swap = nullptr;
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, error, sizeof error), MOTECH_ERR_CONTRACT);
    h.table.abi_version = 0;
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, error, sizeof error), MOTECH_ERR_VERSION);
    CHECK(motech_gpu_gl_api(nullptr) == nullptr);
    motech_gpu_gl_destroy(nullptr);
}

/* Breaks all state that a list may not trust. */
static void forget_all(void) {
    memset(&g_state, 0xab, sizeof g_state);
    memset(g_points, 0, sizeof g_points);
}

static int replay(const MoTechGpuApi *api, const MoTechGpuCommand *commands, size_t count) {
    static MoTechGpuVertex vertices[12];
    for (size_t i = 0; i < 12; i++) {
        vertices[i].w = 1.0f;
    }
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), commands, count, vertices, 12};
    return api->replay(api->self, &list);
}

/* Neighbors with one pipeline and joined vertices are one GL draw. */
static void test_merged_draws(void) {
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    MoTechGpuPipeline p = {.one = 1.0f, .color_mask = 15};
    MoTechGpuDraw draws[] = {{p, 0, 3}, {p, 3, 3}, {p, 6, 3}, {p, 9, 3}};
    MoTechGpuCommand commands[] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {1, 8, 8, 1}},
        {.kind = MOTECH_GPU_PASS, .as.pass = {.color = 1, .draws = draws, .draw_count = 4}}};
    CHECK_EQ(replay(api, commands, 2), MOTECH_OK);
    CHECK_EQ(g_fake.draws, 1u);
    CHECK_EQ(g_fake.last_count, 12);
    g_fake.draws = 0;
    draws[2].pipeline.blend.constant = 0.5f;
    CHECK_EQ(replay(api, commands + 1, 1), MOTECH_OK);
    CHECK_EQ(g_fake.draws, 3u);
    g_fake.draws = 0;
    draws[2] = (MoTechGpuDraw){p, 0, 3}; /* the same pipeline over vertices that do not join */
    CHECK_EQ(replay(api, commands + 1, 1), MOTECH_OK);
    CHECK_EQ(g_fake.draws, 3u);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* A target and two textures, of one level and of three. */
static void make_surfaces(const MoTechGpuApi *api, int32_t width, int32_t height) {
    MoTechGpuCommand commands[] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {1, width, height, 1}},
        {.kind = MOTECH_GPU_CREATE_TEXTURE,
         .as.texture = {.texture = 2, .width = 4, .height = 4, .levels = 1}},
        {.kind = MOTECH_GPU_CREATE_TEXTURE,
         .as.texture = {.texture = 3, .width = 4, .height = 4, .levels = 3}}};
    CHECK_EQ(replay(api, commands, 3), MOTECH_OK);
}

static MoTechGpuPipeline textured_pipeline(void) {
    return (MoTechGpuPipeline){.one = 1.0f,
                               .blend = {.source_scale = 1.0f},
                               .color_mask = 15,
                               .textured = 1,
                               .sampler = {.texture = 2, .uv_scale = 1.0f},
                               .lightmap = {.texture = 3, .uv_scale = 1.0f}};
}

/* Draws one pass and counts its calls alone. */
static void draw_pass(const MoTechGpuApi *api, const MoTechGpuDraw *draws, size_t count) {
    MoTechGpuCommand c = {.kind = MOTECH_GPU_PASS,
                          .as.pass = {.color = 1, .depth = 1, .draws = draws, .draw_count = count}};
    g_fake.draws = 0;
    memset(g_fake.made, 0, sizeof g_fake.made);
    CHECK_EQ(replay(api, &c, 1), MOTECH_OK);
}

/* A second draw calls the driver for the state it changes and for no other. */
static void test_changed_state_only(void) {
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    const MoTechGpuPipeline base = textured_pipeline();
    MoTechGpuDraw draws[2] = {{base, 0, 3}, {base, 0, 3}};
    uint32_t one[MADE_KINDS];
    draw_pass(api, draws, 1);
    memcpy(one, g_fake.made, sizeof one);
    for (uint32_t kind = 0; kind < MADE_KINDS; kind++) {
        CHECK(one[kind] > 0);
    }

    struct {
        MoTechGpuPipeline next;
        uint32_t changed; /* a bit for each kind of call the second draw makes */
    } rows[13];
    for (size_t i = 0; i < 13; i++) {
        rows[i].next = base;
        rows[i].changed = 0;
    }
    rows[1].next.sampler.texture = 3; /* the levels do not matter without mips */
    rows[1].changed = 1u << MADE_TEXTURE;
    rows[2].next.depth_write = 1;
    rows[2].changed = 1u << MADE_DEPTH;
    rows[3].next.blend.enabled = 1;
    rows[3].changed = 1u << MADE_BLEND;
    rows[4].next.color_mask = 7;
    rows[4].changed = 1u << MADE_MASK;
    rows[5].next.scissor = (MoTechGpuRect){1, 2, 3, 4};
    rows[5].changed = 1u << MADE_SCISSOR;
    rows[6].next.fog = 1;
    rows[6].changed = 1u << MADE_UNIFORM;
    rows[7].next.sampler.texture = 3;
    rows[7].next.sampler.mip_linear = 1;
    rows[7].changed = (1u << MADE_TEXTURE) | (1u << MADE_UNIFORM);
    rows[8].next.blend.source_scale = 0.5f; /* read by no draw while the blend is off */
    rows[9].next.blend.constant = 0.5f;
    rows[10].next.lightmapped = 1;
    rows[10].changed = (1u << MADE_TEXTURE) | (1u << MADE_UNIFORM);
    rows[11].next.lightmap.texture = 2; /* read by no draw while the lightmap is off */
    rows[12].next.depth_color = 1;
    rows[12].changed = 1u << MADE_UNIFORM;
    for (size_t i = 0; i < 13; i++) {
        draws[1].pipeline = rows[i].next;
        draw_pass(api, draws, 2);
        CHECK_EQ(g_fake.draws, 2u);
        for (uint32_t kind = 0; kind < MADE_KINDS; kind++) {
            CHECK_EQ(g_fake.made[kind] > one[kind], (rows[i].changed >> kind & 1u) != 0);
        }
    }

    /* the texture alone changes many times, at the frame counts of a second of two weird rates */
    MoTechGpuDraw many[4] = {{base, 0, 3}, {base, 0, 3}, {base, 0, 3}, {base, 0, 3}};
    many[1].pipeline.sampler.texture = many[3].pipeline.sampler.texture = 3;
    static const double rates[] = {WEIRD_HZ_LOW, WEIRD_HZ_HIGH};
    for (size_t r = 0; r < 2; r++) {
        for (uint32_t frame = 0; frame < (uint32_t)rates[r]; frame++) {
            draw_pass(api, many, 4);
            for (uint32_t kind = 0; kind < MADE_KINDS; kind++) {
                CHECK_EQ(g_fake.made[kind], one[kind] + (kind == MADE_TEXTURE ? 3u : 0u));
            }
        }
    }

    /* a lost context ends the old device, and a new one knows none of its state */
    api->forget(api->self);
    motech_gpu_gl_destroy(gl);
    gl = open_device(false);
    api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    draw_pass(api, draws, 1);
    CHECK(memcmp(g_fake.made, one, sizeof one) == 0);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* Changes one thing of a pipeline, or nothing, as n picks. */
static void mutate(MoTechGpuPipeline *p, uint64_t n) {
    uint32_t v = (uint32_t)(n >> 8);
    switch (n % 19) {
    case 0:
        p->depth_test ^= 1u;
        break;
    case 1:
        p->depth_write ^= 1u;
        break;
    case 2:
        p->depth_compare = v % 8;
        break;
    case 3:
        p->blend.enabled ^= 1u;
        break;
    case 4:
        p->blend.source = v % 9;
        break;
    case 5:
        p->blend.destination = v % 9;
        break;
    case 6:
        p->blend.equation = v % 3;
        break;
    case 7:
        p->blend.constant = (float)(v % 5) / 4.0f;
        break;
    case 8:
        p->blend.source_scale = (float)(v % 3 + 1) / 2.0f;
        break;
    case 9:
        p->color_mask = v % 16;
        break;
    case 10:
        p->scissor = (MoTechGpuRect){0, 0, (int32_t)(v % 3), (int32_t)(v / 3 % 3)};
        break;
    case 11:
        p->alpha_test ^= 1u;
        break;
    case 12:
        p->textured ^= 1u;
        break;
    case 13:
        p->sampler.texture = 2 + v % 2;
        break;
    case 14:
        p->sampler.mip_linear ^= 1u;
        break;
    case 15:
        p->lightmapped ^= 1u;
        break;
    case 16:
        p->lightmap.texture = 2 + v % 2;
        break;
    case 17:
        p->depth_color ^= 1u;
        break;
    default:
        break;
    }
}

/* Every draw of a long pass reads what it reads when it is the only draw of a pass. */
static void test_state_follows(void) {
    static MoTechGpuDraw draws[DRAWS_KEPT];
    static State together[DRAWS_KEPT];
    MoTechGlHost h = host();
    for (unsigned surface = 0; surface < WEIRD_SURFACES; surface++) {
        float width = 0.0f;
        float height = 0.0f;
        weird_surface(surface, &width, &height);
        MoTechGpuGl *gl = nullptr;
        g_fake = (Fake){.width = 32, .height = 16, .side = (int32_t)WEIRD_MAX_W};
        CHECK_EQ(motech_gpu_gl_create(&h, &gl, nullptr, 0), MOTECH_OK);
        const MoTechGpuApi *api = motech_gpu_gl_api(gl);
        make_surfaces(api, (int32_t)width, (int32_t)height);
        MoTechGpuPipeline p = textured_pipeline();
        for (size_t i = 0; i < DRAWS_KEPT; i++) {
            mutate(&p, weird_mix(i + (size_t)surface * DRAWS_KEPT));
            draws[i] = (MoTechGpuDraw){p, 0, 3};
        }
        draw_pass(api, draws, DRAWS_KEPT);
        CHECK_EQ(g_fake.draws, (uint32_t)DRAWS_KEPT);
        memcpy(together, g_drawn, sizeof together);
        for (size_t i = 0; i < DRAWS_KEPT; i++) {
            forget_all(); /* nothing left over may count */
            draw_pass(api, &draws[i], 1);
            CHECK(memcmp(&g_drawn[0], &together[i], sizeof(State)) == 0);
        }
        motech_gpu_gl_destroy(gl);
        CHECK_EQ(g_fake.live_objects, 0);
    }
}

/* A pass on a target of the test, 1 or 5, with one draw. */
static MoTechGpuCommand pass_of(uint32_t target, const MoTechGpuDraw *draw, bool clears) {
    return (MoTechGpuCommand){.kind = MOTECH_GPU_PASS,
                              .as.pass = {.color = target,
                                          .depth = target,
                                          .clears_color = clears,
                                          .clears_depth = clears,
                                          .draws = draw,
                                          .draw_count = 1}};
}

/* Some other command, which calls the driver between two passes, as n picks. */
static MoTechGpuCommand other_command(uint32_t n) {
    static const uint32_t texel = 0;
    static uint32_t read;
    switch (n % 4) {
    case 0:
        return (MoTechGpuCommand){
            .kind = MOTECH_GPU_UPLOAD_TEXTURE,
            .as.upload = {.name = 2, .rect = {0, 0, 1, 1}, .pixels = &texel, .pixel_count = 1}};
    case 1:
        return (MoTechGpuCommand){.kind = MOTECH_GPU_COPY_TARGET,
                                  .as.copy = {.target = 1, .texture = 2, .rect = {0, 0, 1, 1}}};
    case 2:
        return (MoTechGpuCommand){.kind = MOTECH_GPU_READBACK,
                                  .as.readback = {.target = 1,
                                                  .rect = {0, 0, 1, 1},
                                                  .pixels = &read,
                                                  .pixel_count = 1,
                                                  .done = done}};
    default: /* a new depth plane, whose name of the driver changes */
        return (MoTechGpuCommand){.kind = MOTECH_GPU_RESIZE_TARGET, .as.target = {6, 5, 5, 1}};
    }
}

/* The draws of passes in one list read what each reads alone, over two targets of two sizes, with
 * clears and other commands between them. */
static void test_state_over_passes(void) {
    static MoTechGpuDraw draws[DRAWS_KEPT];
    static MoTechGpuCommand commands[2 * DRAWS_KEPT];
    static uint32_t targets[DRAWS_KEPT];
    static State together[DRAWS_KEPT];
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    const MoTechGpuCommand more[] = {{.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {5, 2, 3, 1}},
                                     {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {6, 4, 4, 1}}};
    CHECK_EQ(replay(api, more, 2), MOTECH_OK);
    MoTechGpuPipeline p = textured_pipeline();
    size_t count = 0;
    for (size_t i = 0; i < DRAWS_KEPT; i++) {
        const uint64_t n = weird_mix(i);
        mutate(&p, n);
        draws[i] = (MoTechGpuDraw){p, 0, 3};
        targets[i] = n >> 40 & 3u ? 1 : 5; /* most passes keep the target */
        if ((n >> 44 & 7u) == 0) {
            commands[count++] = other_command((uint32_t)(n >> 48));
        }
        commands[count++] = pass_of(targets[i], &draws[i], (n >> 52 & 7u) == 0);
    }
    g_fake.draws = 0;
    CHECK_EQ(replay(api, commands, count), MOTECH_OK);
    CHECK_EQ(g_fake.draws, (uint32_t)DRAWS_KEPT);
    memcpy(together, g_drawn, sizeof together);
    for (size_t i = 0; i < DRAWS_KEPT; i++) {
        const MoTechGpuCommand alone = pass_of(targets[i], &draws[i], false);
        forget_all();
        g_fake.draws = 0;
        CHECK_EQ(replay(api, &alone, 1), MOTECH_OK);
        CHECK(memcmp(&g_drawn[0], &together[i], sizeof(State)) == 0);
    }
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* A pass like the one before costs its draw alone, and one with a scissor of its own view no more
 * than that and the scissor. */
static void test_passes_in_a_row(void) {
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    const MoTechGpuDraw left = {textured_pipeline(), 0, 3};
    MoTechGpuDraw right = left;
    right.pipeline.scissor = (MoTechGpuRect){4, 0, 4, 8};
    MoTechGpuCommand commands[] = {pass_of(1, &left, true), pass_of(1, &left, false),
                                   pass_of(1, &right, false)};
    uint32_t calls[3];
    CHECK_EQ(replay(api, commands, 3), MOTECH_OK); /* the looks go up once */
    for (size_t i = 0; i < 3; i++) {
        const uint32_t before = g_fake.calls;
        CHECK_EQ(replay(api, commands, i + 1), MOTECH_OK);
        calls[i] = g_fake.calls - before;
    }
    CHECK_EQ(calls[1] - calls[0], 1u);
    CHECK_EQ(calls[2] - calls[1], 3u); /* the scissor is turned on and placed */

    /* the title may call the driver between two lists, so a list trusts nothing of the last one */
    for (uint32_t i = 0; i < 2; i++) {
        forget_all();
        g_fake.draws = 0;
        CHECK_EQ(replay(api, commands + 1, 1), MOTECH_OK);
        CHECK(g_drawn[0].frame != 0xabababab && g_drawn[0].program != 0xabababab);
        CHECK(g_drawn[0].array != 0xabababab && g_drawn[0].texture != 0xabababab);
        CHECK_EQ(g_drawn[0].view[2], 8);
    }
    motech_gpu_gl_destroy(gl);
}

/* Names that share their low bits stay apart, also after a row between them has gone. */
static void test_names_with_equal_ends(void) {
    enum { NAMES = 4, STEP = 256 };
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    uint32_t seen[NAMES];
    for (uint32_t i = 0; i < NAMES; i++) {
        const MoTechGpuCommand c = {.kind = MOTECH_GPU_CREATE_TEXTURE,
                                    .as.texture = {7 + i * STEP, 1, 1, 1}};
        CHECK_EQ(replay(api, &c, 1), MOTECH_OK);
    }
    MoTechGpuDraw draw = {textured_pipeline(), 0, 3};
    for (uint32_t round = 0; round < 2; round++) {
        for (uint32_t i = 0; i < NAMES; i++) {
            draw.pipeline.sampler.texture = 7 + i * STEP;
            draw_pass(api, &draw, 1);
            CHECK(round == 0 || seen[i] == g_drawn[0].texture);
            seen[i] = g_drawn[0].texture;
            CHECK(i == 0 || seen[i] != seen[i - 1]);
        }
    }
    const MoTechGpuCommand gone = {.kind = MOTECH_GPU_DESTROY_TEXTURE,
                                   .as.texture = {.texture = 7}};
    CHECK_EQ(replay(api, &gone, 1), MOTECH_OK);
    for (uint32_t i = 1; i < NAMES; i++) {
        draw.pipeline.sampler.texture = 7 + i * STEP;
        draw_pass(api, &draw, 1);
        CHECK_EQ(g_drawn[0].texture, seen[i]);
    }
    draw.pipeline.sampler.texture = 7;
    const MoTechGpuCommand lost = pass_of(1, &draw, false);
    CHECK_EQ(replay(api, &lost, 1), MOTECH_ERR_NOT_FOUND);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* A driver adds the sides of a scissor in 32 bits, so the box it gets lies inside the target. */
static void test_scissor_inside_target(void) {
    static const struct {
        MoTechGpuRect asked;
        int32_t box[4];
    } rows[] = {{{5, 3, INT32_MAX, INT32_MAX}, {5, 3, 3, 5}},
                {{INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX}, {0, 0, 0, 0}},
                {{INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX}, {8, 8, 0, 0}},
                {{-7, 2, INT32_MAX, 3}, {0, 2, 8, 3}},
                {{-2, -1, 5, 5}, {0, 0, 3, 4}}};
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        MoTechGpuDraw draw = {textured_pipeline(), 0, 3};
        draw.pipeline.scissor = rows[i].asked;
        draw_pass(api, &draw, 1);
        CHECK(memcmp(g_drawn[0].box, rows[i].box, sizeof rows[i].box) == 0);
    }
    motech_gpu_gl_destroy(gl);
}

/* The lightmap is the second sampler: unit 1, its own attribute, its own part of the block and
 * no bind while neighbors keep it. */
static void test_lightmap_sampler(void) {
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    CHECK_EQ(g_light_unit, 1);
    CHECK_EQ(g_light_floats, 2);
    CHECK_EQ(g_light_stride, (int32_t)sizeof(MoTechGpuVertex));
    CHECK_EQ(g_light_start, offsetof(MoTechGpuVertex, u2));
    make_surfaces(api, 8, 8);
    MoTechGpuDraw draws[2] = {{textured_pipeline(), 0, 3}, {textured_pipeline(), 0, 3}};
    draws[1].pipeline.lightmapped = 1;
    draws[1].pipeline.lightmap.linear = 1;
    draws[1].pipeline.lightmap.mip_linear = 1;
    draws[1].pipeline.lightmap.lod_bias = 1.25f;
    draw_pass(api, draws, 2);
    CHECK_EQ(g_fake.draws, 2u);
    CHECK_EQ(g_drawn[0].lightmap, 0u);
    CHECK(g_drawn[1].lightmap != 0 && g_drawn[1].lightmap != g_drawn[1].texture);
    /* the block: lod bias and uv scale, then on, unused, linear and the last of three levels */
    constexpr size_t numbers_at = 112;
    constexpr size_t modes_at = 128;
    float numbers[2] = {0};
    int32_t modes[4] = {0};
    memcpy(numbers, g_drawn[1].uniforms + numbers_at, sizeof numbers);
    memcpy(modes, g_drawn[1].uniforms + modes_at, sizeof modes);
    CHECK_EQ(numbers[0], 1.25f);
    CHECK_EQ(numbers[1], 1.0f);
    static const int32_t wanted[4] = {1, 0, 1, 2};
    CHECK(memcmp(modes, wanted, sizeof modes) == 0);
    static const unsigned char off[PLACE_BYTES - numbers_at] = {0};
    CHECK(memcmp(g_drawn[0].uniforms + numbers_at, off, sizeof off) == 0);

    /* albedo times lightmap as a second pass of blend */
    MoTechGpuDraw over = {textured_pipeline(), 0, 3};
    over.pipeline.blend = (MoTechGpuBlend){1,
                                           MOTECH_GPU_BLEND_ADD,
                                           MOTECH_GPU_FACTOR_DESTINATION_COLOR,
                                           MOTECH_GPU_FACTOR_ZERO,
                                           0.0f,
                                           1.0f};
    draw_pass(api, &over, 1);
    constexpr uint32_t destination_color = 0x0306;
    CHECK_EQ(g_drawn[0].source, destination_color);
    CHECK_EQ(g_drawn[0].destination, 0u);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* The flag of the depth as color reaches the block beside the wraps, and a neighbor without it is a
 * call of its own. */
static void test_depth_color_flag(void) {
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    MoTechGpuDraw draws[3] = {
        {textured_pipeline(), 0, 3}, {textured_pipeline(), 3, 3}, {textured_pipeline(), 6, 3}};
    draws[1].pipeline.depth_color = 1;
    draws[2].pipeline.depth_color = 1;
    draw_pass(api, draws, 3);
    CHECK_EQ(g_fake.draws, 2u);
    constexpr size_t flag_at = 88;
    for (size_t i = 0; i < 2; i++) {
        int32_t flag = -1;
        memcpy(&flag, g_drawn[i].uniforms + flag_at, sizeof flag);
        CHECK_EQ(flag, (int32_t)i);
    }
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* The depth of a target shows in another one with one strip, however many draws left it, and leaves
 * the plane unbound. The pass after it sets all of its own state again. */
static void test_show_depth(void) {
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    const MoTechGpuCommand c[2] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {5, 4, 2, 0}},
        {.kind = MOTECH_GPU_SHOW_DEPTH, .as.depth = {5, 1, {0, 0, 8, 8}}}};
    CHECK_EQ(replay(api, c, 1), MOTECH_OK);
    g_fake.draws = 0;
    CHECK_EQ(replay(api, &c[1], 1), MOTECH_OK);
    CHECK_EQ(g_fake.draws, 1u);
    CHECK_EQ(g_fake.last_count, 4);
    CHECK_EQ(g_state.texture, 0u);
    CHECK(g_state.view[2] == 4 && g_state.view[3] == 2);

    const MoTechGpuDraw draw = {textured_pipeline(), 0, 3};
    const MoTechGpuCommand around[3] = {pass_of(1, &draw, false), c[1], pass_of(1, &draw, false)};
    g_fake.draws = 0;
    CHECK_EQ(replay(api, around, 3), MOTECH_OK);
    CHECK_EQ(g_fake.draws, 3u);
    CHECK(memcmp(&g_drawn[0], &g_drawn[2], sizeof(State)) == 0);
    g_fake.error = 0x0505; /* the driver is out of memory */
    CHECK_EQ(replay(api, &c[1], 1), MOTECH_ERR_IO);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* A clear stores the depth that a fragment of the same depth arrives with. */
static void test_cleared_depth(void) {
    static const float values[] = {0.0f, 1e-7f, 0.1f, 0.25f, 0.5f, 1.0f};
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    for (size_t i = 0; i < sizeof values / sizeof values[0]; i++) {
        MoTechGpuCommand c = {
            .kind = MOTECH_GPU_PASS,
            .as.pass = {.color = 1, .depth = 1, .clears_depth = 1, .clear_depth = values[i]}};
        CHECK_EQ(replay(api, &c, 1), MOTECH_OK);
        float clip = values[i] * 2.0f - 1.0f;
        CHECK(g_cleared_depth == clip * 0.5f + 0.5f);
    }
    motech_gpu_gl_destroy(gl);
}

/* A driver error and an incomplete framebuffer stop the list and leak nothing. */
static void test_driver_failures(void) {
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    uint32_t pixel = 0;
    MoTechGpuCommand commands[] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {1, 8, 8, 1}},
        {.kind = MOTECH_GPU_READBACK, .as.readback = {1, {0, 0, 1, 1}, &pixel, 1, done, nullptr}}};
    int32_t before = g_fake.live_objects;
    g_fake.bad_frame = true;
    g_calls = 0;
    CHECK_EQ(replay(api, commands, 2), MOTECH_ERR_IO);
    CHECK_EQ(g_calls, 1);
    CHECK_EQ(g_status, MOTECH_ERR_IO);
    CHECK(strstr(api->error(api->self), "create target at index 0") != nullptr);
    CHECK_EQ(g_fake.live_objects, before);
    g_fake.bad_frame = false;
    g_fake.error = 0x0505;
    CHECK_EQ(replay(api, commands, 2), MOTECH_ERR_IO);
    CHECK(strstr(api->error(api->self), "0x0505") != nullptr);
    CHECK_EQ(g_calls, 2);
    CHECK_EQ(replay(api, commands, 2), MOTECH_OK);
    CHECK_EQ(g_calls, 3);
    CHECK_EQ(g_status, MOTECH_OK);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

static void test_show_and_limits(void) {
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    MoTechGpuLimits limits = {.table = MOTECH_TABLE_HEADER(MoTechGpuLimits)};
    CHECK_EQ(api->limits(api->self, &limits), MOTECH_OK);
    CHECK_EQ(limits.output_side, 48); /* the smaller side of the viewport limit */
    CHECK_EQ(limits.surface_side, 48);
    /* the capture is turned over, since GL counts rows from the bottom */
    uint32_t pixels[3] = {0};
    MoTechGpuReadback capture = {0, {0, 1, 1, 3}, pixels, 3, done, nullptr};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow), .capture = &capture};
    g_calls = 0;
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_calls, 1);
    CHECK_EQ(g_fake.swaps, 1u);
    CHECK_EQ(pixels[0], 0xff000000u | 14u);
    CHECK_EQ(pixels[2], 0xff000000u | 12u);
    /* an output past the limit is refused before any GL call */
    g_fake.width = 49;
    uint32_t calls = g_fake.calls;
    CHECK_EQ(api->show(api->self, &show), MOTECH_ERR_FULL);
    CHECK_EQ(g_fake.calls, calls);
    CHECK_EQ(g_fake.swaps, 1u);
    CHECK_EQ(g_calls, 2);
    CHECK_EQ(g_status, MOTECH_ERR_FULL);
    motech_gpu_gl_destroy(gl);
}

/* Each run sets its own blend, and its quads and triangles go to the driver in one draw. */
static void test_overlay_runs(void) {
    static const uint32_t indices[3] = {0, 1, 2};
    static const MoTechGpuOverlayQuad quad = {.width = 1.0f, .height = 1.0f};
    static const MoTechGpuOverlayVertex corners[3] = {{.x = 0.0f}, {.x = 1.0f}, {.y = 1.0f}};
    const MoTechGpuOverlayRun runs[4] = {
        {.quads = &quad, .quad_count = 1, .blend = MOTECH_GPU_OVERLAY_BLEND_ADDITIVE},
        {.vertices = corners, .vertex_count = 3, .indices = indices, .index_count = 3},
        {.vertices = corners, .vertex_count = 3}, /* nothing to draw */
        {.quads = &quad,
         .quad_count = 1,
         .blend = MOTECH_GPU_OVERLAY_BLEND_ADDITIVE,
         .vertices = corners,
         .vertex_count = 3,
         .indices = indices,
         .index_count = 3}};
    constexpr uint32_t one = 1;
    constexpr uint32_t one_minus_alpha = 0x0303;
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .dest = {0, 0, 4, 4},
                          .design_width = 1,
                          .design_height = 1,
                          .overlay = runs,
                          .overlay_count = 4};
    uint32_t before = g_fake.draws;
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_fake.draws, before + 3);
    CHECK_EQ(g_drawn[before % DRAWS_KEPT].destination, one);
    CHECK_EQ(g_drawn[(before + 1) % DRAWS_KEPT].destination, one_minus_alpha);
    CHECK_EQ(g_drawn[(before + 2) % DRAWS_KEPT].destination, one);
    CHECK_EQ(g_fake.last_count, 9); /* six corners of the quad and three of the triangle */
    motech_gpu_gl_destroy(gl);
}

/* A display 100000 wide on a driver of 16384: refused at full size, shown after the clamp. */
static void test_huge_display(void) {
    g_fake = (Fake){.width = 100000, .height = 56250, .side = 16384};
    MoTechGpuGl *gl = nullptr;
    char error[256] = {0};
    MoTechGlHost h = host();
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, error, sizeof error), MOTECH_OK);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    MoTechGpuLimits limits = {.table = MOTECH_TABLE_HEADER(MoTechGpuLimits)};
    CHECK_EQ(api->limits(api->self, &limits), MOTECH_OK);
    MoTechGpuCommand c = {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {1, 100000, 56250, 1}};
    CHECK_EQ(replay(api, &c, 1), MOTECH_ERR_FULL);
    const MoTechViewportLimit limit = {(uint32_t)limits.surface_side, UINT64_MAX};
    MoTechViewportSize fitted = {0, 0};
    CHECK_EQ(motech_viewport_clamp((MoTechViewportSize){100000, 56250}, limit, &fitted), MOTECH_OK);
    const uint32_t width = fitted.width;
    const uint32_t height = fitted.height;
    c.as.target.width = (int32_t)width;
    c.as.target.height = (int32_t)height;
    CHECK_EQ(replay(api, &c, 1), MOTECH_OK);
    g_fake.width = (int32_t)width;
    g_fake.height = (int32_t)height;
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .target = 1,
                          .source = {0, 0, (int32_t)width, (int32_t)height},
                          .dest = {0, 0, (int32_t)width, (int32_t)height},
                          .brightness = 1.0f};
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_fake.swaps, 1u);
    CHECK(g_fake.draws > 0);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* After forget no GL call is made, not even by the destruction. */
/* A loan makes, changes and deletes no object, and a show reads the texture by its own name. */
static void test_borrowed_target(void) {
    constexpr uint32_t theirs = 9001;
    constexpr uint32_t wrong_kind = 0x0502; /* glBindTexture with a name of another target */
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    MoTechGpuCommand c = {.kind = MOTECH_GPU_BORROW_TARGET};
    c.as.borrow = (MoTechGpuBorrowCommand){
        .target = 1, .width = 8, .height = 6, .bottom_up = 1, .gl_texture = theirs};
    const MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), &c, 1, nullptr, 0};
    int32_t live = g_fake.live_objects;
    g_fake.error = wrong_kind;
    CHECK_EQ(api->replay(api->self, &list), MOTECH_ERR_IO);
    c.as.borrow.object = &live;
    CHECK_EQ(api->replay(api->self, &list), MOTECH_ERR_INVALID);
    c.as.borrow.object = nullptr;
    c.as.borrow.gl_texture = 0;
    CHECK_EQ(api->replay(api->self, &list), MOTECH_ERR_INVALID);
    c.as.borrow.gl_texture = theirs;
    CHECK_EQ(api->replay(api->self, &list), MOTECH_OK);

    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                          .target = 1,
                          .source = {0, 0, 8, 6},
                          .dest = {0, 0, 32, 16},
                          .brightness = 0.5f};
    uint32_t draws = g_fake.draws;
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_fake.draws, draws + 1);
    CHECK_EQ(g_state.texture, theirs);
    CHECK_EQ(g_state.lightmap, theirs);
    CHECK(g_look[0] == 0.5f && g_look[3] == 6.0f); /* the height, since row 0 is the lowest */
    CHECK(g_fake.live_objects == live && g_fake.swaps == 1);

    /* at its own size the picture is copied: the lowest pixel reads its row, and rows go up */
    uint32_t stretched = g_drawn[draws].program;
    show.source = (MoTechGpuRect){1, 2, 5, 3};
    show.dest = (MoTechGpuRect){4, 7, 5, 3};
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_fake.draws, draws + 2);
    CHECK_EQ(g_start[0], -3);
    CHECK_EQ(g_start[1], 11 - (int32_t)g_fake.height);
    CHECK_EQ(g_start[2], 1);
    CHECK_EQ(g_state.texture, theirs);
    CHECK(g_drawn[draws + 1].program != stretched);

    c = (MoTechGpuCommand){.kind = MOTECH_GPU_DESTROY_TARGET, .as.target = {.target = 1}};
    CHECK_EQ(api->replay(api->self, &list), MOTECH_OK);
    CHECK_EQ(g_fake.live_objects, live);
    CHECK_EQ(api->show(api->self, &show), MOTECH_ERR_NOT_FOUND);

    /* a loan that still runs at the end is not deleted either */
    c = (MoTechGpuCommand){.kind = MOTECH_GPU_BORROW_TARGET};
    c.as.borrow =
        (MoTechGpuBorrowCommand){.target = 1, .width = 8, .height = 6, .gl_texture = theirs};
    CHECK_EQ(api->replay(api->self, &list), MOTECH_OK);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

static void test_forget(void) {
    MoTechGpuGl *gl = open_device(true);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    MoTechGpuCommand c = {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {1, 8, 8, 1}};
    CHECK_EQ(replay(api, &c, 1), MOTECH_OK);
    uint32_t calls = g_fake.calls;
    api->forget(api->self);
    CHECK_EQ(replay(api, &c, 1), MOTECH_ERR_IO);
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow)};
    CHECK_EQ(api->show(api->self, &show), MOTECH_ERR_IO);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.calls, calls);
}

/* The time of a show is there one show later, and a context without the timer says so. */
static void test_timer(void) {
    uint64_t ns = 0;
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow)};
    MoTechGpuGl *gl = open_device(true);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    CHECK_EQ(api->gpu_time(api->self, &ns), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(api->gpu_time(api->self, &ns), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(api->gpu_time(api->self, &ns), MOTECH_OK);
    CHECK(ns > 1000u);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
    /* a driver that answers a show later still gives a time, since no slot is reused unread */
    gl = open_device(true);
    api = motech_gpu_gl_api(gl);
    g_fake.late = true;
    for (int i = 0; i < 3; i++) {
        CHECK_EQ(api->gpu_time(api->self, &ns), MOTECH_ERR_NOT_FOUND);
        CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    }
    CHECK_EQ(api->gpu_time(api->self, &ns), MOTECH_OK);
    motech_gpu_gl_destroy(gl);
    gl = open_device(false);
    api = motech_gpu_gl_api(gl);
    CHECK_EQ(api->gpu_time(api->self, &ns), MOTECH_ERR_UNSUPPORTED);
    motech_gpu_gl_destroy(gl);
}

/* A break of the GPU clock voids every picture in flight and none after it. */
static void test_broken_clock(void) {
    uint64_t ns = 0;
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow)};
    MoTechGpuGl *gl = open_device(true);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    g_fake.late = true;
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    g_fake.late = false;
    g_fake.disjoint = true;
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(api->gpu_time(api->self, &ns), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(api->gpu_time(api->self, &ns), MOTECH_OK);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

#if MOTECH_PROFILE

enum { HEARD_MAX = 1024 };
constexpr uint64_t AHEAD = 7000000; /* the clock of the profiler less the one of the GPU */

/* What the profiler heard of the GPU. */
typedef struct Heard {
    const char *names[HEARD_MAX];
    uint64_t starts[HEARD_MAX], times[HEARD_MAX];
    size_t passes;
    size_t wholes;
    uint64_t whole;
} Heard;

static Heard g_heard;

static void hear_site([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site) {
}
static void hear_count([[maybe_unused]] void *self, [[maybe_unused]] uint32_t counter,
                       [[maybe_unused]] uint64_t amount) {
}
static void hear_arena([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site,
                       [[maybe_unused]] uint64_t used, [[maybe_unused]] uint64_t capacity) {
}
static void hear_whole([[maybe_unused]] void *self, uint64_t ns) {
    g_heard.whole = ns;
    g_heard.wholes++;
}
static void hear_frame([[maybe_unused]] void *self) {
}
static void hear_address([[maybe_unused]] void *self, [[maybe_unused]] const void *address) {
}
static void hear_take([[maybe_unused]] void *self, [[maybe_unused]] const MoTechProfileSite *site,
                      [[maybe_unused]] const void *key) {
}
static uint64_t hear_now([[maybe_unused]] void *self) {
    return g_fake.now + AHEAD;
}
static void hear_pass([[maybe_unused]] void *self, const MoTechProfileSite *site, uint64_t start_ns,
                      uint64_t ns) {
    const size_t at = g_heard.passes++ % HEARD_MAX;
    g_heard.names[at] = site->name;
    g_heard.starts[at] = start_ns;
    g_heard.times[at] = ns;
}

static const MoTechProfilerApi g_hearing = {.table = MOTECH_TABLE_HEADER(MoTechProfilerApi),
                                            .zone_begin = hear_site,
                                            .zone_end = hear_site,
                                            .count = hear_count,
                                            .arena = hear_arena,
                                            .gpu_time = hear_whole,
                                            .frame_end = hear_frame,
                                            .stack = hear_address,
                                            .now = hear_now,
                                            .send = hear_address,
                                            .take = hear_take,
                                            .gpu_pass = hear_pass};

/* Every pass and the show reach the profiler, and the time of the picture holds them all. */
static void test_pass_times(void) {
    enum { PASSES = 200 }; /* more than a picture has parts for */
    static MoTechGpuCommand many[PASSES];
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow), .target = 1};
    show.source = (MoTechGpuRect){0, 0, 8, 8};
    show.dest = (MoTechGpuRect){0, 0, 8, 8};
    show.brightness = 1.0f;
    MoTechGpuGl *gl = open_device(true);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    MoTechGpuCommand make = {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {1, 8, 8, 1}};
    for (size_t i = 0; i < PASSES; i++) {
        many[i] = (MoTechGpuCommand){.kind = MOTECH_GPU_PASS};
        many[i].as.pass = (MoTechGpuPassCommand){.color = 1, .clears_color = 1};
    }
    CHECK_EQ(motech_profile_bind(&g_hearing), MOTECH_OK);
    g_heard = (Heard){0};
    CHECK_EQ(replay(api, &make, 1), MOTECH_OK);
    CHECK_EQ(replay(api, many, 2), MOTECH_OK);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_heard.passes, 0u); /* nothing waits for the driver */
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_heard.passes, 3u);
    CHECK_EQ(g_heard.wholes, 1u);
    CHECK_STR(g_heard.names[0], "Pass Draw");
    CHECK_STR(g_heard.names[1], "Pass Draw");
    CHECK_STR(g_heard.names[2], "Picture Show");
    /* the picture began at 0, and a part lies before each pass */
    CHECK_EQ(g_heard.starts[0], AHEAD + 1001);
    CHECK_EQ(g_heard.starts[1], AHEAD + 3003);
    CHECK_EQ(g_heard.times[0], 1001u);
    CHECK(g_heard.times[2] > 1001u); /* the show draws */
    CHECK_EQ(g_heard.starts[2] + g_heard.times[2], AHEAD + g_heard.whole);
    uint64_t ns = 0;
    CHECK_EQ(api->gpu_time(api->self, &ns), MOTECH_OK);
    CHECK_EQ(ns, g_heard.whole);

    /* the passes past the last part are in the time of the picture alone */
    CHECK_EQ(replay(api, many, PASSES), MOTECH_OK);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    g_heard = (Heard){0};
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_heard.passes, 127u);
    CHECK_EQ(g_heard.whole, 256u * 1001u + 10u);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);

    /* the parts of a GPU that draws in tiles overlap, and the time of the picture counts none twice
     */
    gl = open_device(true);
    api = motech_gpu_gl_api(gl);
    CHECK_EQ(replay(api, &make, 1), MOTECH_OK);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    g_fake.tiled = true;
    g_fake.scene = g_fake.now;
    CHECK_EQ(replay(api, many, 2), MOTECH_OK);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    const uint64_t spent = g_fake.now - g_fake.scene;
    g_heard = (Heard){0};
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_heard.passes, 3u);
    CHECK(g_heard.times[0] + g_heard.times[1] + g_heard.times[2] > spent);
    CHECK_EQ(g_heard.whole, spent);
    motech_gpu_gl_destroy(gl);

    /* without moments a pass has its time and no place */
    gl = nullptr;
    char error[256] = {0};
    MoTechGlHost h = host();
    g_fake = (Fake){.width = 32, .height = 16, .timer = true, .no_moments = true};
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, error, sizeof error), MOTECH_OK);
    api = motech_gpu_gl_api(gl);
    show.target = 0;
    g_heard = (Heard){0};
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_heard.passes, 1u);
    CHECK_EQ(g_heard.starts[0], 0u);
    CHECK_EQ(g_heard.times[0], 1001u);

    /* and two in one picture have no name, since one query holds both */
    CHECK_EQ(replay(api, &make, 1), MOTECH_OK);
    CHECK_EQ(replay(api, many, 1), MOTECH_OK);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    g_heard = (Heard){0};
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_heard.passes, 0u);
    CHECK_EQ(g_heard.whole, 1001u);

    /* a picture longer than the time since it began is an error of the driver */
    g_fake.startless = true;
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    g_heard = (Heard){0};
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_heard.passes, 0u);
    CHECK_EQ(g_heard.wholes, 0u);
    CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
    CHECK_EQ(g_heard.passes, 1u);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(motech_profile_unbind(&g_hearing), MOTECH_OK);
}

#endif

/* Bad numbers are refused by the core before the driver sees a call. */
static void test_hostile_input(void) {
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    uint32_t pixel = 0;
    const MoTechGpuReadback capture = {0, {0, 0, 1, 1}, &pixel, 1, done, nullptr};
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow), .capture = &capture};
    uint32_t calls = g_fake.calls;
    static const int32_t sides[] = {0, -1, INT32_MIN};
    for (size_t i = 0; i < sizeof sides / sizeof sides[0]; i++) {
        g_fake.width = sides[i];
        CHECK_EQ(api->show(api->self, &show), MOTECH_ERR_INVALID);
    }
    g_fake.width = INT32_MAX;
    CHECK_EQ(api->show(api->self, &show), MOTECH_ERR_FULL);

    MoTechGpuVertex v[3] = {{.w = 1.0f}, {.w = 1.0f}, {.w = 1.0f}};
    v[2].x = NAN;
    MoTechGpuCommand read = {.kind = MOTECH_GPU_READBACK, .as.readback = capture};
    MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), &read, 1, v, 3};
    g_calls = 0;
    CHECK_EQ(api->replay(api->self, &list), MOTECH_ERR_INVALID);
    CHECK_EQ(g_calls, 1);
    CHECK_EQ(api->replay(api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(api->show(api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(api->limits(api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(api->gpu_time(api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_fake.calls, calls);
    CHECK_EQ(g_fake.swaps, 0u);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* The capture at the far corner of a weird output is turned over by its own height. */
static void test_weird_outputs(void) {
    MoTechGlHost h = host();
    for (unsigned i = 0; i < WEIRD_SURFACES; i++) {
        float w = 0.0f;
        float tall = 0.0f;
        weird_surface(i, &w, &tall);
        const int32_t width = (int32_t)w;
        const int32_t height = (int32_t)tall;
        MoTechGpuGl *gl = nullptr;
        g_fake = (Fake){.width = width, .height = height, .side = (int32_t)WEIRD_MAX_W};
        CHECK_EQ(motech_gpu_gl_create(&h, &gl, nullptr, 0), MOTECH_OK);
        const MoTechGpuApi *api = motech_gpu_gl_api(gl);
        uint32_t pixels[4] = {0};
        const MoTechGpuReadback capture = {0,      {width - 2, height - 2, 2, 2}, pixels, 4, done,
                                           nullptr};
        MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow), .capture = &capture};
        CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
        CHECK_EQ(pixels[0], 0xff000000u | 1u); /* GL counts this row as 1 from the bottom */
        CHECK_EQ(pixels[3], 0xff000000u);
        motech_gpu_gl_destroy(gl);
        CHECK_EQ(g_fake.live_objects, 0);
    }
}

/* A context that reports errors without end hangs nothing: every call still returns. */
static void test_endless_errors(void) {
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow)};
    g_fake.stuck = true;
    CHECK_EQ(api->show(api->self, &show), MOTECH_ERR_IO);
    CHECK(strstr(api->error(api->self), "0x0507") != nullptr);
    CHECK_EQ(g_fake.swaps, 0u);
    motech_gpu_gl_destroy(gl);

    MoTechGlHost h = host();
    char error[64] = {0};
    gl = nullptr;
    g_fake = (Fake){.stuck = true};
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, error, sizeof error), MOTECH_ERR_IO);
    CHECK(gl == nullptr);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* A short error buffer takes what fits and keeps its end. */
static void test_short_error(void) {
    MoTechGlHost h = host();
    MoTechGpuGl *gl = nullptr;
    char error[8];
    g_fake = (Fake){.bad_shader = true};
    memset(error, 'x', sizeof error);
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, error, sizeof error), MOTECH_ERR_IO);
    CHECK_STR(error, "line 1:");
    memset(error, 'x', sizeof error);
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, error, 1), MOTECH_ERR_IO);
    CHECK_STR(error, "");
    CHECK_EQ(error[1], 'x');
}

/* A scene of the title loses its depth, and its samples once they are resolved. */
static void test_end_scene(void) {
    enum : uint32_t { whole = 0x8D40, reads = 0x8CA8, depth = 0x8D00, color = 0x8CE0 };
    MoTechGpuGl *gl = open_device(false);
    g_scene.drops = 0;
    MoTechGlScene scene = {.drawn = 41, .picture = 41, .width = 32, .height = 16};
    g_state.scissor = 1;
    CHECK_EQ(motech_gpu_gl_end_scene(gl, &scene), MOTECH_OK);
    CHECK(g_scene.drops == 1 && g_scene.target == whole && g_scene.count == 1);
    CHECK(g_scene.planes[0] == depth && g_scene.picture == 41);
    CHECK_EQ(g_state.scissor, 0u);
    scene.picture = 42;
    CHECK_EQ(motech_gpu_gl_end_scene(gl, &scene), MOTECH_OK);
    CHECK(g_scene.drops == 2 && g_scene.target == reads && g_scene.count == 2);
    CHECK(g_scene.planes[0] == depth && g_scene.planes[1] == color);
    CHECK(g_scene.drawn == 41 && g_scene.picture == 42);

    MoTechGlScene wrong[] = {scene, scene, scene, scene};
    wrong[0].drawn = 0;
    wrong[1].picture = 0;
    wrong[2].width = 0;
    wrong[3].height = -1;
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        CHECK_EQ(motech_gpu_gl_end_scene(gl, &wrong[i]), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_gpu_gl_end_scene(nullptr, &scene), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gpu_gl_end_scene(gl, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_scene.drops, 2u);
    g_fake.error = 0x0506;
    CHECK_EQ(motech_gpu_gl_end_scene(gl, &scene), MOTECH_ERR_IO);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    api->forget(api->self);
    const uint32_t calls = g_fake.calls;
    CHECK_EQ(motech_gpu_gl_end_scene(gl, &scene), MOTECH_ERR_IO);
    CHECK_EQ(g_fake.calls, calls);
    motech_gpu_gl_destroy(gl);

    /* a 3.3 context has no such call, is made without it and only resolves */
    MoTechGlHost h = host();
    h.profile = MOTECH_GL_CORE_33;
    g_fake = (Fake){.missing = "glInvalidateFramebuffer", .width = 32, .height = 16};
    g_scene.drops = 0;
    CHECK_EQ(motech_gpu_gl_create(&h, &gl, nullptr, 0), MOTECH_OK);
    CHECK_EQ(motech_gpu_gl_end_scene(gl, &scene), MOTECH_OK);
    CHECK_EQ(g_scene.drops, 0u);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* A mesh goes up once. Its draws upload no vertex, share a call where they join and read their own
 * matrix and color. */
static void test_static_mesh(void) {
    static const MoTechGpuVertex corners[4] = {
        {.w = 1}, {.x = 1, .w = 1}, {.y = 1, .w = 1}, {.z = 1, .w = 1}};
    static const uint32_t order[6] = {0, 1, 2, 0, 2, 3};
    static const float colors[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    const int32_t before = g_fake.live_objects;
    MoTechGpuCommand mesh = {.kind = MOTECH_GPU_CREATE_MESH};
    mesh.as.mesh = (MoTechGpuMeshCommand){
        .mesh = 7, .vertices = corners, .indices = order, .vertex_count = 4, .index_count = 6};
    CHECK_EQ(replay(api, &mesh, 1), MOTECH_OK);
    CHECK_EQ(g_fake.live_objects, before + 4);

    MoTechGpuPlacement near = {.mesh = 7,
                               .to_clip = {2, 0, 0, 0, 0, 3, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
                               .color = {0.25f, 1, 1, 1}};
    MoTechGpuPlacement far = near;
    MoTechGpuPipeline p = textured_pipeline();
    p.space = MOTECH_GPU_SPACE_CLIP;
    p.placement = &near;
    MoTechGpuDraw draws[2] = {{p, 0, 3}, {p, 3, 3}};
    g_fake.vertex_uploads = 0;
    draw_pass(api, draws, 2);
    CHECK_EQ(g_fake.draws, 1u);
    CHECK_EQ(g_fake.elements, 1u);
    CHECK_EQ(g_fake.last_count, 6);
    float matrix[16] = {0};
    float tint[4] = {0};
    memcpy(matrix, g_drawn[0].uniforms + PLACE_BYTES, sizeof matrix);
    memcpy(tint, g_drawn[0].uniforms + TINT_BYTES, sizeof tint);
    CHECK(memcmp(matrix, near.to_clip, sizeof matrix) == 0);
    CHECK(memcmp(tint, near.color, sizeof tint) == 0);
    /* the draws ran on the array of the mesh, and the pass left it for that of the lists */
    CHECK(g_state.array != g_drawn[0].array);

    draws[1].pipeline.placement = &far;
    draw_pass(api, draws, 2);
    CHECK_EQ(g_fake.draws, 2u);
    CHECK_EQ(g_fake.element_start, 3u * sizeof(uint32_t));
    /* the two passes uploaded the vertices of their lists and none of the mesh */
    CHECK_EQ(g_fake.vertex_uploads, 2u);

    MoTechGpuCommand recolor = {.kind = MOTECH_GPU_COLOR_MESH};
    recolor.as.mesh =
        (MoTechGpuMeshCommand){.mesh = 7, .first_vertex = 2, .colors = colors, .vertex_count = 2};
    CHECK_EQ(replay(api, &recolor, 1), MOTECH_OK);
    CHECK_EQ(g_fake.sub_start, (ptrdiff_t)(2 * sizeof(float[4])));
    CHECK_EQ(g_fake.sub_bytes, (ptrdiff_t)(2 * sizeof(float[4])));

    MoTechGpuCommand drop = {.kind = MOTECH_GPU_DESTROY_MESH, .as.mesh = {.mesh = 7}};
    CHECK_EQ(replay(api, &drop, 1), MOTECH_OK);
    CHECK_EQ(g_fake.live_objects, before + 1); /* the look of the draws stays */

    g_fake.error = 0x0505; /* the driver is out of memory */
    CHECK_EQ(replay(api, &mesh, 1), MOTECH_ERR_IO);
    CHECK_EQ(g_fake.live_objects, before + 1);
    CHECK_EQ(replay(api, &mesh, 1), MOTECH_OK);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* A skinned draw runs a program of its own and reads its skin from a second block. A rigid draw
 * beside it sets what it always did. */
static void test_skinned_mesh(void) {
    static const MoTechGpuVertex corners[3] = {{.w = 1}, {.x = 1, .w = 1}, {.y = 1, .w = 1}};
    static const MoTechGpuSkinVertex bound[3] = {{{0, 0, 1}, 0}, {{0, 1, 0}, 1}, {{1, 0, 0}, 1}};
    static const uint32_t order[3] = {0, 1, 2};
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    const int32_t before = g_fake.live_objects;
    MoTechGpuCommand mesh = {.kind = MOTECH_GPU_CREATE_MESH};
    mesh.as.mesh = (MoTechGpuMeshCommand){.mesh = 7,
                                          .vertices = corners,
                                          .indices = order,
                                          .vertex_count = 3,
                                          .index_count = 3,
                                          .skin = bound};
    CHECK_EQ(replay(api, &mesh, 1), MOTECH_OK);
    CHECK_EQ(g_fake.live_objects, before + 5);

    MoTechGpuSkin skin = {.bone_count = 2,
                          .light_colors = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}},
                          .ambient = {10, 11, 12},
                          .most = 13};
    for (size_t i = 0; i < 16; i++) {
        skin.bones[1].to_model[i] = (float)i;
    }
    skin.bones[1].directions[2][1] = 14;
    skin.bones[2].to_model[0] = NAN; /* past the count, so it never goes up */
    const MoTechGpuSkin same = skin;
    const MoTechGpuPlacement rigid = {.mesh = 7,
                                      .to_clip = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
                                      .color = {1, 1, 1, 1}};
    MoTechGpuPlacement posed = rigid;
    posed.skin = &skin;
    MoTechGpuPlacement again = rigid;
    again.skin = &same;
    MoTechGpuPipeline p = textured_pipeline();
    p.space = MOTECH_GPU_SPACE_CLIP;
    MoTechGpuDraw draws[4] = {{p, 0, 3}, {p, 0, 3}, {p, 0, 3}, {p, 0, 3}};
    draws[0].pipeline.placement = &rigid;
    draws[1].pipeline.placement = &posed;
    draws[2].pipeline.placement = &again;
    draws[3].pipeline.placement = &rigid;
    g_fake.uniform_uploads = 0;
    draw_pass(api, draws, 4);
    CHECK_EQ(g_fake.draws, 4u);
    /* the look that all four share, and the placements with the skins */
    CHECK_EQ(g_fake.uniform_uploads, 2u);
    CHECK(g_drawn[1].program != g_drawn[0].program);
    CHECK_EQ(g_drawn[2].program, g_drawn[1].program);
    CHECK(memcmp(&g_drawn[0], &g_drawn[3], sizeof g_drawn[0]) == 0);
    CHECK(memcmp(g_drawn[0].uniforms, g_drawn[1].uniforms, BLOCK_BYTES) == 0);
    /* three matrices, nine directions, three colors, then the ambient and the cap */
    CHECK_EQ(g_skin[16 + 7], 7.0f);
    CHECK_EQ(g_skin[32], 0.0f);
    CHECK_EQ(g_skin[48 + 5 * 4 + 1], 14.0f);
    CHECK_EQ(g_skin[84 + 4 + 2], 6.0f);
    CHECK_EQ(g_skin[96], 10.0f);
    CHECK_EQ(g_skin[99], 13.0f);

    /* a skin that changed between two lists goes up anew, and a new look goes up beside it */
    skin.most = 1;
    draws[1].pipeline.one = 0.5f;
    draw_pass(api, draws, 2);
    CHECK_EQ(g_fake.uniform_uploads, 4u);
    CHECK_EQ(g_skin[99], 1.0f);
    CHECK(memcmp(g_drawn[0].uniforms, g_drawn[1].uniforms, BLOCK_BYTES) != 0);
    /* the looks stay, so the next list sends its placements alone */
    draw_pass(api, draws, 2);
    CHECK_EQ(g_fake.uniform_uploads, 5u);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* A list of many views uploads its uniforms in one call, and a further view costs its draws, the
 * ranges that they bind and its scissor. Every draw still reads its own placement and its skin. */
static void test_views_share_uploads(void) {
    enum { VIEWS = 64, THINGS = 2 };
    static const MoTechGpuVertex corners[3] = {{.w = 1}, {.x = 1, .w = 1}, {.y = 1, .w = 1}};
    static const MoTechGpuSkinVertex bound[3] = {{{0, 0, 1}, 0}, {{0, 1, 0}, 0}, {{1, 0, 0}, 0}};
    static const uint32_t order[3] = {0, 1, 2};
    static MoTechGpuPlacement places[VIEWS][THINGS];
    static MoTechGpuDraw draws[VIEWS][THINGS];
    static MoTechGpuCommand passes[VIEWS];
    static MoTechGpuSkin skins[THINGS];
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 48, 48);
    MoTechGpuCommand mesh = {.kind = MOTECH_GPU_CREATE_MESH};
    mesh.as.mesh = (MoTechGpuMeshCommand){.mesh = 7,
                                          .vertices = corners,
                                          .indices = order,
                                          .vertex_count = 3,
                                          .index_count = 3,
                                          .skin = bound};
    CHECK_EQ(replay(api, &mesh, 1), MOTECH_OK);
    for (uint32_t t = 0; t < THINGS; t++) {
        skins[t] = (MoTechGpuSkin){.bone_count = 1, .most = (float)(t + 1)};
    }
    for (uint32_t v = 0; v < VIEWS; v++) {
        for (uint32_t t = 0; t < THINGS; t++) {
            places[v][t] =
                (MoTechGpuPlacement){.mesh = 7, .to_clip = {(float)v, (float)t}, .skin = &skins[t]};
            MoTechGpuPipeline p = textured_pipeline();
            p.space = MOTECH_GPU_SPACE_CLIP;
            p.sampler.linear = t; /* a look for each thing */
            p.scissor = (MoTechGpuRect){(int32_t)(v % 8 * 6), (int32_t)(v / 8 * 6), 6, 6};
            p.placement = &places[v][t];
            draws[v][t] = (MoTechGpuDraw){p, 0, 3};
        }
        passes[v] = pass_of(1, draws[v], false);
        passes[v].as.pass.draw_count = THINGS;
    }
    uint32_t calls[VIEWS + 1] = {0};
    CHECK_EQ(replay(api, passes, VIEWS), MOTECH_OK); /* the looks go up once */
    for (uint32_t count = 1; count <= VIEWS; count *= 4) {
        const uint32_t before = g_fake.calls;
        g_fake.draws = 0;
        g_fake.uniform_uploads = 0;
        CHECK_EQ(replay(api, passes, count), MOTECH_OK);
        calls[count] = g_fake.calls - before;
        CHECK_EQ(g_fake.draws, count * THINGS);
        CHECK_EQ(g_fake.uniform_uploads, 1u);
        for (uint32_t i = 0; i < count * THINGS; i++) {
            float matrix[2] = {0};
            memcpy(matrix, g_drawn[i].uniforms + PLACE_BYTES, sizeof matrix);
            CHECK_EQ(matrix[0], (float)(i / THINGS));
            CHECK_EQ(matrix[1], (float)(i % THINGS));
        }
        CHECK_EQ(g_skin[99], (float)THINGS);
    }
    /* each thing of a view: its look, its placement, its skin and its draw. Then the scissor. */
    CHECK_EQ(calls[4] - calls[1], 3u * (4u * THINGS + 1u));
    CHECK_EQ(calls[64] - calls[16], 48u * (4u * THINGS + 1u));

    /* a refused skin stops the list before its pass, and the array of the mesh is left */
    const uint32_t array = g_state.array;
    skins[1].most = NAN;
    g_fake.draws = 0;
    CHECK_EQ(replay(api, passes, VIEWS), MOTECH_ERR_INVALID);
    CHECK_EQ(g_fake.draws, 0u);
    skins[1].most = 1;
    places[3][1].mesh = 8;
    CHECK_EQ(replay(api, passes, VIEWS), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(g_fake.draws, 3u * THINGS);
    CHECK(g_drawn[0].array != array);
    CHECK_EQ(g_state.array, array);

    /* an error of the driver in a pass is told by the end of the list */
    g_fake.draws = 0;
    g_fake.late_error = 0x0505;
    CHECK_EQ(replay(api, passes, 2), MOTECH_ERR_IO);
    CHECK(strstr(api->error(api->self), "the end of a list at index 2") != nullptr);
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

/* More looks than the device keeps: each draw still reads its own. */
static void test_many_looks(void) {
    enum { LOOKS = 1024 };
    MoTechGpuGl *gl = open_device(false);
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    make_surfaces(api, 8, 8);
    MoTechGpuDraw draw = {textured_pipeline(), 0, 3};
    draw.pipeline.fog = 1;
    for (uint32_t i = 0; i < 2 * LOOKS; i++) {
        draw.pipeline.fog_color[0] = (float)(i % LOOKS);
        draw_pass(api, &draw, 1);
        float fog = -1.0f;
        memcpy(&fog, g_drawn[0].uniforms + 2 * sizeof(float[4]), sizeof fog);
        CHECK_EQ(fog, (float)(i % LOOKS));
    }
    motech_gpu_gl_destroy(gl);
    CHECK_EQ(g_fake.live_objects, 0);
}

int main(void) {
    test_begin();
    test_refused_creation();
    test_merged_draws();
    test_changed_state_only();
    test_lightmap_sampler();
    test_depth_color_flag();
    test_state_follows();
    test_state_over_passes();
    test_passes_in_a_row();
    test_names_with_equal_ends();
    test_scissor_inside_target();
    test_cleared_depth();
    test_show_depth();
    test_driver_failures();
    test_show_and_limits();
    test_overlay_runs();
    test_huge_display();
    test_borrowed_target();
    test_forget();
    test_timer();
    test_broken_clock();
#if MOTECH_PROFILE
    test_pass_times();
#endif
    test_hostile_input();
    test_weird_outputs();
    test_endless_errors();
    test_short_error();
    test_static_mesh();
    test_skinned_mesh();
    test_views_share_uploads();
    test_many_looks();
    test_end_scene();
    drop_uniforms();
    return test_finish();
}
