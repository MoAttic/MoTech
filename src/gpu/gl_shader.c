#include "gl_api.h"

#include <string.h>

#include "motech/profiler.h"

/**
 * @module The shader sources of the GL device and the code that builds its programs. A
 * program MUST build for OpenGL ES 3.0 and for OpenGL 3.3 core.
 */

/* The shaders of the GL device. They follow the software device step by step. */

/** The precisions, which a desktop context accepts and ignores. */
static const char *const PRECISION = "precision highp float;\n"
                                     "precision highp int;\n"
                                     "precision highp sampler2D;\n";

/** The uniform block of a draw, which both of its shaders read. */
static const char *const DRAW_BLOCK =
    "layout(std140) uniform Draw {\n"
    "    vec4 frame;     // target width, target height, clip space, source scale\n"
    "    vec4 scale;     // one, alpha reference, lod bias, uv scale\n"
    "    vec4 fog;       // color, on\n"
    "    ivec4 tests;    // alpha test, its compare, forced alpha, textured\n"
    "    ivec4 mode;     // function, alpha from texture, linear, last level\n"
    "    ivec4 wrap;     // u, v, depth as color\n"
    "    ivec4 region;   // min u, max u, min v, max v\n"
    "    vec4 lit;       // lod bias, uv scale of the lightmap\n"
    "    ivec4 lit_mode; // on, unused, linear, last level\n"
    "    ivec4 lit_wrap;\n"
    "    ivec4 lit_region;\n"
    "};\n";

/** What a vertex without a skin does before its placement: nothing. */
static const char *const RIGID_VERTEX = "vec4 posed(vec4 place) { return place; }\n"
                                        "vec4 shaded(vec4 color) { return color; }\n";

/** Poses a vertex by its one bone and lights it in the space of that bone. */
static const char *const SKINNED_VERTEX =
    "layout(std140) uniform Skin {\n"
    "    mat4 to_model[3];\n"
    "    vec4 directions[9]; // three of each bone\n"
    "    vec4 light_colors[3];\n"
    "    vec4 ambient;       // color, the cap\n"
    "};\n"
    "layout(location = 5) in vec3 a_normal;\n"
    "layout(location = 6) in float a_bone;\n"
    "vec4 posed(vec4 place) { return to_model[int(a_bone + 0.5)] * place; }\n"
    "vec4 shaded(vec4 color) {\n"
    "    int first = int(a_bone + 0.5) * 3;\n"
    "    vec3 sum = vec3(0.0);\n"
    "    for (int i = 0; i < 3; i++) {\n"
    "        float faced = max(0.0, dot(directions[first + i].xyz, a_normal));\n"
    "        sum += faced * light_colors[i].rgb; }\n"
    "    return min(vec4(color.rgb * (sum + ambient.rgb), color.a), vec4(ambient.w));\n"
    "}\n";

/** Places a vertex. Row 0 of a target is its top, and a nearer pixel has the larger depth. */
static const char *const DRAW_VERTEX =
    "layout(std140) uniform Place {\n"
    "    mat4 to_clip; // of a placed mesh, or the identity\n"
    "    vec4 tint; }; // of a placed mesh, or white\n"
    "layout(location = 0) in vec4 a_place;\n"
    "layout(location = 1) in vec3 a_stq;\n"
    "layout(location = 2) in vec4 a_color;\n"
    "layout(location = 3) in float a_fog;\n"
    "layout(location = 4) in vec2 a_uv2;\n"
    "out vec3 v_stq;\n"
    "out vec2 v_uv2;\n"
    "out vec4 v_color;\n"
    "out float v_fog;\n"
    "void main() { v_stq = a_stq;\n"
    "    v_uv2 = a_uv2;\n"
    "    v_color = shaded(a_color) * tint;\n"
    "    v_fog = a_fog;\n"
    "    vec4 place = to_clip * posed(a_place);\n"
    "    if (frame.z > 0.5) {\n"
    "        gl_Position = vec4(place.x, -place.y, place.w - 2.0 * place.z, place.w);\n"
    "    } else {\n"
    "        gl_Position = vec4(place.xy / frame.xy * 2.0 - 1.0, place.z * 2.0 - 1.0, 1.0); }\n"
    "}\n";

