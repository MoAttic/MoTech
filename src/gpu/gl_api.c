#include "gl_api.h"

#include <string.h>

/**
 * @module Loads the GL functions of a context through the loader of the host. The host MUST supply
 * every function of its profile but those of the timer.
 */

/* Loads the GL functions into their typed members by name and offset. */

/** The longest function name with its suffix and its end. */
enum { NAME_BYTES = 48 };

/** One function and the member that holds it. */
typedef struct Row {
    const char *name;
    size_t offset;
} Row;

static_assert(sizeof(MoTechGlFn) == sizeof(((MoTechGlFns *)nullptr)->enable),
              "every function pointer has one size");

/** The functions both profiles have. */
static const Row REQUIRED[] = {
    {"glEnable", offsetof(MoTechGlFns, enable)},
    {"glDisable", offsetof(MoTechGlFns, disable)},
    {"glViewport", offsetof(MoTechGlFns, viewport)},
    {"glScissor", offsetof(MoTechGlFns, scissor)},
    {"glColorMask", offsetof(MoTechGlFns, color_mask)},
    {"glDepthMask", offsetof(MoTechGlFns, depth_mask)},
    {"glDepthFunc", offsetof(MoTechGlFns, depth_func)},
    {"glBlendEquationSeparate", offsetof(MoTechGlFns, blend_equation_separate)},
    {"glBlendFuncSeparate", offsetof(MoTechGlFns, blend_func_separate)},
    {"glBlendColor", offsetof(MoTechGlFns, blend_color)},
    {"glClear", offsetof(MoTechGlFns, clear)},
    {"glClearColor", offsetof(MoTechGlFns, clear_color)},
    {"glClearBufferfv", offsetof(MoTechGlFns, clear_buffer_fv)},
    {"glGetError", offsetof(MoTechGlFns, get_error)},
    {"glGetIntegerv", offsetof(MoTechGlFns, get_integer_v)},
    {"glGetString", offsetof(MoTechGlFns, get_string)},
    {"glGenTextures", offsetof(MoTechGlFns, gen_textures)},
    {"glDeleteTextures", offsetof(MoTechGlFns, delete_textures)},
    {"glBindTexture", offsetof(MoTechGlFns, bind_texture)},
    {"glActiveTexture", offsetof(MoTechGlFns, active_texture)},
    {"glTexImage2D", offsetof(MoTechGlFns, tex_image_2d)},
    {"glTexSubImage2D", offsetof(MoTechGlFns, tex_sub_image_2d)},
    {"glTexParameteri", offsetof(MoTechGlFns, tex_parameter_i)},
    {"glPixelStorei", offsetof(MoTechGlFns, pixel_store_i)},
    {"glCopyTexSubImage2D", offsetof(MoTechGlFns, copy_tex_sub_image_2d)},
    {"glGenFramebuffers", offsetof(MoTechGlFns, gen_framebuffers)},
    {"glDeleteFramebuffers", offsetof(MoTechGlFns, delete_framebuffers)},
    {"glBindFramebuffer", offsetof(MoTechGlFns, bind_framebuffer)},
    {"glFramebufferTexture2D", offsetof(MoTechGlFns, framebuffer_texture_2d)},
    {"glCheckFramebufferStatus", offsetof(MoTechGlFns, check_framebuffer_status)},
    {"glBlitFramebuffer", offsetof(MoTechGlFns, blit_framebuffer)},
    {"glReadPixels", offsetof(MoTechGlFns, read_pixels)},
    {"glCreateShader", offsetof(MoTechGlFns, create_shader)},
    {"glShaderSource", offsetof(MoTechGlFns, shader_source)},
    {"glCompileShader", offsetof(MoTechGlFns, compile_shader)},
    {"glGetShaderiv", offsetof(MoTechGlFns, get_shader_iv)},
    {"glGetShaderInfoLog", offsetof(MoTechGlFns, get_shader_info_log)},
    {"glDeleteShader", offsetof(MoTechGlFns, delete_shader)},
    {"glCreateProgram", offsetof(MoTechGlFns, create_program)},
    {"glAttachShader", offsetof(MoTechGlFns, attach_shader)},
    {"glLinkProgram", offsetof(MoTechGlFns, link_program)},
    {"glGetProgramiv", offsetof(MoTechGlFns, get_program_iv)},
    {"glGetProgramInfoLog", offsetof(MoTechGlFns, get_program_info_log)},
    {"glDeleteProgram", offsetof(MoTechGlFns, delete_program)},
    {"glUseProgram", offsetof(MoTechGlFns, use_program)},
    {"glGetUniformLocation", offsetof(MoTechGlFns, get_uniform_location)},
    {"glUniform1i", offsetof(MoTechGlFns, uniform_1i)},
    {"glUniform4i", offsetof(MoTechGlFns, uniform_4i)},
    {"glUniform4f", offsetof(MoTechGlFns, uniform_4f)},
    {"glGetUniformBlockIndex", offsetof(MoTechGlFns, get_uniform_block_index)},
    {"glUniformBlockBinding", offsetof(MoTechGlFns, uniform_block_binding)},
    {"glBindBufferBase", offsetof(MoTechGlFns, bind_buffer_base)},
    {"glBindBufferRange", offsetof(MoTechGlFns, bind_buffer_range)},
    {"glGenBuffers", offsetof(MoTechGlFns, gen_buffers)},
    {"glDeleteBuffers", offsetof(MoTechGlFns, delete_buffers)},
    {"glBindBuffer", offsetof(MoTechGlFns, bind_buffer)},
    {"glBufferData", offsetof(MoTechGlFns, buffer_data)},
    {"glGenVertexArrays", offsetof(MoTechGlFns, gen_vertex_arrays)},
    {"glDeleteVertexArrays", offsetof(MoTechGlFns, delete_vertex_arrays)},
    {"glBindVertexArray", offsetof(MoTechGlFns, bind_vertex_array)},
    {"glEnableVertexAttribArray", offsetof(MoTechGlFns, enable_vertex_attrib_array)},
    {"glVertexAttribPointer", offsetof(MoTechGlFns, vertex_attrib_pointer)},
    {"glDrawArrays", offsetof(MoTechGlFns, draw_arrays)},
    {"glDrawElements", offsetof(MoTechGlFns, draw_elements)},
    {"glBufferSubData", offsetof(MoTechGlFns, buffer_sub_data)}};

