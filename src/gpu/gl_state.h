#ifndef MOTECH_GL_STATE_H
#define MOTECH_GL_STATE_H

#include "gl_api.h"
#include "internal.h"
#include "motech/gpu_scene.h"

/*
 * The state that the draws of the GL device leave in the driver. No title includes this file.
 */

/** What the driver holds from the last draw. */
typedef struct MoTechGlHeld {
    const MoTechGpuPipeline *pipeline; /* of the last draw, or nullptr when nothing is known */
    bool writes_opened; /* a clear or a new target came after it, so its depth, mask and scissor
                           are gone */
} MoTechGlHeld;

/** True when two pipelines draw alike, so neighbors share one call. */
bool motech_gl_same_pipeline(const MoTechGpuPipeline *a, const MoTechGpuPipeline *b);
/** True when a draw differs from the last one in its scissor and its placement at most, so its
 * uniforms and its textures are bound. False may also come from bytes that mean nothing. */
bool motech_gl_same_look(const MoTechGlHeld *held, const MoTechGpuPipeline *next);
/** Lets clears, blits and copies reach every pixel and channel. */
void motech_gl_open_writes(const MoTechGlFns *fn);
/** Sets the depth test, the blend, the channels and the scissor of a draw, where they differ. */
void motech_gl_set_state(const MoTechGlFns *fn, const MoTechGpuSurface *target,
                         const MoTechGlHeld *held, const MoTechGpuPipeline *next);
/** Resolves a scene that the title drew and drops what nothing reads again. */
void motech_gl_end_scene(const MoTechGlFns *fn, const MoTechGlScene *scene);

#endif