/** Samples a texture with the wraps, the filter and the level of its sampler. A Look holds what one
 * sampler says: the lod bias and the uv scale, the linear filter and the last level, the wraps and
 * the region. */
static const char *const DRAW_SAMPLE =
    "uniform sampler2D tex;\n"
    "uniform sampler2D light;\n"
    "in vec3 v_stq;\n"
    "in vec2 v_uv2;\n"
    "in vec4 v_color;\n"
    "in float v_fog;\n"
    "out vec4 o_color;\n"
    "const float LIMIT = 16777216.0;\n"
    "struct Look { vec2 number; ivec2 filtering; ivec2 wrap; ivec4 region; };\n"
    "int wrap_index(int i, int n, int kind, ivec2 ends, int level, float ratio) {\n"
    "    if (kind == 0) {\n"
    "        int rest = i - n * (i / n);\n"
    "        return rest < 0 ? rest + n : rest; }\n"
    "    if (kind == 1) { return clamp(i, 0, n - 1); }\n"
    "    int low = ends.x >> level;\n"
    "    int high = ends.y >> level;\n"
    "    if (kind == 3) { return clamp((i & low) | high, 0, n - 1); }\n"
    "    low = int(min(float(low) * ratio, LIMIT));\n"
    "    high = int(min((float(high) + 1.0) * ratio, LIMIT)) - 1;\n"
    "    low = clamp(low, 0, n - 1);\n" // low may pass high, where clamp() is undefined
    "    return i < low ? low : min(i, clamp(high, 0, n - 1));\n"
    "}\n"
    "vec4 texel(sampler2D map, Look look, int x, int y, ivec2 size, int level) {\n"
    "    ivec2 at = ivec2(\n"
    "        wrap_index(x, size.x, look.wrap.x, look.region.xy, level, look.number.y),\n"
    "        wrap_index(y, size.y, look.wrap.y, look.region.zw, level, look.number.y));\n"
    "    return texelFetch(map, at, level);\n"
    "}\n"
    "int pick_level(sampler2D map, Look look, vec2 uv) {\n"
    "    vec2 at = uv * vec2(textureSize(map, 0));\n"
    "    vec2 right = dFdx(at);\n"
    "    vec2 below = dFdy(at);\n"
    "    float spread = max(1e-8, max(dot(right, right), dot(below, below)));\n"
    "    float level = floor(0.5 * log2(spread) + look.number.x + 0.5);\n"
    "    return int(clamp(level, 0.0, float(look.filtering.y)));\n"
    "}\n"
    "vec4 sample_texture(sampler2D map, Look look, vec2 uv) {\n"
    "    int level = pick_level(map, look, uv);\n"
    "    ivec2 size = textureSize(map, level);\n"
    "    vec2 at = clamp(uv * vec2(size), -LIMIT, LIMIT);\n"
    "    if (look.filtering.x == 0) {\n"
    "        ivec2 one = ivec2(floor(at));\n"
    "        return texel(map, look, one.x, one.y, size, level); }\n"
    "    at -= 0.5;\n"
    "    ivec2 p = ivec2(floor(at));\n"
    "    vec2 part = at - vec2(p);\n"
    "    vec4 top = mix(texel(map, look, p.x, p.y, size, level),\n"
    "                   texel(map, look, p.x + 1, p.y, size, level), part.x);\n"
    "    vec4 low = mix(texel(map, look, p.x, p.y + 1, size, level),\n"
    "                   texel(map, look, p.x + 1, p.y + 1, size, level), part.x);\n"
    "    return mix(top, low, part.y);\n"
    "}\n";