/** The timer functions by their core name. ES has them from an extension with a suffix. */
static const Row TIMER[] = {
    {"glGenQueries", offsetof(MoTechGlFns, gen_queries)},
    {"glDeleteQueries", offsetof(MoTechGlFns, delete_queries)},
    {"glBeginQuery", offsetof(MoTechGlFns, begin_query)},
    {"glEndQuery", offsetof(MoTechGlFns, end_query)},
    {"glGetQueryObjectiv", offsetof(MoTechGlFns, get_query_object_iv)},
    {"glGetQueryObjectui64v", offsetof(MoTechGlFns, get_query_object_ui64v)}};

/** Loads one function into its member. */
static bool load_row(MoTechGlFns *fns, const MoTechGlHost *host, const char *name, size_t offset) {
    MoTechGlFn found = host->load(host->self, name);
    memcpy((unsigned char *)fns + offset, (const void *)&found, sizeof found);
    return found != nullptr;
}

int motech_gl_check_host(const MoTechGlHost *host) {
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

const char *motech_gl_load(MoTechGlFns *fns, const MoTechGlHost *host) {
    for (size_t i = 0; i < sizeof REQUIRED / sizeof REQUIRED[0]; i++) {
        if (!load_row(fns, host, REQUIRED[i].name, REQUIRED[i].offset)) {
            return REQUIRED[i].name;
        }
    }
    /* A loader may answer for a function that a 3.3 context does not have, so none is asked. */
    static const char invalidate[] = "glInvalidateFramebuffer";
    bool needed = host->profile == MOTECH_GL_ES_30;
    bool held =
        needed && load_row(fns, host, invalidate, offsetof(MoTechGlFns, invalidate_framebuffer));
    return needed && !held ? invalidate : nullptr;
}

/** Loads timer functions, which ES has under a suffix. */
static bool load_timer_rows(MoTechGlFns *fns, const MoTechGlHost *host, const Row *rows,
                            size_t count) {
    static const char suffix[] = "EXT";
    for (size_t i = 0; i < count; i++) {
        char name[NAME_BYTES] = {0};
        const size_t length = strlen(rows[i].name);
        memcpy(name, rows[i].name, length);
        if (host->profile == MOTECH_GL_ES_30) {
            memcpy(name + length, suffix, sizeof suffix);
        }
        if (!load_row(fns, host, name, rows[i].offset)) {
            return false;
        }
    }
    return true;
}

bool motech_gl_load_timer(MoTechGlFns *fns, const MoTechGlHost *host) {
    if (host->profile == MOTECH_GL_ES_30) {
        const uint8_t *listed = fns->get_string(GLV_EXTENSIONS);
        if (!listed || !strstr((const char *)listed, "GL_EXT_disjoint_timer_query")) {
            return false;
        }
    }
    return load_timer_rows(fns, host, TIMER, sizeof TIMER / sizeof TIMER[0]);
}

#if MOTECH_PROFILE

bool motech_gl_load_moments(MoTechGlFns *fns, const MoTechGlHost *host) {
    static const Row rows[] = {{"glQueryCounter", offsetof(MoTechGlFns, query_counter)},
                               {"glGetQueryiv", offsetof(MoTechGlFns, get_query_iv)}};
    int32_t bits = 0;
    if (!load_row(fns, host, "glGetInteger64v", offsetof(MoTechGlFns, get_integer_64v)) ||
        !load_timer_rows(fns, host, rows, sizeof rows / sizeof rows[0])) {
        return false;
    }
    fns->get_query_iv(GLV_TIMESTAMP, GLV_QUERY_COUNTER_BITS, &bits);
    return bits > 0;
}

#endif
