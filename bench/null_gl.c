#include "null_gl.h"

#include <string.h>

/** The values of the GL headers that an answer depends on. */
constexpr uint32_t MAX_VIEWPORT_DIMS = 0x0D3A;
constexpr uint32_t FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr uint32_t UNIFORM_ALIGNMENT = 0x8A34;
constexpr int32_t SIDE_MOST = 4096;
constexpr int32_t ALIGNMENT_MOST = 256; /* the largest that a driver may ask for */

static NullGlCounts g_counts;
static uint32_t g_names; /* the last object name given out */

static void count(void) {
    g_counts.calls++;
}
static void count_state(void) {
    g_counts.state_changes++;
    count();
}

/* State that a draw reads. */
static void state_u(uint32_t) {
    count_state();
}
static void state_uu(uint32_t, uint32_t) {
    count_state();
}
static void state_uuuu(uint32_t, uint32_t, uint32_t, uint32_t) {
    count_state();
}
static void state_iiii(int32_t, int32_t, int32_t, int32_t) {
    count_state();
}
static void state_ffff(float, float, float, float) {
    count_state();
}
static void state_b(uint8_t) {
    count_state();
}
static void state_bbbb(uint8_t, uint8_t, uint8_t, uint8_t) {
    count_state();
}

/* Every other call. */
static void call_u(uint32_t) {
    count();
}
static void call_uu(uint32_t, uint32_t) {
    count();
}
static void call_uuu(uint32_t, uint32_t, uint32_t) {
    count();
}
static void call_ui(uint32_t, int32_t) {
    count();
}
static void call_uui(uint32_t, uint32_t, int32_t) {
    count();
}
static void call_ffff(float, float, float, float) {
    count();
}
static void call_iiii(int32_t, int32_t, int32_t, int32_t) {
    count();
}
static void clear_buffer(uint32_t, int32_t, const float *) {
    count();
}
static void bind_texture(uint32_t, uint32_t) {
    g_counts.texture_binds++;
    count();
}
static void tex_image(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t,
                      const void *) {
    count();
}
static void copy_texture(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) {
    count();
}
static void attach_texture(uint32_t, uint32_t, uint32_t, uint32_t, int32_t) {
    count();
}
static void blit(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, uint32_t,
                 uint32_t) {
    count();
}
static void invalidate(uint32_t, int32_t, const uint32_t *) {
    count();
}
static void read_pixels(int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t, void *) {
    count();
}
static void shader_source(uint32_t, int32_t, const char *const *, const int32_t *) {
    count();
}
static void uniform_1i(int32_t, int32_t) {
    count();
}
static void uniform_4i(int32_t, int32_t, int32_t, int32_t, int32_t) {
    count();
}
static void uniform_4f(int32_t, float, float, float, float) {
    count();
}
static void attribute(uint32_t, int32_t, uint32_t, uint8_t, int32_t, const void *) {
    count();
}
static void buffer_data(uint32_t, ptrdiff_t bytes, const void *, uint32_t) {
    g_counts.uploads++;
    g_counts.buffer_bytes += (uint64_t)bytes;
    count();
}
static void buffer_sub_data(uint32_t, ptrdiff_t, ptrdiff_t bytes, const void *) {
    g_counts.uploads++;
    g_counts.buffer_bytes += (uint64_t)bytes;
    count();
}
static void bind_range(uint32_t, uint32_t, uint32_t, ptrdiff_t, ptrdiff_t) {
    count();
}
static void draw_elements(uint32_t, int32_t vertices, uint32_t, const void *) {
    g_counts.draws++;
    g_counts.vertices += (uint64_t)vertices;
    count();
}
static void draw_arrays(uint32_t, int32_t, int32_t vertices) {
    g_counts.draws++;
    g_counts.vertices += (uint64_t)vertices;
    count();
}

/* Calls with an answer. */
static uint32_t get_error(void) {
    count();
    return 0;
}
static void get_integer(uint32_t name, int32_t *out) {
    count();
    out[0] = name == UNIFORM_ALIGNMENT ? ALIGNMENT_MOST : SIDE_MOST;
    if (name == MAX_VIEWPORT_DIMS) {
        out[1] = SIDE_MOST;
    }
}
static const uint8_t *get_string(uint32_t) {
    static const uint8_t none[] = "";
    count();
    return none;
}
static void make_names(int32_t size, uint32_t *names) {
    count();
    for (int32_t i = 0; i < size; i++) {
        names[i] = ++g_names;
    }
}
static void delete_names(int32_t, const uint32_t *) {
    count();
}
static uint32_t frame_status(uint32_t) {
    count();
    return FRAMEBUFFER_COMPLETE;
}
static uint32_t create_program(void) {
    count();
    return ++g_names;
}
static uint32_t create_shader(uint32_t) {
    return create_program();
}
static void get_status(uint32_t, uint32_t, int32_t *out) {
    count();
    *out = 1;
}
static void get_log(uint32_t, int32_t, int32_t *, char *out) {
    count();
    out[0] = 0;
}
static int32_t get_location(uint32_t, const char *) {
    count();
    return 1;
}
static uint32_t get_block(uint32_t, const char *) {
    count();
    return 0;
}