/** The color of a depth, as motech_gpu_depth_color gives it. */
#define DEPTH_COLOR                                                                                \
    "vec4 depth_color(float depth) {\n"                                                            \
    "    float value = floor(clamp(depth, 0.0, 1.0) * 65535.0 + 0.0625);\n"                        \
    "    float high = floor(value / 256.0);\n"                                                     \
    "    return vec4(value - high * 256.0, high, 0.0, 255.0) / 255.0;\n"                           \
    "}\n"

/** Runs the texture function, the fog and the alpha test. Then it may show the depth as the color.
 */
static const char *const DRAW_FRAGMENT =
    // a driver may round a texel or an interpolated alpha apart from C, so this close is equal
    "const float SAME = 1.0 / 524288.0;\n"
    "bool passes(float a) {\n"
    "    if (abs(a - scale.y) <= SAME) { a = scale.y; }\n"
    "    if (tests.y == 1) { return true; }\n"
    "    if (tests.y == 2) { return a < scale.y; }\n"
    "    if (tests.y == 3) { return a <= scale.y; }\n"
    "    if (tests.y == 4) { return a == scale.y; }\n"
    "    if (tests.y == 5) { return a >= scale.y; }\n"
    "    if (tests.y == 6) { return a > scale.y; }\n"
    "    return tests.y == 7 && a != scale.y;\n"
    "}\n"
    "vec4 textured() {\n"
    "    Look look = Look(scale.zw, mode.zw, wrap.xy, region);\n"
    "    vec4 t = sample_texture(tex, look,\n"
    "                            v_stq.xy / (abs(v_stq.z) > 1e-12 ? v_stq.z : 1.0));\n"
    "    float a = t.a / scale.x;\n"
    "    vec4 c = vec4(t.rgb * v_color.rgb, a);\n"
    "    if (mode.x == 0) { c.a = a * v_color.a; }\n"
    "    if (mode.x == 1) { c.rgb = t.rgb; }\n"
    "    if (mode.x == 2) { c.a = a + v_color.a; }\n"
    "    if (mode.x > 1) { c.rgb += v_color.a * scale.x; }\n"
    "    if (mode.y == 0) { c.a = v_color.a; }\n"
    "    return c;\n"
    "}\n" DEPTH_COLOR
    "void main() { vec4 c = tests.w != 0 ? textured() : vec4(v_color.rgb * scale.x, v_color.a);\n"
    "    if (lit_mode.x != 0) {\n"
    "        Look look = Look(lit.xy, lit_mode.zw, lit_wrap.xy, lit_region);\n"
    "        c.rgb *= sample_texture(light, look, v_uv2).rgb; }\n"
    "    if (fog.w > 0.5) { c.rgb = mix(fog.rgb, c.rgb, clamp(v_fog, 0.0, 1.0)); }\n"
    "    if (tests.x != 0 && !passes(c.a)) { discard; }\n"
    "    if (wrap.z != 0) { c = depth_color(gl_FragCoord.z); }\n"
    "    o_color = vec4(clamp(c.rgb * frame.w, 0.0, 1.0),\n"
    "                   tests.z != 0 ? 1.0 : clamp(c.a, 0.0, 1.0));\n"
    "}\n";

/** Covers the viewport with one strip. The scissor picks the pixels. */
static const char *const SHOW_VERTEX =
    "void main() { gl_Position = vec4(float(gl_VertexID % 2) * 2.0 - 1.0,\n"
    "                       float(gl_VertexID / 2) * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

/** The output of the fragment shaders but for that of a draw. */
static const char *const OUTPUT = "out vec4 o_color;\n";

/** Samples a block of two textures that are woven by row. The look says linear and wrapped. A
 * turned picture has its lowest row first, and `turned` is then its height. Both show programs use
 * it. */
