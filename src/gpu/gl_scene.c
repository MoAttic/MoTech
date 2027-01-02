#include "gl_state.h"
#include "motech/profiler.h"

/**
 * @module The end of a scene that a title drew in the context of the GL device. What is dropped
 * MUST be dropped before another framebuffer takes the place of the scene, or a tiled GPU has
 * written it out already.
 */

/** Tells the driver that nothing reads the planes of a bound framebuffer again. */
static void drop_planes(const MoTechGlFns *fn, uint32_t target, int32_t count,
                        const uint32_t *planes) {
    if (fn->invalidate_framebuffer) {
        fn->invalidate_framebuffer(target, count, planes);
    }
}

void motech_gl_end_scene(const MoTechGlFns *fn, const MoTechGlScene *scene) {
    static const uint32_t planes[] = {GLV_DEPTH_ATTACHMENT, GLV_COLOR_ATTACHMENT0};
    fn->disable(GLV_SCISSOR_TEST);
    if (scene->picture == scene->drawn) {
        fn->bind_framebuffer(GLV_FRAMEBUFFER, scene->drawn);
        drop_planes(fn, GLV_FRAMEBUFFER, 1, planes);
        return;
    }
    fn->bind_framebuffer(GLV_READ_FRAMEBUFFER, scene->drawn);
    fn->bind_framebuffer(GLV_DRAW_FRAMEBUFFER, scene->picture);
    fn->blit_framebuffer(0, 0, scene->width, scene->height, 0, 0, scene->width, scene->height,
                         GLV_COLOR_BUFFER_BIT, GLV_NEAREST);
    MOTECH_PROFILE_COUNT(MOTECH_PROFILE_COPIES, 1);
    drop_planes(fn, GLV_READ_FRAMEBUFFER, 2, planes);
}