/** A function of the driver by its name. */
typedef struct NullGlRow {
    const char *name;
    MoTechGlFn fn;
} NullGlRow;

#define ROW(name, function) {name, (MoTechGlFn)(function)}

static const NullGlRow ROWS[] = {ROW("glEnable", state_u),
                                 ROW("glDisable", state_u),
                                 ROW("glScissor", state_iiii),
                                 ROW("glColorMask", state_bbbb),
                                 ROW("glDepthMask", state_b),
                                 ROW("glDepthFunc", state_u),
                                 ROW("glBlendEquationSeparate", state_uu),
                                 ROW("glBlendFuncSeparate", state_uuuu),
                                 ROW("glBlendColor", state_ffff),
                                 ROW("glUseProgram", state_u),
                                 ROW("glBindVertexArray", state_u),
                                 ROW("glViewport", call_iiii),
                                 ROW("glClear", call_u),
                                 ROW("glClearColor", call_ffff),
                                 ROW("glClearBufferfv", clear_buffer),
                                 ROW("glGetError", get_error),
                                 ROW("glGetIntegerv", get_integer),
                                 ROW("glGetString", get_string),
                                 ROW("glGenTextures", make_names),
                                 ROW("glDeleteTextures", delete_names),
                                 ROW("glBindTexture", bind_texture),
                                 ROW("glActiveTexture", call_u),
                                 ROW("glTexImage2D", tex_image),
                                 ROW("glTexSubImage2D", tex_image),
                                 ROW("glTexParameteri", call_uui),
                                 ROW("glPixelStorei", call_ui),
                                 ROW("glCopyTexSubImage2D", copy_texture),
                                 ROW("glGenFramebuffers", make_names),
                                 ROW("glDeleteFramebuffers", delete_names),
                                 ROW("glBindFramebuffer", call_uu),
                                 ROW("glFramebufferTexture2D", attach_texture),
                                 ROW("glCheckFramebufferStatus", frame_status),
                                 ROW("glBlitFramebuffer", blit),
                                 ROW("glInvalidateFramebuffer", invalidate),
                                 ROW("glReadPixels", read_pixels),
                                 ROW("glCreateShader", create_shader),
                                 ROW("glShaderSource", shader_source),
                                 ROW("glCompileShader", call_u),
                                 ROW("glGetShaderiv", get_status),
                                 ROW("glGetShaderInfoLog", get_log),
                                 ROW("glDeleteShader", call_u),
                                 ROW("glCreateProgram", create_program),
                                 ROW("glAttachShader", call_uu),
                                 ROW("glLinkProgram", call_u),
                                 ROW("glGetProgramiv", get_status),
                                 ROW("glGetProgramInfoLog", get_log),
                                 ROW("glDeleteProgram", call_u),
                                 ROW("glGetUniformLocation", get_location),
                                 ROW("glUniform1i", uniform_1i),
                                 ROW("glUniform4i", uniform_4i),
                                 ROW("glUniform4f", uniform_4f),
                                 ROW("glGetUniformBlockIndex", get_block),
                                 ROW("glUniformBlockBinding", call_uuu),
                                 ROW("glBindBufferBase", call_uuu),
                                 ROW("glBindBufferRange", bind_range),
                                 ROW("glGenBuffers", make_names),
                                 ROW("glDeleteBuffers", delete_names),
                                 ROW("glBindBuffer", call_uu),
                                 ROW("glBufferData", buffer_data),
                                 ROW("glBufferSubData", buffer_sub_data),
                                 ROW("glGenVertexArrays", make_names),
                                 ROW("glDeleteVertexArrays", delete_names),
                                 ROW("glEnableVertexAttribArray", call_u),
                                 ROW("glVertexAttribPointer", attribute),
                                 ROW("glDrawArrays", draw_arrays),
                                 ROW("glDrawElements", draw_elements)};

/** Finds a function. The driver has no timer, so the device is told that those are missing. */
static MoTechGlFn load(void *, const char *name) {
    for (size_t i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++) {
        if (strcmp(name, ROWS[i].name) == 0) {
            return ROWS[i].fn;
        }
    }
    return nullptr;
}

static void output_size(void *, int32_t *width, int32_t *height) {
    *width = NULL_GL_WIDTH;
    *height = NULL_GL_HEIGHT;
}

static void swap(void *) {
    count();
}

MoTechGlHost null_gl_host(uint32_t profile) {
    return (MoTechGlHost){.table = MOTECH_TABLE_HEADER(MoTechGlHost),
                          .self = &g_counts,
                          .profile = profile,
                          .load = load,
                          .output_size = output_size,
                          .swap = swap};
}

void null_gl_reset(void) {
    g_counts = (NullGlCounts){0};
}

NullGlCounts null_gl_counts(void) {
    return g_counts;
}