static const char *const PICTURE =
    "const float TIE = 1.0 / 256.0;\n"
    "struct View { ivec4 box; bool linear; bool wraps; int turned; };\n"
    "// a wrapped place is at most one pixel outside of the block\n"
    "vec4 pixel(sampler2D even, sampler2D odd, ivec2 at, View view) {\n"
    "    ivec4 box = view.box;\n"
    "    ivec2 p = view.wraps ? (at - box.xy + box.zw) % box.zw + box.xy\n"
    "                         : clamp(at, box.xy, box.xy + box.zw - 1);\n"
    "    ivec2 stored = ivec2(p.x, view.turned > 0 ? view.turned - 1 - p.y : p.y);\n"
    "    return p.y % 2 == 0 ? texelFetch(even, stored, 0) : texelFetch(odd, stored, 0);\n"
    "}\n"
    "vec4 picture(sampler2D even, sampler2D odd, vec2 at, View view) {\n"
    "    if (!view.linear) { return pixel(even, odd, ivec2(floor(at + TIE)), view); }\n"
    "    at -= 0.5;\n"
    "    ivec2 p = ivec2(floor(at));\n"
    "    vec2 part = at - vec2(p);\n"
    "    vec4 top = mix(pixel(even, odd, p, view),\n"
    "                   pixel(even, odd, p + ivec2(1, 0), view), part.x);\n"
    "    vec4 low = mix(pixel(even, odd, p + ivec2(0, 1), view),\n"
    "                   pixel(even, odd, p + ivec2(1, 1), view), part.x);\n"
    "    return mix(top, low, part.y);\n"
    "}\n";

/** Shows a block of the target, or of two targets, stretched over dest. */
static const char *const SHOW_FRAGMENT =
    "uniform sampler2D even;\n"
    "uniform sampler2D odd;\n"
    "uniform ivec4 u_source;\n"
    "uniform ivec4 u_dest;\n"
    "uniform vec4 u_look;    // brightness, linear, output height, height of a turned picture\n"
    "void main() { ivec2 p = ivec2(int(gl_FragCoord.x), int(u_look.z) - 1 - int(gl_FragCoord.y));\n"
    "    vec2 at = vec2(p - u_dest.xy) + 0.5;\n"
    "    at = vec2(u_source.xy) + at * vec2(u_source.zw) / vec2(u_dest.zw);\n"
    "    vec4 c = picture(even, odd, at, View(u_source, u_look.y > 0.5, false, int(u_look.w)));\n"
    "    o_color = vec4(c.rgb * u_look.x, 1.0);\n"
    "}\n";

/** Shows a block of one target that keeps its size, pixel by pixel. */
static const char *const COPY_FRAGMENT =
    "uniform mediump sampler2D shown;\n"
    "uniform ivec4 u_start;   // texel of the lowest left pixel, step of a row\n"
    "uniform vec4 u_look;     // brightness\n"
    "void main() { ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "    ivec2 at = ivec2(u_start.x + p.x, u_start.y + u_start.z * p.y);\n"
    "    mediump vec3 c = texelFetch(shown, at, 0).rgb;\n"
    "    mediump float brightness = u_look.x;\n"
    "    o_color = vec4(c * brightness, 1.0);\n"
    "}\n";

/** Shows a part of a depth plane over a whole target, each pixel from the one under its center. */
static const char *const DEPTH_FRAGMENT =
    DEPTH_COLOR "uniform sampler2D u_plane;\n"
                "uniform ivec4 u_part;   // of the plane\n"
                "uniform ivec4 u_size;   // of the target\n"
                "void main() { uvec2 halves = uvec2(gl_FragCoord.xy) * 2u + 1u;\n"
                "    uvec2 at = halves * uvec2(u_part.zw) / (uvec2(u_size.xy) * 2u);\n"
                "    o_color = depth_color(texelFetch(u_plane, u_part.xy + ivec2(at), 0).r);\n"
                "}\n";

