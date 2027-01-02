#ifndef MOTECH_GPU_GL_API_H
#define MOTECH_GPU_GL_API_H

#include "motech/gpu.h"
#include "motech/profiler.h"

/*
 * The private GL function table and the constants the device names. No system GL header is
 * included. The build defines MOTECH_GL_CALL as the calling convention of the driver, which is not
 * the default one on 32 bit Windows.
 */

#ifndef MOTECH_GL_CALL
#error "the build must define MOTECH_GL_CALL, empty where the driver uses the default convention"
#endif

/** The functions of one context. Each member has the name of its GL function in lower case. */
typedef struct MoTechGlFns {
    void(MOTECH_GL_CALL *enable)(uint32_t);
    void(MOTECH_GL_CALL *disable)(uint32_t);
    void(MOTECH_GL_CALL *viewport)(int32_t, int32_t, int32_t, int32_t);
    void(MOTECH_GL_CALL *scissor)(int32_t, int32_t, int32_t, int32_t);
    void(MOTECH_GL_CALL *color_mask)(uint8_t, uint8_t, uint8_t, uint8_t);
    void(MOTECH_GL_CALL *depth_mask)(uint8_t);
    void(MOTECH_GL_CALL *depth_func)(uint32_t);
    void(MOTECH_GL_CALL *blend_equation_separate)(uint32_t, uint32_t);
    void(MOTECH_GL_CALL *blend_func_separate)(uint32_t, uint32_t, uint32_t, uint32_t);
    void(MOTECH_GL_CALL *blend_color)(float, float, float, float);
    void(MOTECH_GL_CALL *clear)(uint32_t);
    void(MOTECH_GL_CALL *clear_color)(float, float, float, float);
    void(MOTECH_GL_CALL *clear_buffer_fv)(uint32_t, int32_t, const float *);
    uint32_t(MOTECH_GL_CALL *get_error)(void);
    void(MOTECH_GL_CALL *get_integer_v)(uint32_t, int32_t *);
    const uint8_t *(MOTECH_GL_CALL *get_string)(uint32_t);
    void(MOTECH_GL_CALL *gen_textures)(int32_t, uint32_t *);
    void(MOTECH_GL_CALL *delete_textures)(int32_t, const uint32_t *);
    void(MOTECH_GL_CALL *bind_texture)(uint32_t, uint32_t);
    void(MOTECH_GL_CALL *active_texture)(uint32_t);
    void(MOTECH_GL_CALL *tex_image_2d)(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t,
                                       uint32_t, uint32_t, const void *);
    void(MOTECH_GL_CALL *tex_sub_image_2d)(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t,
                                           uint32_t, uint32_t, const void *);
    void(MOTECH_GL_CALL *tex_parameter_i)(uint32_t, uint32_t, int32_t);
    void(MOTECH_GL_CALL *pixel_store_i)(uint32_t, int32_t);
    void(MOTECH_GL_CALL *copy_tex_sub_image_2d)(uint32_t, int32_t, int32_t, int32_t, int32_t,
                                                int32_t, int32_t, int32_t);
    void(MOTECH_GL_CALL *gen_framebuffers)(int32_t, uint32_t *);
    void(MOTECH_GL_CALL *delete_framebuffers)(int32_t, const uint32_t *);
    void(MOTECH_GL_CALL *bind_framebuffer)(uint32_t, uint32_t);
    void(MOTECH_GL_CALL *framebuffer_texture_2d)(uint32_t, uint32_t, uint32_t, uint32_t, int32_t);
    uint32_t(MOTECH_GL_CALL *check_framebuffer_status)(uint32_t);
    void(MOTECH_GL_CALL *blit_framebuffer)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t,
                                           int32_t, int32_t, uint32_t, uint32_t);
    /* nullptr on OpenGL 3.3 core, which does not have it */
    void(MOTECH_GL_CALL *invalidate_framebuffer)(uint32_t, int32_t, const uint32_t *);
    void(MOTECH_GL_CALL *read_pixels)(int32_t, int32_t, int32_t, int32_t, uint32_t, uint32_t,
                                      void *);
    uint32_t(MOTECH_GL_CALL *create_shader)(uint32_t);
    void(MOTECH_GL_CALL *shader_source)(uint32_t, int32_t, const char *const *, const int32_t *);
    void(MOTECH_GL_CALL *compile_shader)(uint32_t);
    void(MOTECH_GL_CALL *get_shader_iv)(uint32_t, uint32_t, int32_t *);
    void(MOTECH_GL_CALL *get_shader_info_log)(uint32_t, int32_t, int32_t *, char *);
    void(MOTECH_GL_CALL *delete_shader)(uint32_t);
    uint32_t(MOTECH_GL_CALL *create_program)(void);
    void(MOTECH_GL_CALL *attach_shader)(uint32_t, uint32_t);
    void(MOTECH_GL_CALL *link_program)(uint32_t);
    void(MOTECH_GL_CALL *get_program_iv)(uint32_t, uint32_t, int32_t *);
    void(MOTECH_GL_CALL *get_program_info_log)(uint32_t, int32_t, int32_t *, char *);
    void(MOTECH_GL_CALL *delete_program)(uint32_t);
    void(MOTECH_GL_CALL *use_program)(uint32_t);
    int32_t(MOTECH_GL_CALL *get_uniform_location)(uint32_t, const char *);
    void(MOTECH_GL_CALL *uniform_1i)(int32_t, int32_t);
    void(MOTECH_GL_CALL *uniform_4i)(int32_t, int32_t, int32_t, int32_t, int32_t);
    void(MOTECH_GL_CALL *uniform_4f)(int32_t, float, float, float, float);
    uint32_t(MOTECH_GL_CALL *get_uniform_block_index)(uint32_t, const char *);
    void(MOTECH_GL_CALL *uniform_block_binding)(uint32_t, uint32_t, uint32_t);
    void(MOTECH_GL_CALL *bind_buffer_base)(uint32_t, uint32_t, uint32_t);
    void(MOTECH_GL_CALL *bind_buffer_range)(uint32_t, uint32_t, uint32_t, ptrdiff_t, ptrdiff_t);
    void(MOTECH_GL_CALL *gen_buffers)(int32_t, uint32_t *);
    void(MOTECH_GL_CALL *delete_buffers)(int32_t, const uint32_t *);
    void(MOTECH_GL_CALL *bind_buffer)(uint32_t, uint32_t);
    void(MOTECH_GL_CALL *buffer_data)(uint32_t, ptrdiff_t, const void *, uint32_t);
    void(MOTECH_GL_CALL *gen_vertex_arrays)(int32_t, uint32_t *);
    void(MOTECH_GL_CALL *delete_vertex_arrays)(int32_t, const uint32_t *);
    void(MOTECH_GL_CALL *bind_vertex_array)(uint32_t);
    void(MOTECH_GL_CALL *enable_vertex_attrib_array)(uint32_t);
    void(MOTECH_GL_CALL *vertex_attrib_pointer)(uint32_t, int32_t, uint32_t, uint8_t, int32_t,
                                                const void *);
    void(MOTECH_GL_CALL *draw_arrays)(uint32_t, int32_t, int32_t);
    void(MOTECH_GL_CALL *draw_elements)(uint32_t, int32_t, uint32_t, const void *);
    void(MOTECH_GL_CALL *buffer_sub_data)(uint32_t, ptrdiff_t, ptrdiff_t, const void *);
    /* The timer, which some contexts lack. */
    void(MOTECH_GL_CALL *gen_queries)(int32_t, uint32_t *);
    void(MOTECH_GL_CALL *delete_queries)(int32_t, const uint32_t *);
    void(MOTECH_GL_CALL *begin_query)(uint32_t, uint32_t);
    void(MOTECH_GL_CALL *end_query)(uint32_t);
    void(MOTECH_GL_CALL *get_query_object_iv)(uint32_t, uint32_t, int32_t *);
    void(MOTECH_GL_CALL *get_query_object_ui64v)(uint32_t, uint32_t, uint64_t *);
    /* The moments, which a profile build alone asks for and some contexts lack. */
    void(MOTECH_GL_CALL *query_counter)(uint32_t, uint32_t);
    void(MOTECH_GL_CALL *get_query_iv)(uint32_t, uint32_t, int32_t *);
    void(MOTECH_GL_CALL *get_integer_64v)(uint32_t, int64_t *);
} MoTechGlFns;

