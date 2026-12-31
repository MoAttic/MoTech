#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

#include "gpu_cases.h"
#include "gpu_loan.h"
#include "gpu_stress.h"

/*
 * Runs the GPU conformance checks on the GL driver of this machine, once with OpenGL ES 3.0 and
 * once with OpenGL 3.3 core. EGL is loaded by name, so the build needs no GL package. The output is
 * an off screen buffer that is made anew for each size. A missing driver fails the run.
 */

enum : int {
    EGL_ALPHA_SIZE = 0x3021,
    EGL_BLUE_SIZE = 0x3022,
    EGL_GREEN_SIZE = 0x3023,
    EGL_RED_SIZE = 0x3024,
    EGL_SURFACE_TYPE = 0x3033,
    EGL_NONE = 0x3038,
    EGL_RENDERABLE_TYPE = 0x3040,
    EGL_HEIGHT = 0x3056,
    EGL_WIDTH = 0x3057,
    EGL_CONTEXT_MAJOR = 0x3098,
    EGL_CONTEXT_MINOR = 0x30FB,
    EGL_PROFILE_MASK = 0x30FD,
    EGL_CORE_PROFILE = 1,
    EGL_PBUFFER_BIT = 1,
    EGL_ES3_BIT = 0x40,
    EGL_GL_BIT = 0x08,
    EGL_BYTE = 8
};
constexpr unsigned EGL_ES_API = 0x30A0;
constexpr unsigned EGL_GL_API = 0x30A2;
constexpr unsigned EGL_SURFACELESS = 0x31DD;

/* The EGL functions the check calls. */
typedef struct Egl {
    void *(*get_platform_display)(unsigned platform, void *native, const intptr_t *attributes);
    unsigned (*initialize)(void *display, int *major, int *minor);
    unsigned (*bind_api)(unsigned api);
    unsigned (*choose_config)(void *display, const int *attributes, void **configs, int size,
                              int *count);
    void *(*create_context)(void *display, void *config, void *share, const int *attributes);
    void *(*create_pbuffer_surface)(void *display, void *config, const int *attributes);
    unsigned (*make_current)(void *display, void *draw, void *read, void *context);
    unsigned (*destroy_surface)(void *display, void *surface);
    unsigned (*destroy_context)(void *display, void *context);
    unsigned (*terminate)(void *display);
    MoTechGlFn (*get_proc_address)(const char *name);
} Egl;

/* One context with its output. */
typedef struct Window {
    Egl egl;
    void *display, *config, *context, *surface;
    int32_t width, height;
    int32_t limit; /* a larger output is only claimed, since the device refuses it first */
    uint32_t swaps;
} Window;

static int g_failures;

static bool expect(bool ok, const char *what) {
    if (!ok) {
        (void)fprintf(stderr, "failed: %s\n", what);
        g_failures++;
    }
    return ok;
}

static void print_failure(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

static bool load_egl(Egl *egl) {
    static const struct {
        const char *name;
        size_t offset;
    } rows[] = {{"eglGetPlatformDisplay", offsetof(Egl, get_platform_display)},
                {"eglInitialize", offsetof(Egl, initialize)},
                {"eglBindAPI", offsetof(Egl, bind_api)},
                {"eglChooseConfig", offsetof(Egl, choose_config)},
                {"eglCreateContext", offsetof(Egl, create_context)},
                {"eglCreatePbufferSurface", offsetof(Egl, create_pbuffer_surface)},
                {"eglMakeCurrent", offsetof(Egl, make_current)},
                {"eglDestroySurface", offsetof(Egl, destroy_surface)},
                {"eglDestroyContext", offsetof(Egl, destroy_context)},
                {"eglTerminate", offsetof(Egl, terminate)},
                {"eglGetProcAddress", offsetof(Egl, get_proc_address)}};
    void *library = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
    if (!expect(library != nullptr, "libEGL.so.1 loads")) {
        return false;
    }
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        void *found = dlsym(library, rows[i].name);
        if (!expect(found != nullptr, rows[i].name)) {
            return false;
        }
        memcpy((unsigned char *)egl + rows[i].offset, (const void *)&found, sizeof found);
    }
    return true;
}

static int set_output(void *user, int32_t width, int32_t height) {
    Window *w = (Window *)user;
    w->width = width;
    w->height = height;
    if (w->limit > 0 && (width > w->limit || height > w->limit)) {
        return MOTECH_OK;
    }
    const int attributes[] = {EGL_WIDTH, width, EGL_HEIGHT, height, EGL_NONE};
    void *fresh = w->egl.create_pbuffer_surface(w->display, w->config, attributes);
    if (!fresh || !w->egl.make_current(w->display, fresh, fresh, w->context)) {
        return MOTECH_ERR_IO;
    }
    if (w->surface) {
        (void)w->egl.destroy_surface(w->display, w->surface);
    }
    w->surface = fresh;
    return MOTECH_OK;
}

