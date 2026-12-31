#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <stdio.h>

#include "crt_filters.h"

/*
 * Runs the filter on the GL driver of this machine, alone and with OLED Care, once with OpenGL ES
 * 3.0 and once with OpenGL 3.3 core. Its pixels are compared with the software device. The output
 * is the corner of one off screen buffer that holds every size. A missing driver fails the run.
 */

/** The sides of the buffer. */
enum { BUFFER_WIDE = 480, BUFFER_HIGH = CRT_CHECK_HIGH, ERROR_BYTES = 1024 };

/** The part of the buffer that is the output. */
typedef struct Output {
    int32_t width, height;
} Output;

/** Prints a difference that the comparison found. */
static void print_line([[maybe_unused]] void *user, const char *line) {
    (void)fprintf(stderr, "%s\n", line);
}

/** Finds a GL function. */
static MoTechGlFn find_function([[maybe_unused]] void *self, const char *name) {
    return (MoTechGlFn)eglGetProcAddress(name);
}

/** Tells the device the size of the output. */
static void tell_size(void *self, int32_t *width, int32_t *height) {
    const Output *output = (const Output *)self;
    *width = output->width;
    *height = output->height;
}

/** An off screen buffer has nothing to swap. */
static void swap_nothing([[maybe_unused]] void *self) {
}

/** Takes another part of the buffer as the output. */
static int resize_output(void *user, int32_t width, int32_t height) {
    if (width > BUFFER_WIDE || height > BUFFER_HIGH) {
        return MOTECH_ERR_FULL;
    }
    *(Output *)user = (Output){width, height};
    return MOTECH_OK;
}

/** Puts both pictures of the loan scene into targets of one device. */
static bool send_scene(const MoTechGpuApi *api, const GpuLoanScene *scene) {
    bool sent = true;
    for (uint32_t i = 0; i < GPU_LOAN_FIELDS; i++) {
        const MoTechGpuCommand commands[] = {
            {.kind = MOTECH_GPU_CREATE_TARGET,
             .as.target = {.target = i + 1, .width = GPU_LOAN_WIDTH, .height = GPU_LOAN_HEIGHT}},
            {.kind = MOTECH_GPU_UPLOAD_TARGET,
             .as.upload = {.name = i + 1,
                           .rect = {0, 0, GPU_LOAN_WIDTH, GPU_LOAN_HEIGHT},
                           .grid_width = GPU_LOAN_WIDTH,
                           .grid_height = GPU_LOAN_HEIGHT,
                           .pixels = scene->pixels[i],
                           .pixel_count = (size_t)GPU_LOAN_WIDTH * GPU_LOAN_HEIGHT}}};
        const MoTechGpuList list = {.table = MOTECH_TABLE_HEADER(MoTechGpuList),
                                    .commands = commands,
                                    .command_count = sizeof commands / sizeof commands[0]};
        sent = sent && api->replay(api->self, &list) == MOTECH_OK;
    }
    return sent;
}

/** Compares the filters around the GL device of the current context with the software device. */
static bool check_device(uint32_t profile) {
    static GpuLoanScene scene;
    gpu_loan_paint(&scene);
    char error[ERROR_BYTES] = {0};
    Output output = {1, 1};
    const MoTechGlHost host = {.table = MOTECH_TABLE_HEADER(MoTechGlHost),
                               .self = &output,
                               .profile = profile,
                               .load = find_function,
                               .output_size = tell_size,
                               .swap = swap_nothing};
    MoTechGpuGl *gl = nullptr;
    if (motech_gpu_gl_create(&host, &gl, error, sizeof error) != MOTECH_OK) {
        print_line(nullptr, error);
        return false;
    }
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    bool good = false;
    if (soft) {
        const MoTechConformanceGpu devices[2] = {
            {motech_gpu_gl_api(gl), resize_output, &output},
            {motech_gpu_soft_api(soft), gpu_loan_soft_output, soft}};
        good = send_scene(devices[0].api, &scene) && send_scene(devices[1].api, &scene) &&
               crt_check_filters(devices, print_line) == 0;
    }
    motech_gpu_soft_destroy(soft);
    motech_gpu_gl_destroy(gl);
    return good;
}

/** Opens a context of one profile and checks the filters in it. */
static bool check_profile(EGLDisplay display, uint32_t profile) {
    const bool es = profile == MOTECH_GL_ES_30;
    const EGLint wanted[] = {EGL_SURFACE_TYPE,
                             EGL_PBUFFER_BIT,
                             EGL_RENDERABLE_TYPE,
                             es ? EGL_OPENGL_ES3_BIT : EGL_OPENGL_BIT,
                             EGL_RED_SIZE,
                             8,
                             EGL_GREEN_SIZE,
                             8,
                             EGL_BLUE_SIZE,
                             8,
                             EGL_NONE};
    const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, es ? 0 : 3,
                              EGL_NONE};
    const EGLint sides[] = {EGL_WIDTH, BUFFER_WIDE, EGL_HEIGHT, BUFFER_HIGH, EGL_NONE};
    EGLConfig config = nullptr;
    EGLint found = 0;
    if (!eglBindAPI(es ? EGL_OPENGL_ES_API : EGL_OPENGL_API) ||
        !eglChooseConfig(display, wanted, &config, 1, &found) || found != 1) {
        return false;
    }
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
    EGLSurface surface = eglCreatePbufferSurface(display, config, sides);
    bool good = context != EGL_NO_CONTEXT && surface != EGL_NO_SURFACE &&
                eglMakeCurrent(display, surface, surface, context) && check_device(profile);
    (void)printf("%s: the filters %s\n", es ? "OpenGL ES 3.0" : "OpenGL 3.3 core",
                 good ? "show as on the software device" : "FAILED");
    (void)eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    (void)eglDestroySurface(display, surface);
    (void)eglDestroyContext(display, context);
    return good;
}

/** Runs both profiles and returns 0 when the filters hold in each. */
int main(void) {
    EGLDisplay display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, nullptr, nullptr);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr)) {
        print_line(nullptr, "no display opens without a window");
        return 1;
    }
    bool es = check_profile(display, MOTECH_GL_ES_30);
    bool core = check_profile(display, MOTECH_GL_CORE_33);
    (void)eglTerminate(display);
    return es && core ? 0 : 1;
}