/** Checks the table of a host, its callbacks and its profile. */
int motech_gl_check_host(const MoTechGlHost *host);
/** Fills the table from the loader of a host and returns nullptr, or the first missing name. */
const char *motech_gl_load(MoTechGlFns *fns, const MoTechGlHost *host);
/** Loads the timer functions and tells whether the context has the timer. */
bool motech_gl_load_timer(MoTechGlFns *fns, const MoTechGlHost *host);
#if MOTECH_PROFILE
/** Loads what tells a moment on the clock of the GPU, and tells whether a context with the timer
 * has such a clock. */
bool motech_gl_load_moments(MoTechGlFns *fns, const MoTechGlHost *host);
#endif

/** The programs of the device. */
typedef enum MoTechGlProgram : uint32_t {
    MOTECH_GL_PROGRAM_DRAW = 0,
    MOTECH_GL_PROGRAM_SHOW,
    MOTECH_GL_PROGRAM_COPY,
    MOTECH_GL_PROGRAM_OVERLAY,
    MOTECH_GL_PROGRAM_DEPTH,
    MOTECH_GL_PROGRAM_SKINNED,
    MOTECH_GL_PROGRAMS
} MoTechGlProgram;

/** The binding points of the uniform blocks. */
enum { MOTECH_GL_POINT_DRAW = 0, MOTECH_GL_POINT_SKIN, MOTECH_GL_POINT_PLACE };

/** Points the samplers and the blocks of a built draw program and leaves it in use. False for one
 * without its blocks. */