static MoTechGlFn load(void *self, const char *name) {
    const Window *w = (const Window *)self;
    return w->egl.get_proc_address(name);
}

static void output_size(void *self, int32_t *width, int32_t *height) {
    const Window *w = (const Window *)self;
    *width = w->width;
    *height = w->height;
}

static void swap(void *self) {
    Window *w = (Window *)self;
    w->swaps++; /* an off screen buffer has nothing to swap */
}

static bool open_context(Window *w, uint32_t profile) {
    bool es = profile == MOTECH_GL_ES_30;
    const int wanted[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, es ? EGL_ES3_BIT : EGL_GL_BIT,
        EGL_RED_SIZE,     EGL_BYTE,        EGL_GREEN_SIZE,      EGL_BYTE,
        EGL_BLUE_SIZE,    EGL_BYTE,        EGL_ALPHA_SIZE,      EGL_BYTE,
        EGL_NONE};
    const int es_version[] = {EGL_CONTEXT_MAJOR, 3, EGL_CONTEXT_MINOR, 0, EGL_NONE};
    const int gl_version[] = {EGL_CONTEXT_MAJOR, 3,       EGL_CONTEXT_MINOR, 3, EGL_PROFILE_MASK,
                              EGL_CORE_PROFILE,  EGL_NONE};
    int count = 0;
    if (!expect(w->egl.bind_api(es ? EGL_ES_API : EGL_GL_API) != 0, "the API binds") ||
        !expect(w->egl.choose_config(w->display, wanted, &w->config, 1, &count) != 0 && count == 1,
                "a config matches")) {
        return false;
    }
    w->context =
        w->egl.create_context(w->display, w->config, nullptr, es ? es_version : gl_version);
    return expect(w->context != nullptr, "the context is created") &&
           expect(set_output(w, 1, 1) == MOTECH_OK, "the context is current");
}

/* The timer gives a time after a few shows, or says that there is none. */
static void check_time(const MoTechGpuApi *api) {
    uint64_t ns = 0;
    int rc = api->gpu_time(api->self, &ns);
    (void)printf("  gpu time: %s, %llu ns\n", motech_status_name(rc), (unsigned long long)ns);
    (void)expect(rc == MOTECH_OK || rc == MOTECH_ERR_UNSUPPORTED, "the timer answers");
}

static int set_soft_output(void *user, int32_t width, int32_t height) {
    return motech_gpu_soft_set_output((MoTechGpuSoft *)user, width, height);
}

/* The scenes on the software device and on this one, pixel by pixel. */
static void check_stress(const MoTechConformanceGpu *gl) {
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    if (!expect(soft != nullptr, "the software device is created")) {
        return;
    }
    MoTechConformanceGpu reference = {motech_gpu_soft_api(soft), set_soft_output, soft};
    (void)expect(gpu_stress(&reference, gl, print_failure) == 0, "the device matches software");
    motech_gpu_soft_destroy(soft);
}

/* The GL calls with which a title makes a texture. */
typedef struct TitleGl {
    void (*gen_textures)(int count, unsigned *names);
    void (*bind_texture)(unsigned target, unsigned name);
    void (*tex_parameter_i)(unsigned target, unsigned name, int value);
    void (*tex_image_2d)(unsigned target, int level, int inner, int width, int height, int border,
                         unsigned format, unsigned type, const void *pixels);
    void (*delete_textures)(int count, const unsigned *names);
    unsigned (*is_texture)(unsigned name);
} TitleGl;

