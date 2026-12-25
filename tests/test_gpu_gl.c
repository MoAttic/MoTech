#include <math.h>

#include "check.h"
#include "motech/gpu.h"
#include "weird.h"

/*
 * The GL device on a fake driver that counts calls and fails on demand. It proves the paths a real
 * driver does not reach at will. gpu_gl_check runs the device on a real one.
 */

/* What the fake driver counts and how it fails. */
typedef struct Fake {
    const char *missing;  /* the function the loader does not find */
    bool bad_shader;      /* every shader fails with a log */
    bool bad_frame;       /* every framebuffer is incomplete */
    uint32_t error;       /* the next answer of glGetError */
    uint32_t next_name;   /* the last object name given out */
    int32_t live_objects; /* created and not deleted */
    uint32_t calls;       /* of any function */
    uint32_t draws;
    int32_t last_count; /* the vertices of the last draw */
    uint32_t swaps;
    int32_t width, height; /* of the output */
    bool timer;
    bool late;         /* a query is ready only after a newer one has begun */
    uint32_t begins;   /* queries begun */
    uint32_t began[2]; /* the number of the last begin of each query */
    int32_t side;      /* every size limit of the driver, or 0 for the usual small ones */
    bool stuck;        /* glGetError never runs out of errors, as on a lost context */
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
static void f_mask(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    f_iiii(r, g, b, a);
}
static void f_depth_mask(uint8_t on) {
    f_u(on);
}
static void f_color(float r, float g, float b, float a) {
    (void)r;
    (void)g;
    (void)b;
    (void)a;
    touch();
}
static void f_clear(uint32_t plane, int32_t index, const float *value) {
    (void)index;
    (void)value;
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
    out[0] = name == disjoint ? 0 : 64;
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
    return (int32_t)strlen(name);
}
static uint32_t f_block(uint32_t program, const char *name) {
    f_u(program);
    return strcmp(name, "Draw") == 0 ? 0 : UINT32_MAX;
}
static void f_uniform_1i(int32_t at, int32_t value) {
    f_iiii(at, value, 0, 0);
}
static void f_uniform_4i(int32_t at, int32_t a, int32_t b, int32_t c, int32_t d) {
    (void)at;
    f_iiii(a, b, c, d);
}
static void f_uniform_4f(int32_t at, float a, float b, float c, float d) {
    (void)at;
    f_color(a, b, c, d);
}
static void f_buffer_data(uint32_t target, ptrdiff_t bytes, const void *data, uint32_t usage) {
    CHECK(bytes > 0 && data != nullptr);
    f_uu(target, usage);
}
static void f_attribute(uint32_t slot, int32_t floats, uint32_t type, uint8_t normal,
                        int32_t stride, const void *start) {
    (void)start;
    f_uuu(slot, type, normal);
    CHECK(floats > 0 && stride > 0);
}
static void f_draw(uint32_t mode, int32_t first, int32_t count) {
    (void)first;
    f_u(mode);
    g_fake.draws++;
    g_fake.last_count = count;
}
static void f_begin_query(uint32_t target, uint32_t query) {
    f_uu(target, query);
    g_fake.began[query % 2] = ++g_fake.begins;
}
static void f_query_ready(uint32_t query, uint32_t name, int32_t *out) {
    f_uu(query, name);
    *out = !g_fake.late || g_fake.began[query % 2] < g_fake.begins ? 1 : 0;
}
static void f_query_time(uint32_t query, uint32_t name, uint64_t *out) {
    f_uu(query, name);
    *out = 1000u + query;
}

/* The functions of the fake by name. */
typedef struct FakeRow {
    const char *name;
    MoTechGlFn fn;
} FakeRow;

#define FAKE(name, function) {name, (MoTechGlFn)(function)}

static const FakeRow g_rows[] = {FAKE("glEnable", f_u),
                                 FAKE("glDisable", f_u),
                                 FAKE("glViewport", f_iiii),
                                 FAKE("glScissor", f_iiii),
                                 FAKE("glColorMask", f_mask),
                                 FAKE("glDepthMask", f_depth_mask),
                                 FAKE("glDepthFunc", f_u),
                                 FAKE("glBlendEquationSeparate", f_uu),
                                 FAKE("glBlendFuncSeparate", f_uuuu),
                                 FAKE("glBlendColor", f_color),
                                 FAKE("glClear", f_u),
                                 FAKE("glClearColor", f_color),
                                 FAKE("glClearBufferfv", f_clear),
                                 FAKE("glGetError", f_get_error),
                                 FAKE("glGetIntegerv", f_get_integer),
                                 FAKE("glGetString", f_get_string),
                                 FAKE("glGenTextures", f_gen),
                                 FAKE("glDeleteTextures", f_delete),
                                 FAKE("glBindTexture", f_uu),
                                 FAKE("glActiveTexture", f_u),
                                 FAKE("glTexImage2D", f_tex_image),
                                 FAKE("glTexSubImage2D", f_tex_image),
                                 FAKE("glTexParameteri", f_tex_parameter),
                                 FAKE("glPixelStorei", f_pixel_store),
                                 FAKE("glCopyTexSubImage2D", f_copy),
                                 FAKE("glGenFramebuffers", f_gen),
                                 FAKE("glDeleteFramebuffers", f_delete),
                                 FAKE("glBindFramebuffer", f_uu),
                                 FAKE("glFramebufferTexture2D", f_attach),
                                 FAKE("glCheckFramebufferStatus", f_frame_status),
                                 FAKE("glBlitFramebuffer", f_blit),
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
                                 FAKE("glUseProgram", f_u),
                                 FAKE("glGetUniformLocation", f_location),
                                 FAKE("glUniform1i", f_uniform_1i),
                                 FAKE("glUniform4i", f_uniform_4i),
                                 FAKE("glUniform4f", f_uniform_4f),
                                 FAKE("glGetUniformBlockIndex", f_block),
                                 FAKE("glUniformBlockBinding", f_uuu),
                                 FAKE("glBindBufferBase", f_uuu),
                                 FAKE("glGenBuffers", f_gen),
                                 FAKE("glDeleteBuffers", f_delete),
                                 FAKE("glBindBuffer", f_uu),
                                 FAKE("glBufferData", f_buffer_data),
                                 FAKE("glGenVertexArrays", f_gen),
                                 FAKE("glDeleteVertexArrays", f_delete),
                                 FAKE("glBindVertexArray", f_u),
                                 FAKE("glEnableVertexAttribArray", f_u),
                                 FAKE("glVertexAttribPointer", f_attribute),
                                 FAKE("glDrawArrays", f_draw),
                                 FAKE("glGenQueriesEXT", f_gen),
                                 FAKE("glDeleteQueriesEXT", f_delete),
                                 FAKE("glBeginQueryEXT", f_begin_query),
                                 FAKE("glEndQueryEXT", f_u),
                                 FAKE("glGetQueryObjectivEXT", f_query_ready),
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
        bool optional = strstr(g_rows[i].name, "EXT") != nullptr;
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

/* After forget no GL call is made, not even by the destruction. */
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

int main(void) {
    test_begin();
    test_refused_creation();
    test_merged_draws();
    test_driver_failures();
    test_show_and_limits();
    test_forget();
    test_timer();
    test_hostile_input();
    test_weird_outputs();
    test_endless_errors();
    test_short_error();
    return test_finish();
}
