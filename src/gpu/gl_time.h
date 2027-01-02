#ifndef MOTECH_GPU_GL_TIME_H
#define MOTECH_GPU_GL_TIME_H

#include "gl_api.h"
#include "motech/profiler.h"

/*
 * The GPU time of a picture, from its first list to the end of its show. A context runs one elapsed
 * time query at a time, so a profile build cuts the picture into parts end to end, and each part
 * with a site is a pass for the profiler. A GPU that draws in tiles works on several parts at once,
 * so their times have no sum. The moments of both ends give the time of the picture. A context
 * without moments keeps one query for the picture, and so does every build without the profiler.
 */
#if MOTECH_PROFILE
/** The pictures in flight and the most parts of one. */
enum { MOTECH_GL_TIME_FRAMES = 4, MOTECH_GL_TIME_PARTS = 256 };
#else
/** The pictures in flight, each with one part. */
enum { MOTECH_GL_TIME_FRAMES = 2, MOTECH_GL_TIME_PARTS = 1 };
#endif

/** One picture in flight. */
typedef struct MoTechGlTimeFrame {
    bool pending;    /* ended, and not read yet */
    uint32_t count;  /* the parts begun */
    uint32_t breaks; /* the breaks of the GPU clock before it */
    uint32_t queries[MOTECH_GL_TIME_PARTS];
#if MOTECH_PROFILE
    bool named; /* a pass was in the one part of a context without moments */
    uint32_t moments[MOTECH_GL_TIME_PARTS + 1]; /* queries: the start of each part, the end */
    uint64_t began;                             /* on the clock of the profiler */
    const MoTechProfileSite *sites[MOTECH_GL_TIME_PARTS];
#endif
} MoTechGlTimeFrame;

/** The timer of a device. */
typedef struct MoTechGlTime {
    const MoTechGlFns *fn;
    bool usable, embedded;
    bool open;   /* a picture is timed now */
    bool missed; /* the picture began without room and goes untimed */
    bool timed;  /* ns holds a time */
    uint64_t ns;
    uint32_t frame;  /* the one that records, or the oldest one in flight */
    uint32_t breaks; /* of the GPU clock */
#if MOTECH_PROFILE
    bool placed; /* the context tells moments too */
#endif
    MoTechGlTimeFrame frames[MOTECH_GL_TIME_FRAMES];
} MoTechGlTime;

/** Loads the timer into the functions of a device and makes its queries. The functions outlive it.
 */
void motech_gl_time_open(MoTechGlTime *time, MoTechGlFns *fn, const MoTechGlHost *host);
/** Deletes the queries. */
void motech_gl_time_close(MoTechGlTime *time);
/** Starts to time a picture, unless one is timed already, and takes the times that have arrived. */
void motech_gl_time_begin(MoTechGlTime *time);
/** Ends the time of a picture. */
void motech_gl_time_end(MoTechGlTime *time);
/** Drops the picture that is timed, without a call of the driver. */
void motech_gl_time_forget(MoTechGlTime *time);
/** Gives the time of the last picture whose result has arrived. */
int motech_gl_time_read(const MoTechGlTime *time, uint64_t *ns);

#if MOTECH_PROFILE

/**
 * Starts the next part of the picture, a pass with a site or the work between passes without one.
 * The last part takes all the rest, so a pass past it is in the time of the picture alone. Without
 * moments a picture with one pass has the name of it, and one with more has none.
 */
void motech_gl_time_part(MoTechGlTime *time, const MoTechProfileSite *site);

#define MOTECH_GL_TIME_PASS_BEGIN(time, id, label)                                                 \
    MOTECH_PROFILE_SITE(id, label, MOTECH_PROFILE_TAG_GPU, MOTECH_PROFILE_WALL);                   \
    motech_gl_time_part((time), &(id))
#define MOTECH_GL_TIME_PASS_END(time) motech_gl_time_part((time), nullptr)

#else

#define MOTECH_GL_TIME_PASS_BEGIN(time, id, label) ((void)0)
#define MOTECH_GL_TIME_PASS_END(time) ((void)0)

#endif

#endif