bool motech_gl_point_draw(const MoTechGlFns *fns, uint32_t program, bool skinned);
/** Builds a program, or returns 0 and writes the log of the driver. */
uint32_t motech_gl_build(const MoTechGlFns *fns, uint32_t profile, MoTechGlProgram program,
                         char *log, size_t log_bytes);

/** Values of the GL headers, under their own names. */
enum MoTechGlValue : uint32_t {
    GLV_NO_ERROR = 0,
    GLV_ZERO = 0,
    GLV_ONE = 1,
    GLV_TRIANGLES = 0x0004,
    GLV_TRIANGLE_STRIP = 0x0005,
    GLV_DEPTH_BUFFER_BIT = 0x0100,
    GLV_NEVER = 0x0200,
    GLV_LESS = 0x0201,
    GLV_EQUAL = 0x0202,
    GLV_LEQUAL = 0x0203,
    GLV_GREATER = 0x0204,
    GLV_NOTEQUAL = 0x0205,
    GLV_GEQUAL = 0x0206,
    GLV_ALWAYS = 0x0207,
    GLV_SRC_ALPHA = 0x0302,
    GLV_ONE_MINUS_SRC_ALPHA = 0x0303,
    GLV_DST_ALPHA = 0x0304,
    GLV_DST_COLOR = 0x0306,
    GLV_ONE_MINUS_DST_ALPHA = 0x0305,
    GLV_DEPTH_TEST = 0x0B71,
    GLV_DITHER = 0x0BD0,
    GLV_BLEND = 0x0BE2,
    GLV_SCISSOR_TEST = 0x0C11,
    GLV_UNPACK_ALIGNMENT = 0x0CF5,
    GLV_PACK_ALIGNMENT = 0x0D05,
    GLV_MAX_TEXTURE_SIZE = 0x0D33,
    GLV_MAX_VIEWPORT_DIMS = 0x0D3A,
    GLV_TEXTURE_2D = 0x0DE1,
    GLV_UNSIGNED_BYTE = 0x1401,
    GLV_UNSIGNED_INT = 0x1405,
    GLV_FLOAT = 0x1406,
    GLV_COLOR = 0x1800,
    GLV_DEPTH = 0x1801,
    GLV_DEPTH_COMPONENT = 0x1902,
    GLV_RGBA = 0x1908,
    GLV_EXTENSIONS = 0x1F03,
    GLV_NEAREST = 0x2600,
    GLV_TEXTURE_MAG_FILTER = 0x2800,
    GLV_TEXTURE_MIN_FILTER = 0x2801,
    GLV_TEXTURE_WRAP_S = 0x2802,
    GLV_TEXTURE_WRAP_T = 0x2803,
    GLV_COLOR_BUFFER_BIT = 0x4000,
    GLV_CONSTANT_COLOR = 0x8001,
    GLV_ONE_MINUS_CONSTANT_COLOR = 0x8002,
    GLV_FUNC_ADD = 0x8006,
    GLV_FUNC_SUBTRACT = 0x800A,
    GLV_FUNC_REVERSE_SUBTRACT = 0x800B,
    GLV_RGBA8 = 0x8058,
    GLV_CLAMP_TO_EDGE = 0x812F,
    GLV_TEXTURE_MAX_LEVEL = 0x813D,
    GLV_TEXTURE0 = 0x84C0,
    GLV_QUERY_COUNTER_BITS = 0x8864,
    GLV_QUERY_RESULT = 0x8866,
    GLV_QUERY_RESULT_AVAILABLE = 0x8867,
    GLV_ARRAY_BUFFER = 0x8892,
    GLV_ELEMENT_ARRAY_BUFFER = 0x8893,
    GLV_TIME_ELAPSED = 0x88BF,
    GLV_STREAM_DRAW = 0x88E0,
    GLV_STATIC_DRAW = 0x88E4,
    GLV_UNIFORM_BUFFER = 0x8A11,
    GLV_UNIFORM_BUFFER_OFFSET_ALIGNMENT = 0x8A34,
    GLV_FRAGMENT_SHADER = 0x8B30,
    GLV_VERTEX_SHADER = 0x8B31,
    GLV_COMPILE_STATUS = 0x8B81,
    GLV_LINK_STATUS = 0x8B82,
    GLV_READ_FRAMEBUFFER = 0x8CA8,
    GLV_DRAW_FRAMEBUFFER = 0x8CA9,
    GLV_DEPTH_COMPONENT32F = 0x8CAC,
    GLV_FRAMEBUFFER_COMPLETE = 0x8CD5,
    GLV_COLOR_ATTACHMENT0 = 0x8CE0,
    GLV_DEPTH_ATTACHMENT = 0x8D00,
    GLV_FRAMEBUFFER = 0x8D40,
    GLV_TIMESTAMP = 0x8E28,
    GLV_GPU_DISJOINT = 0x8FBB,
    GLV_INVALID_INDEX = 0xFFFFFFFFu
};

#endif