/* Textures of the title shown by this device and by the software device. */
static void check_loans(const Window *w, const MoTechConformanceGpu *stage) {
    constexpr unsigned texture_2d = 0x0DE1;
    constexpr unsigned rgba = 0x1908;
    constexpr unsigned bytes = 0x1401;
    TitleGl gl = {.gen_textures = nullptr};
    const struct {
        const char *name;
        size_t offset;
    } rows[] = {{"glGenTextures", offsetof(TitleGl, gen_textures)},
                {"glBindTexture", offsetof(TitleGl, bind_texture)},
                {"glTexParameteri", offsetof(TitleGl, tex_parameter_i)},
                {"glTexImage2D", offsetof(TitleGl, tex_image_2d)},
                {"glDeleteTextures", offsetof(TitleGl, delete_textures)},
                {"glIsTexture", offsetof(TitleGl, is_texture)}};
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        MoTechGlFn found = w->egl.get_proc_address(rows[i].name);
        if (!expect(found != nullptr, rows[i].name)) {
            return;
        }
        memcpy((unsigned char *)&gl + rows[i].offset, (const void *)&found, sizeof found);
    }
    static GpuLoanScene scene;
    gpu_loan_paint(&scene);
    unsigned names[GPU_LOAN_FIELDS] = {0};
    MoTechGpuBorrowCommand lent[GPU_LOAN_FIELDS] = {{.target = 0}};
    gl.gen_textures(GPU_LOAN_FIELDS, names);
    for (size_t i = 0; i < GPU_LOAN_FIELDS; i++) {
        gl.bind_texture(texture_2d, names[i]);
        gl.tex_parameter_i(texture_2d, 0x2801, 0x2601); /* a linear filter without levels */
        gl.tex_image_2d(texture_2d, 0, 0x8058, GPU_LOAN_WIDTH, GPU_LOAN_HEIGHT, 0, rgba, bytes,
                        scene.pixels[i]);
        lent[i].gl_texture = names[i];
    }
    uint32_t failed = gpu_loan_compare(stage, &scene, lent, print_failure);
    (void)printf("  loans: %u differences\n", failed);
    (void)expect(failed == 0, "a loan shows as on the software device");
    (void)expect(gl.is_texture(names[0]) && gl.is_texture(names[1]), "the title keeps its texture");
    gl.delete_textures(GPU_LOAN_FIELDS, names);
}

static void run_profile(Window *w, uint32_t profile) {
    char error[1024] = {0};
    MoTechGpuGl *gl = nullptr;
    w->limit = 0;
    if (!open_context(w, profile)) {
        return;
    }
    MoTechGlHost host = {.table = MOTECH_TABLE_HEADER(MoTechGlHost),
                         .self = w,
                         .profile = profile,
                         .load = load,
                         .output_size = output_size,
                         .swap = swap};
    int rc = motech_gpu_gl_create(&host, &gl, error, sizeof error);
    if (!expect(rc == MOTECH_OK, error[0] ? error : "the device is created")) {
        return;
    }
    const MoTechGpuApi *api = motech_gpu_gl_api(gl);
    MoTechGpuLimits limits = {.table = MOTECH_TABLE_HEADER(MoTechGpuLimits)};
    (void)expect(api->limits(api->self, &limits) == MOTECH_OK, "the limits are read");
    w->limit = limits.output_side;
    (void)printf("%s: surface side %d, output side %d\n",
                 profile == MOTECH_GL_ES_30 ? "OpenGL ES 3.0" : "OpenGL 3.3 core",
                 limits.surface_side, limits.output_side);
    MoTechConformanceGpu stage = {api, set_output, w};
    MoTechConformance report;
    motech_conformance_init(&report, print_failure, nullptr);
    (void)motech_conformance_gpu(&report, &stage);
    uint32_t cases = gpu_check_cases(&stage, print_failure);
    (void)printf("  %u checks passed, %u failed, %u failed at the sizes and rates, %u swaps\n",
                 report.passed, report.failed, cases, w->swaps);
    (void)expect(report.failed == 0 && cases == 0 && w->swaps > 0, "the device conforms");
    (void)expect(gpu_inverted_region(api), "an inverted region clamp reads as in software");
    check_stress(&stage);
    check_loans(w, &stage);
    check_time(api);
    motech_gpu_gl_destroy(gl);
}

static void close_context(Window *w) {
    (void)w->egl.make_current(w->display, nullptr, nullptr, nullptr);
    if (w->surface) {
        (void)w->egl.destroy_surface(w->display, w->surface);
    }
    if (w->context) {
        (void)w->egl.destroy_context(w->display, w->context);
    }
    w->surface = nullptr;
    w->context = nullptr;
}

int main(void) {
    static Window window;
    if (load_egl(&window.egl)) {
        window.display = window.egl.get_platform_display(EGL_SURFACELESS, nullptr, nullptr);
        if (expect(window.display && window.egl.initialize(window.display, nullptr, nullptr),
                   "a display opens without a window")) {
            run_profile(&window, MOTECH_GL_ES_30);
            close_context(&window);
            run_profile(&window, MOTECH_GL_CORE_33);
            close_context(&window);
            (void)window.egl.terminate(window.display);
        }
    }
    return g_failures == 0 ? 0 : 1;
}
