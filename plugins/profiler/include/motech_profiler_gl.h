#ifndef MOTECH_PROFILER_GL_H
#define MOTECH_PROFILER_GL_H

#include <stdint.h>

#include "motech/profiler.h"

/**
 * @module The times of the passes of an OpenGL context. A renderer names its passes, a query counts
 * the time of each, and the profiler gets the times some frames later, without a wait. It needs no
 * header of OpenGL, since the host gives the loader. Without MOTECH_PROFILE every macro is an empty
 * expression and the library is empty.
 */

#if MOTECH_PROFILE

/**
 * A function of the driver.
 * @behavior Stands for any function that the loader finds.
 * @invariant The timer casts it to its real type before a call.
 */
typedef void (*MoTechGlPassesFn)(void);

/**
 * The context to time.
 * @behavior Names the loader, the kind of the context and how much is in flight.
 * @invariant Every field but self is required. embedded says that the context is OpenGL ES 3.0,
 * whose timer is GL_EXT_disjoint_timer_query, and not OpenGL 3.3 core.
 */
typedef struct MoTechGlPassesConfig {
    MoTechTableHeader table;
    void *self; /* for load */
    MoTechGlPassesFn (*load)(void *self, const char *name);
    uint32_t frames; /* the most frames whose times have not arrived */
    uint32_t passes; /* the most passes of one frame */
    bool embedded;
} MoTechGlPassesConfig;

/**
 * The timer.
 * @behavior Holds the queries and the names of the passes in flight.
 * @invariant The context is current on the calling thread for every call. A null timer stands for a
 * context without one, and every call takes it and does nothing.
 */
typedef struct MoTechGlPasses MoTechGlPasses;

/**
 * Makes a timer.
 * @behavior Makes the queries of every pass in flight.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument or a count of 0, the refusals of
 * motech_table_check, MOTECH_ERR_UNSUPPORTED for an OpenGL ES context without
 * GL_EXT_disjoint_timer_query, MOTECH_ERR_CONTRACT when the loader lacks a function and
 * MOTECH_ERR_NOMEM. A refused call leaves out unchanged.
 */
[[nodiscard]] int motech_gl_passes_create(const MoTechGlPassesConfig *config, MoTechGlPasses **out);
/**
 * Frees a timer.
 * @behavior Ends the open pass and deletes the queries. Times that have not arrived are lost.
 */
void motech_gl_passes_destroy(MoTechGlPasses *passes);
/**
 * Begins the passes of a frame.
 * @behavior Ends a pass that is still open and reports every frame whose times have arrived. A
 * frame during which the clock of the GPU broke is dropped, and so is a pass whose time is longer
 * than the time since it began, which is an error of the driver. The passes have no sum, since a
 * GPU that draws in tiles does work of one pass behind another. The device that shows the picture
 * reports the time of the whole.
 * @invariant Never waits. Returns MOTECH_ERR_FULL when a pass found no room since the last call or
 * when the GPU is so far behind that this frame has none. Such a frame goes untimed, and the times
 * of the older ones are kept.
 */
[[nodiscard]] int motech_gl_passes_frame(MoTechGlPasses *passes);
/**
 * Reports every frame in flight.
 * @behavior Reports the passes that motech_gl_passes_frame has not reported yet, as a game does
 * before it ends the run.
 * @invariant Returns MOTECH_ERR_CONTRACT when the GPU has not finished them, which glFinish rules
 * out, and otherwise what motech_gl_passes_frame returns.
 */
[[nodiscard]] int motech_gl_passes_collect(MoTechGlPasses *passes);
/**
 * Starts the time of a pass.
 * @behavior Times the commands up to motech_gl_pass_end.
 * @invariant A context counts one elapsed time at once. A pass inside another one is a part of it,
 * and a pass inside a query of other code, such as the one that the GL device runs from its first
 * list to its show, is lost. The site has static storage.
 */
void motech_gl_pass_begin(MoTechGlPasses *passes, const MoTechProfileSite *site);
/**
 * Ends the time of a pass.
 * @behavior Ends the pass that began last.
 */
void motech_gl_pass_end(MoTechGlPasses *passes);

/* Opens a pass at the site `id`. The label is "Noun Verb". Its end may be in another function. */
#define MOTECH_GL_PASS_BEGIN(passes, id, label)                                                    \
    MOTECH_PROFILE_SITE(id, label, MOTECH_PROFILE_TAG_GPU, MOTECH_PROFILE_WALL);                   \
    motech_gl_pass_begin((passes), &(id))
#define MOTECH_GL_PASS_END(passes) motech_gl_pass_end(passes)

#else

#define MOTECH_GL_PASS_BEGIN(passes, id, label) ((void)0)
#define MOTECH_GL_PASS_END(passes) ((void)0)

#endif

#endif