/** Places an overlay corner that is given in output pixels from the top left. */
static const char *const OVERLAY_VERTEX =
    "layout(location = 0) in vec2 a_at;\n"
    "layout(location = 1) in vec2 a_uv;\n"
    "layout(location = 2) in vec4 a_tint;\n"
    "layout(location = 3) in float a_range;\n"
    "uniform vec4 u_output;\n"
    "out vec2 v_uv;\n"
    "out vec4 v_tint;\n"
    "flat out float v_range;\n"
    "void main() { v_uv = a_uv;\n"
    "    v_tint = a_tint;\n"
    "    v_range = a_range;\n"
    "    gl_Position = vec4(a_at.x / u_output.x * 2.0 - 1.0, 1.0 - a_at.y / u_output.y * 2.0,\n"
    "                       0.0, 1.0);\n"
    "}\n";

/** Draws the texel of an overlay quad times its color. A range above 0 turns the alpha of the
 * texel, which is then a distance, into the cover of the pixel. */
static const char *const OVERLAY_FRAGMENT =
    "uniform sampler2D atlas;\n"
    "uniform ivec4 u_kind;   // textured, linear, repeated\n"
    "in vec2 v_uv;\n"
    "in vec4 v_tint;\n"
    "flat in float v_range;\n"
    "const float EDGE = 128.0 / 255.0;\n"
    "void main() { vec4 c = vec4(1.0);\n"
    "    if (u_kind.x != 0) {\n"
    "        ivec2 size = textureSize(atlas, 0);\n"
    "        vec2 uv = u_kind.z != 0 ? v_uv - floor(v_uv) : v_uv;\n"
    "        vec2 at = clamp(uv, 0.0, 1.0) * vec2(size);\n"
    "        View view = View(ivec4(0, 0, size), u_kind.y != 0, u_kind.z != 0, 0);\n"
    "        c = picture(atlas, atlas, at, view);\n"
    "    }\n"
    "    if (v_range > 0.0) {\n"
    "        c = vec4(1.0, 1.0, 1.0, clamp((c.a - EDGE) * v_range + 0.5, 0.0, 1.0));\n"
    "    }\n"
    "    o_color = c * v_tint;\n"
    "}\n";

/** The most parts one shader is put together from, with its version line. */
enum { PARTS = 5 };

/** The parts of the two shaders of a program after the version line and the precisions. */
typedef struct Source {
    const char *vertex[PARTS - 2];
    const char *fragment[PARTS - 2];
} Source;

/** Compiles one shader, or returns 0 and writes the log. */
static uint32_t compile(const MoTechGlFns *fns, uint32_t kind, const char *const parts[PARTS],
                        char *log, size_t log_bytes) {
    uint32_t shader = fns->create_shader(kind);
    int32_t good = 0;
    fns->shader_source(shader, PARTS, parts, nullptr);
    /* A driver may compile late, and the question for the status then waits for it. */
    MOTECH_PROFILE_COMPILE_BEGIN(shader_zone, "Shader Compile", MOTECH_PROFILE_TAG_GPU);
    fns->compile_shader(shader);
    fns->get_shader_iv(shader, GLV_COMPILE_STATUS, &good);
    MOTECH_PROFILE_COMPILE_END(shader_zone, MOTECH_PROFILE_SHADER);
    if (!good) {
        fns->get_shader_info_log(shader, (int32_t)log_bytes, nullptr, log);
        fns->delete_shader(shader);
        return 0;
    }
    return shader;
}

/** Links two shaders, or returns 0 and writes the log. */
static uint32_t link(const MoTechGlFns *fns, uint32_t vertex, uint32_t fragment, char *log,
                     size_t log_bytes) {
    uint32_t program = fns->create_program();
    int32_t good = 0;
    fns->attach_shader(program, vertex);
    fns->attach_shader(program, fragment);
    MOTECH_PROFILE_COMPILE_BEGIN(program_zone, "Program Link", MOTECH_PROFILE_TAG_GPU);
    fns->link_program(program);
    fns->get_program_iv(program, GLV_LINK_STATUS, &good);
    MOTECH_PROFILE_COMPILE_END(program_zone, MOTECH_PROFILE_PIPELINE);
    if (!good) {
        fns->get_program_info_log(program, (int32_t)log_bytes, nullptr, log);
        fns->delete_program(program);
        return 0;
    }
    return program;
}

