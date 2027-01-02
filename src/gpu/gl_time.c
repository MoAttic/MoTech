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

/** Reads the moment at the start of a part, or at the end of the last one. */
static uint64_t moment_of(const MoTechGlTime *time, const MoTechGlTimeFrame *frame, uint32_t part) {
    uint64_t moment = 0;
    time->fn->get_query_object_ui64v(frame->moments[part], GLV_QUERY_RESULT, &moment);
    return moment;
}

/** Sends the parts that are passes to the profiler, each at its place on the clock of the profiler.
 * A time longer than the one since the picture began is an error of the driver and is dropped. */
static void send_passes(const MoTechGlTime *time, const MoTechGlTimeFrame *frame) {
    int64_t now = 0;
    if (time->placed) {
        time->fn->get_integer_64v(GLV_TIMESTAMP, &now);
    }
    const uint64_t here = motech_profile_now();
    for (uint32_t i = 0; i < frame->count; i++) {
        uint64_t ns = 0;
        if (!frame->sites[i]) {
            continue;
        }
        time->fn->get_query_object_ui64v(frame->queries[i], GLV_QUERY_RESULT, &ns);
        const uint64_t ago = time->placed ? (uint64_t)now - moment_of(time, frame, i) : here;
        if (ns <= here - frame->began) {
            motech_profile_gpu_pass(frame->sites[i], ago < here ? here - ago : 0, ns);
        }
    }
}

#endif

/** Reads the time of a whole picture. */
static uint64_t whole_of(const MoTechGlTime *time, const MoTechGlTimeFrame *frame) {
    uint64_t ns = 0;
#if MOTECH_PROFILE
    if (time->placed) {
        return moment_of(time, frame, frame->count) - moment_of(time, frame, 0);
    }
#endif
    time->fn->get_query_object_ui64v(frame->queries[0], GLV_QUERY_RESULT, &ns);
    return ns;
}

/** Keeps the time of a picture and sends its passes to the profiler. */
static void keep_time(MoTechGlTime *time, const MoTechGlTimeFrame *frame) {
    const uint64_t whole = whole_of(time, frame);
#if MOTECH_PROFILE
    send_passes(time, frame);
    /* Some drivers give their own age for the first query of a context. */
    if (frame->began != 0 && whole > motech_profile_now() - frame->began) {
        return;
    }
#endif
    time->ns = whole;
    time->timed = true;
    MOTECH_PROFILE_GPU_TIME(whole);
}

/** True when the driver has every result of a picture. They arrive in order. */
static bool has_results(const MoTechGlTime *time, const MoTechGlTimeFrame *frame) {
    int32_t ready = 0;
    uint32_t last = frame->queries[frame->count - 1];
#if MOTECH_PROFILE
    last = time->placed ? frame->moments[frame->count] : last;
#endif
    time->fn->get_query_object_iv(last, GLV_QUERY_RESULT_AVAILABLE, &ready);
    return ready != 0;
}

/** Takes the time of a picture when the driver has all of it. A break of the clock voids it. */
static bool take_frame(MoTechGlTime *time, MoTechGlTimeFrame *frame) {
    int32_t disjoint = 0;
    if (!has_results(time, frame)) {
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

#if MOTECH_PROFILE

/** Marks the moment between two parts, or at an end of the picture. */
static void mark_moment(const MoTechGlTime *time, const MoTechGlTimeFrame *frame) {
    if (time->placed) {
        time->fn->query_counter(frame->moments[frame->count], GLV_TIMESTAMP);
    }
}

#endif

/** Begins the query of the next part. */
static void begin_part(MoTechGlTime *time, [[maybe_unused]] const MoTechProfileSite *site) {
    MoTechGlTimeFrame *frame = &time->frames[time->frame];
#if MOTECH_PROFILE
    mark_moment(time, frame);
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
        fn->gen_queries(MOTECH_GL_TIME_PARTS + 1, time->frames[i].moments);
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
        time->fn->delete_queries(MOTECH_GL_TIME_PARTS + 1, time->frames[i].moments);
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
    frame->named = false;
#endif
    begin_part(time, nullptr);
    time->open = true;
}

void motech_gl_time_end(MoTechGlTime *time) {
    time->missed = false;
    if (time->open) {
        time->fn->end_query(GLV_TIME_ELAPSED);
#if MOTECH_PROFILE
        mark_moment(time, &time->frames[time->frame]);
#endif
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

/** Names the one part of a context without moments after its pass, unless it holds more of them. */
static void name_whole(MoTechGlTimeFrame *frame, const MoTechProfileSite *site) {
    if (site) {
        frame->sites[0] = frame->named ? nullptr : site;
        frame->named = true;
    }
}

void motech_gl_time_part(MoTechGlTime *time, const MoTechProfileSite *site) {
    MoTechGlTimeFrame *frame = &time->frames[time->frame];
    if (!time->open || frame->count == MOTECH_GL_TIME_PARTS) {
        return;
    }
    if (!time->placed) {
        name_whole(frame, site);
        return;
    }
    time->fn->end_query(GLV_TIME_ELAPSED);
    begin_part(time, frame->count + 1 == MOTECH_GL_TIME_PARTS ? nullptr : site);
}

#endif
