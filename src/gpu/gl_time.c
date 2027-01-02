#include "gl_time.h"

/**
 * @module The GPU time of a picture of the GL device. A read MUST NOT wait for the GPU, so a time
 * arrives some pictures later. In a profile build each pass and the show also reach the profiler.
 */

/** Counts a break of the GPU clock and gives the breaks so far. */
static uint32_t count_breaks(MoTechGlTime *time, bool broke) {
#if MOTECH_PROFILE
    /* the read of a break clears it, and a title may time its own passes in this context */
    time->breaks = motech_profile_gpu_breaks(broke);
#else
    time->breaks += broke ? 1u : 0u;
#endif
    return time->breaks;
}

#if MOTECH_PROFILE

/** Gives the start of a picture on the clock of the profiler, or 0 when nobody knows it. */
static uint64_t start_of(const MoTechGlTime *time, const MoTechGlTimeFrame *frame) {
    uint64_t start = 0;
    int64_t now = 0;
    if (!time->placed) {
        return 0;
    }
    time->fn->get_query_object_ui64v(frame->start, GLV_QUERY_RESULT, &start);
    time->fn->get_integer_64v(GLV_TIMESTAMP, &now);
    const uint64_t ago = (uint64_t)now - start;
    const uint64_t here = motech_profile_now();
    return ago < here ? here - ago : 0;
}

/** Sends the parts that are passes to the profiler. */
static void send_passes(const MoTechGlTime *time, const MoTechGlTimeFrame *frame) {
    const uint64_t start = start_of(time, frame);
    uint64_t before = 0;
    for (uint32_t i = 0; i < frame->count; i++) {
        if (frame->sites[i]) {
            motech_profile_gpu_pass(frame->sites[i], start == 0 ? 0 : start + before,
                                    frame->times[i]);
        }
        before += frame->times[i];
    }
}

/** True when a picture took no longer than the time since it began. Some drivers give the time
 * since their own start for the first query of a context. */
static bool can_be(const MoTechGlTimeFrame *frame, uint64_t whole) {
    return frame->began == 0 || whole <= motech_profile_now() - frame->began;
}

#endif

/** Reads the parts of a picture and keeps their sum. */
static void keep_time(MoTechGlTime *time, MoTechGlTimeFrame *frame) {
    uint64_t whole = 0;
    for (uint32_t i = 0; i < frame->count; i++) {
        uint64_t ns = 0;
        time->fn->get_query_object_ui64v(frame->queries[i], GLV_QUERY_RESULT, &ns);
#if MOTECH_PROFILE
        frame->times[i] = ns;
#endif
        whole += ns;
    }
#if MOTECH_PROFILE
    if (!can_be(frame, whole)) {
        return;
    }
    send_passes(time, frame);
#endif
    time->ns = whole;
    time->timed = true;
    MOTECH_PROFILE_GPU_TIME(whole);
}

/** Takes the time of a picture when the driver has all of it. A break of the clock voids it. */
static bool take_frame(MoTechGlTime *time, MoTechGlTimeFrame *frame) {
    int32_t ready = 0;
    int32_t disjoint = 0;
    /* the results arrive in order */
    time->fn->get_query_object_iv(frame->queries[frame->count - 1], GLV_QUERY_RESULT_AVAILABLE,
                                  &ready);
    if (!ready) {
        return false;
    }
    if (time->embedded) {
        time->fn->get_integer_v(GLV_GPU_DISJOINT, &disjoint);
    }
    frame->pending = false;
    if (count_breaks(time, disjoint != 0) == frame->breaks) {
        keep_time(time, frame);
    }
    return true;
}

/** Takes what has arrived, the oldest picture first. */
static void take_frames(MoTechGlTime *time) {
    for (uint32_t i = 0; i < MOTECH_GL_TIME_FRAMES; i++) {
        MoTechGlTimeFrame *frame = &time->frames[(time->frame + i) % MOTECH_GL_TIME_FRAMES];
        if (frame->pending && !take_frame(time, frame)) {
            return;
        }
    }
}

/** Begins the query of the next part. */
static void begin_part(MoTechGlTime *time, [[maybe_unused]] const MoTechProfileSite *site) {
    MoTechGlTimeFrame *frame = &time->frames[time->frame];
#if MOTECH_PROFILE
    frame->sites[frame->count] = site;
#endif
    time->fn->begin_query(GLV_TIME_ELAPSED, frame->queries[frame->count]);
    frame->count++;
}

void motech_gl_time_open(MoTechGlTime *time, MoTechGlFns *fn, const MoTechGlHost *host) {
    time->fn = fn;
    time->embedded = host->profile == MOTECH_GL_ES_30;
    time->usable = motech_gl_load_timer(fn, host);
    if (!time->usable) {
        return;
    }
    for (uint32_t i = 0; i < MOTECH_GL_TIME_FRAMES; i++) {
        fn->gen_queries(MOTECH_GL_TIME_PARTS, time->frames[i].queries);
    }
#if MOTECH_PROFILE
    time->placed = motech_gl_load_moments(fn, host);
    for (uint32_t i = 0; i < MOTECH_GL_TIME_FRAMES; i++) {
        fn->gen_queries(1, &time->frames[i].start);
    }
#endif
}

void motech_gl_time_close(MoTechGlTime *time) {
    if (!time->usable) {
        return;
    }
    if (time->open) {
        time->fn->end_query(GLV_TIME_ELAPSED);
    }
    for (uint32_t i = 0; i < MOTECH_GL_TIME_FRAMES; i++) {
        time->fn->delete_queries(MOTECH_GL_TIME_PARTS, time->frames[i].queries);
#if MOTECH_PROFILE
        time->fn->delete_queries(1, &time->frames[i].start);
#endif
    }
}

void motech_gl_time_begin(MoTechGlTime *time) {
    if (!time->usable || time->open || time->missed) {
        return;
    }
    take_frames(time);
    MoTechGlTimeFrame *frame = &time->frames[time->frame];
    if (frame->pending) {
        time->missed = true; /* an unread time is worth more than the one of this picture */
        return;
    }
    frame->count = 0;
    frame->breaks = count_breaks(time, false);
#if MOTECH_PROFILE
    frame->began = motech_profile_now();
    if (time->placed) {
        time->fn->query_counter(frame->start, GLV_TIMESTAMP);
    }
#endif
    begin_part(time, nullptr);
    time->open = true;
}

void motech_gl_time_end(MoTechGlTime *time) {
    time->missed = false;
    if (time->open) {
        time->fn->end_query(GLV_TIME_ELAPSED);
        time->frames[time->frame].pending = true;
        time->frame = (time->frame + 1) % MOTECH_GL_TIME_FRAMES;
        time->open = false;
    }
}

void motech_gl_time_forget(MoTechGlTime *time) {
    time->open = false;
    time->timed = false;
}

int motech_gl_time_read(const MoTechGlTime *time, uint64_t *ns) {
    if (!time->usable) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    if (!time->timed) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *ns = time->ns;
    return MOTECH_OK;
}

#if MOTECH_PROFILE

void motech_gl_time_part(MoTechGlTime *time, const MoTechProfileSite *site) {
    const uint32_t count = time->frames[time->frame].count;
    if (!time->open || count == MOTECH_GL_TIME_PARTS) {
        return;
    }
    time->fn->end_query(GLV_TIME_ELAPSED);
    begin_part(time, count + 1 == MOTECH_GL_TIME_PARTS ? nullptr : site);
}

#endif
