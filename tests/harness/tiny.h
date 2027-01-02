#ifndef MOTECH_TEST_TINY_H
#define MOTECH_TEST_TINY_H

#include <stddef.h>
#include <stdint.h>

/*
 * The Tiny benchmark: it times every frame of a fixed scene, sums the times up, reports them with
 * the time of each stage and judges the processor time against a budget. The game draws the scene
 * with its own renderer and gives its stages their names. The clocks come from the host, so a test
 * needs no clock of the machine. C++ includes this header inside an extern "C" block.
 * A project that fetches MoTech links the motech_testing target to use it.
 */

/* The most stages a renderer can be measured in. */
constexpr size_t MOTECH_TINY_STAGES_MOST = 32;

/* What a run reads of its host. The clocks are required. A host that cannot tell its memory or its
 * load leaves that function null, and the report says that it is unavailable. */
typedef struct MoTechTinyHost {
    uint64_t (*now_ns)(void);     /* a steady clock */
    uint64_t (*cpu_ns)(void);     /* the processor time of the process */
    uint64_t (*peak_bytes)(void); /* the largest resident size of the process */
    double (*load)(void);         /* the load of the machine */
} MoTechTinyHost;

/*
 * What a run measured. Times are in milliseconds. The 1 percent low is the rate over the longest 1
 * percent of the frames.
 */
typedef struct MoTechTinyNumbers {
    size_t frames;
    double least_fps, average_fps, low_fps;
    double p50_ms, p95_ms, p99_ms;
    double cpu_ms;                    /* processor time of an average frame, over all threads */
    double gpu_ms;                    /* GPU time of an average frame */
    double peak_mib;                  /* the largest resident size */
    double load;                      /* the load of the machine at the end of the run */
    bool has_gpu, has_peak, has_load; /* false for a number that nothing measured */
    double cpu_budget_ms;             /* the budget of the run, 0 when it has none */
    bool within_budget;               /* cpu_ms is not over the budget; false without one */
    size_t stage_count;               /* 0 when the stages were not measured */
    double stage_ms[MOTECH_TINY_STAGES_MOST]; /* processor time of each stage of an average frame */
} MoTechTinyNumbers;

/* What a run gave. */
typedef struct MoTechTinyResult {
    MoTechTinyNumbers numbers;
    uint64_t pictures; /* a hash over the first and the last picture */
    size_t triangles;  /* of the last picture */
} MoTechTinyResult;

/* Takes the last picture of a run. Returns false when it could not. */
typedef struct MoTechTinySink {
    bool (*take)(void *self, const uint32_t *pixels, uint32_t width, uint32_t height);
    void *self;
} MoTechTinySink;

/* The time of each stage in nanoseconds and how often the clock was read for it. */
typedef struct MoTechTinyStages {
    uint64_t ns[MOTECH_TINY_STAGES_MOST];
    uint64_t reads[MOTECH_TINY_STAGES_MOST];
} MoTechTinyStages;

/* What a run draws. The renderer reads the clock of the host when it measures its stages. */
typedef struct MoTechTinyRun {
    uint32_t frames, warm; /* every frame, and those before the measure */
    uint32_t width, height;
    size_t stage_count;   /* the stages to measure, 0 for none */
    double cpu_budget_ms; /* the most processor time of an average frame, 0 for no budget */
} MoTechTinyRun;

/* The scene and the renderer of a game. */
typedef struct MoTechTinyScene {
    void *self;
    /* Builds and draws one frame. Returns its width times height pixels, which stay valid until the
     * next call, or null when the frame failed. */
    const uint32_t *(*draw)(void *self, uint32_t frame);
    /* The triangles of the last picture. */
    size_t (*triangles)(void *self);
    /* Adds the stages of the last picture to a sum. Required when the run measures stages. */
    void (*add_stages)(void *self, MoTechTinyStages *sum);
    /* The time of the last frame as the game counts it, such as from one shown frame to the next.
     * Null counts the time of draw. */
    uint64_t (*frame_ns)(void *self);
    /* The GPU time of the last frame. Null when the renderer measures none. */
    uint64_t (*gpu_ns)(void *self);
} MoTechTinyScene;

/*
 * Sums up the times of a run. The call sorts them. It leaves every number that is no rate or time
 * of a frame at 0. Returns false without a frame.
 */
[[nodiscard]] bool motech_tiny_sum(uint64_t *frame_ns, size_t count, MoTechTinyNumbers *out);

/*
 * Draws a run and measures it. The sink takes the last picture, and null takes none. Returns false
 * for a run without a frame to measure, a picture without a side, more stages than the most, a
 * budget below 0, a missing function, and when a frame or the sink failed. A run over its budget
 * still returns true, and within_budget tells the verdict.
 */
[[nodiscard]] bool motech_tiny_run(const MoTechTinyRun *run, const MoTechTinyHost *host,
                                   const MoTechTinyScene *scene, const MoTechTinySink *sink,
                                   MoTechTinyResult *out);

/*
 * Writes the line of the numbers of a run, and one for the stages when it measured them, each stage
 * under its name. Returns false when the text does not fit or a measured stage has no name, and
 * then the text MUST NOT be used.
 */
[[nodiscard]] bool motech_tiny_report(const MoTechTinyNumbers *numbers,
                                      const char *const *stage_names, char *text, size_t cap);

#endif