uint32_t motech_gl_build(const MoTechGlFns *fns, uint32_t profile, MoTechGlProgram program,
                         char *log, size_t log_bytes) {
    const Source sources[MOTECH_GL_PROGRAMS] = {
        [MOTECH_GL_PROGRAM_DRAW] = {{DRAW_BLOCK, RIGID_VERTEX, DRAW_VERTEX},
                                    {DRAW_BLOCK, DRAW_SAMPLE, DRAW_FRAGMENT}},
        [MOTECH_GL_PROGRAM_SKINNED] = {{DRAW_BLOCK, SKINNED_VERTEX, DRAW_VERTEX},
                                       {DRAW_BLOCK, DRAW_SAMPLE, DRAW_FRAGMENT}},
        [MOTECH_GL_PROGRAM_SHOW] = {{SHOW_VERTEX, "", ""}, {OUTPUT, PICTURE, SHOW_FRAGMENT}},
        [MOTECH_GL_PROGRAM_COPY] = {{SHOW_VERTEX, "", ""}, {OUTPUT, COPY_FRAGMENT, ""}},
        [MOTECH_GL_PROGRAM_OVERLAY] = {{OVERLAY_VERTEX, "", ""},
                                       {OUTPUT, PICTURE, OVERLAY_FRAGMENT}},
        [MOTECH_GL_PROGRAM_DEPTH] = {{SHOW_VERTEX, "", ""}, {OUTPUT, DEPTH_FRAGMENT, ""}}};
    const Source *s = &sources[program];
    const char *version = profile == MOTECH_GL_ES_30 ? "#version 300 es\n" : "#version 330 core\n";
    const char *const vertex_parts[PARTS] = {version, PRECISION, s->vertex[0], s->vertex[1],
                                             s->vertex[2]};
    const char *const fragment_parts[PARTS] = {version, PRECISION, s->fragment[0], s->fragment[1],
                                               s->fragment[2]};
    uint32_t vertex = compile(fns, GLV_VERTEX_SHADER, vertex_parts, log, log_bytes);
    if (vertex == 0) {
        return 0;
    }
    uint32_t built = 0;
    uint32_t fragment = compile(fns, GLV_FRAGMENT_SHADER, fragment_parts, log, log_bytes);
    if (fragment != 0) {
        built = link(fns, vertex, fragment, log, log_bytes);
        fns->delete_shader(fragment);
    }
    fns->delete_shader(vertex);
    return built;
}

/** Points a uniform block of a program at a binding point. False for a program without it. */
static bool point_block(const MoTechGlFns *fns, uint32_t program, const char *name,
                        uint32_t point) {
    uint32_t block = fns->get_uniform_block_index(program, name);
    if (block != GLV_INVALID_INDEX) {
        fns->uniform_block_binding(program, block, point);
    }
    return block != GLV_INVALID_INDEX;
}

bool motech_gl_point_draw(const MoTechGlFns *fns, uint32_t program, bool skinned) {
    fns->use_program(program);
    fns->uniform_1i(fns->get_uniform_location(program, "tex"), 0);
    fns->uniform_1i(fns->get_uniform_location(program, "light"), 1);
    bool posed = !skinned || point_block(fns, program, "Skin", MOTECH_GL_POINT_SKIN);
    bool placed = posed && point_block(fns, program, "Place", MOTECH_GL_POINT_PLACE);
    return placed && point_block(fns, program, "Draw", MOTECH_GL_POINT_DRAW);
}
