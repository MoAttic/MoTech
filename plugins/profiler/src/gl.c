#include "motech_profiler_gl.h"

/*
 * The times of the passes of an OpenGL context. Each pass has a query of its elapsed time and one
 * of the moment that it starts. The frames in flight form a ring, and the driver is only asked
 * whether a result is there, so nothing waits for the GPU.
 */

#if MOTECH_PROFILE

#include <stdlib.h>
#include <string.h>

/** Values of the GL headers. */
enum GlValue : uint32_t {
    GL_EXTENSION_NAMES = 0x1F03,
    GL_COUNTER_BITS = 0x8864,
    GL_CURRENT = 0x8865,
    GL_RESULT = 0x8866,
    GL_RESULT_AVAILABLE = 0x8867,
    GL_ELAPSED = 0x88BF,
    GL_MOMENT = 0x8E28,
    GL_DISJOINT = 0x8FBB
};

/** The longest function name with its suffix and its end. */
enum { NAME_BYTES = 48 };

/** The functions of the driver that the timer calls. */
typedef struct Driver {
    const uint8_t *(*get_string)(uint32_t);
    void (*get_integer)(uint32_t, int32_t *);
    void (*get_integer_64)(uint32_t, int64_t *);
    void (*make)(int32_t, uint32_t *);
    void (*drop)(int32_t, const uint32_t *);
    void (*begin)(uint32_t, uint32_t);
    void (*end)(uint32_t);
    void (*mark)(uint32_t, uint32_t);
    void (*get_query)(uint32_t, uint32_t, int32_t *);
    void (*get_state)(uint32_t, uint32_t, int32_t *);
    void (*get_time)(uint32_t, uint32_t, uint64_t *);
} Driver;

/** One function, the member that holds it, and whether ES has it under a suffix. */
typedef struct Row {
    const char *name;
    size_t offset;
    bool extension;
} Row;

static_assert(sizeof(MoTechGlPassesFn) == sizeof(((Driver *)nullptr)->end),
              "every function pointer has one size");

static const Row ROWS[] = {{"glGetString", offsetof(Driver, get_string), false},
                           {"glGetIntegerv", offsetof(Driver, get_integer), false},
                           {"glGetInteger64v", offsetof(Driver, get_integer_64), false},
                           {"glGenQueries", offsetof(Driver, make), true},
                           {"glDeleteQueries", offsetof(Driver, drop), true},
                           {"glBeginQuery", offsetof(Driver, begin), true},
                           {"glEndQuery", offsetof(Driver, end), true},
                           {"glQueryCounter", offsetof(Driver, mark), true},
                           {"glGetQueryiv", offsetof(Driver, get_query), true},
                           {"glGetQueryObjectiv", offsetof(Driver, get_state), true},
                           {"glGetQueryObjectui64v", offsetof(Driver, get_time), true}};

/** One pass and its queries. */
typedef struct Pass {
    const MoTechProfileSite *site;
    uint32_t elapsed, moment;
    uint64_t began; /* on the clock of the profiler */
} Pass;

/** The passes of one frame. */
typedef struct Frame {
    Pass *passes;
    uint32_t count;
    uint32_t breaks; /* the breaks of the GPU clock before it */
    bool waits;      /* ended, and its times have not been read */
} Frame;

/** The timer of one context. */
struct MoTechGlPasses {
    Driver driver;
    Frame *ring;
    Pass *passes; /* of every frame */
    uint32_t frames, room;
    uint32_t at;    /* the frame that records, or the oldest one in flight */
    uint32_t depth; /* the passes begun and not ended */
    bool embedded;
    bool placed;    /* the context tells moments too */
    bool recording; /* this frame has room */
    bool open;      /* a query runs */
    bool lost;      /* a pass found no room */
};

/** Finds one function of the driver. */
static bool load_row(Driver *driver, const MoTechGlPassesConfig *c, const Row *row) {
    static const char SUFFIX[] = "EXT";
    char name[NAME_BYTES] = {0};
    const size_t length = strlen(row->name);
    memcpy(name, row->name, length);
    if (c->embedded && row->extension) {
        memcpy(name + length, SUFFIX, sizeof SUFFIX);
    }
    const MoTechGlPassesFn found = c->load(c->self, name);
    memcpy((unsigned char *)driver + row->offset, (const void *)&found, sizeof found);
    return found != nullptr;
}

/** Finds the functions of the driver, once the context is known to have the timer. */
static int load(Driver *driver, const MoTechGlPassesConfig *c) {
    if (!load_row(driver, c, &ROWS[0])) {
        return MOTECH_ERR_CONTRACT;
    }
    if (c->embedded) {
        const char *listed = (const char *)driver->get_string(GL_EXTENSION_NAMES);
        if (!listed || !strstr(listed, "GL_EXT_disjoint_timer_query")) {
            return MOTECH_ERR_UNSUPPORTED;
        }
    }
    for (size_t i = 1; i < sizeof ROWS / sizeof ROWS[0]; i++) {
        if (!load_row(driver, c, &ROWS[i])) {
            return MOTECH_ERR_CONTRACT;
        }
    }
    return MOTECH_OK;
}

/** Checks the fields of a configuration. */
static int check_config(const MoTechGlPassesConfig *c) {
    if (!c) {
        return MOTECH_ERR_INVALID;
    }
    const int rc =
        motech_table_check(&c->table, MOTECH_TABLE_BYTES_THROUGH(MoTechGlPassesConfig, embedded));
    if (rc != MOTECH_OK) {
        return rc;
    }
    return c->load && c->frames > 0 && c->passes > 0 ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** Makes the ring of a zeroed timer and its queries. */
static int open_timer(MoTechGlPasses *p, const MoTechGlPassesConfig *c) {
    const int rc = load(&p->driver, c);
    if (rc != MOTECH_OK) {
        return rc;
    }
    p->ring = (Frame *)calloc(c->frames, sizeof(Frame));
    p->passes = (Pass *)calloc((size_t)c->frames * c->passes, sizeof(Pass));
    if (!p->ring || !p->passes) {
        return MOTECH_ERR_NOMEM;
    }
    p->frames = c->frames;
    p->room = c->passes;
    for (uint32_t i = 0; i < p->frames; i++) {
        p->ring[i].passes = p->passes + (size_t)i * p->room;
        for (uint32_t k = 0; k < p->room; k++) {
            p->driver.make(1, &p->ring[i].passes[k].elapsed);
            p->driver.make(1, &p->ring[i].passes[k].moment);
        }
    }
    int32_t bits = 0;
    p->driver.get_query(GL_MOMENT, GL_COUNTER_BITS, &bits);
    p->placed = bits > 0;
    p->embedded = c->embedded;
    p->recording = true;
    p->ring[0].breaks = motech_profile_gpu_breaks(false);
    return MOTECH_OK;
}

/** Frees the memory of a timer. */
static void free_timer(MoTechGlPasses *p) {
    free(p->ring);
    free(p->passes);
    free(p);
}

int motech_gl_passes_create(const MoTechGlPassesConfig *config, MoTechGlPasses **out) {
    int rc = out ? check_config(config) : MOTECH_ERR_INVALID;
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechGlPasses *passes = (MoTechGlPasses *)calloc(1, sizeof(MoTechGlPasses));
    if (!passes) {
        return MOTECH_ERR_NOMEM;
    }
    rc = open_timer(passes, config);
    if (rc != MOTECH_OK) {
        free_timer(passes); /* every refusal comes before the first query */
        return rc;
    }
    *out = passes;
    return MOTECH_OK;
}

/** Ends the query that runs. */
static void end_query(MoTechGlPasses *p) {
    if (p->open) {
        p->driver.end(GL_ELAPSED);
        p->open = false;
    }
}

void motech_gl_passes_destroy(MoTechGlPasses *passes) {
    if (!passes) {
        return;
    }
    end_query(passes);
    for (size_t i = 0; i < (size_t)passes->frames * passes->room; i++) {
        passes->driver.drop(1, &passes->passes[i].elapsed);
        passes->driver.drop(1, &passes->passes[i].moment);
    }
    free_timer(passes);
}

/** Gives the time since the GPU was at the start of a pass. */
static uint64_t age_of(const MoTechGlPasses *p, const Pass *pass, int64_t now) {
    uint64_t moment = 0;
    p->driver.get_time(pass->moment, GL_RESULT, &moment);
    return (uint64_t)now - moment;
}

/** Sends the passes of a frame to the profiler. */
static void report(const MoTechGlPasses *p, const Frame *frame) {
    int64_t now = 0;
    if (p->placed) {
        p->driver.get_integer_64(GL_MOMENT, &now);
    }
    const uint64_t here = motech_profile_now();
    for (uint32_t i = 0; i < frame->count; i++) {
        const Pass *pass = &frame->passes[i];
        uint64_t ns = 0;
        p->driver.get_time(pass->elapsed, GL_RESULT, &ns);
        if (ns > here - pass->began) {
            continue; /* some drivers give their own age for the first query of a context */
        }
        const uint64_t age = p->placed ? age_of(p, pass, now) : here;
        motech_profile_gpu_pass(pass->site, age < here ? here - age : 0, ns);
    }
}

/** Reports a frame when the driver has all its times. False when it has not. */
static bool take(const MoTechGlPasses *p, Frame *frame) {
    int32_t ready = 0;
    int32_t disjoint = 0;
    /* the results arrive in order */
    p->driver.get_state(frame->passes[frame->count - 1].elapsed, GL_RESULT_AVAILABLE, &ready);
    if (!ready) {
        return false;
    }
    if (p->embedded) {
        p->driver.get_integer(GL_DISJOINT, &disjoint);
    }
    /* A read clears the flag, so other code in this context may have seen the break first. */
    if (motech_profile_gpu_breaks(disjoint != 0) == frame->breaks) {
        report(p, frame);
    }
    frame->waits = false;
    return true;
}

/** Ends the frame that records, reports what has arrived and opens the next frame if it has room.
 * True when no frame is in flight any more. */
static bool turn(MoTechGlPasses *p) {
    end_query(p);
    p->depth = 0;
    if (p->recording && p->ring[p->at].count > 0) {
        p->ring[p->at].waits = true;
        p->at = (p->at + 1) % p->frames;
    }
    bool arrived = true;
    for (uint32_t i = 0; i < p->frames && arrived; i++) { /* the oldest one first */
        Frame *frame = &p->ring[(p->at + i) % p->frames];
        arrived = !frame->waits || take(p, frame);
    }
    Frame *next = &p->ring[p->at];
    p->recording = !next->waits;
    if (p->recording) {
        next->count = 0;
        next->breaks = motech_profile_gpu_breaks(false);
    }
    return arrived;
}

/** Says once that a pass or this frame found no room. */
static int take_lost(MoTechGlPasses *p) {
    const bool lost = p->lost || !p->recording;
    p->lost = false;
    return lost ? MOTECH_ERR_FULL : MOTECH_OK;
}

int motech_gl_passes_frame(MoTechGlPasses *passes) {
    if (!passes) {
        return MOTECH_OK;
    }
    (void)turn(passes); /* a frame that is not there yet is asked for again */
    return take_lost(passes);
}

int motech_gl_passes_collect(MoTechGlPasses *passes) {
    if (!passes) {
        return MOTECH_OK;
    }
    return turn(passes) ? take_lost(passes) : MOTECH_ERR_CONTRACT;
}

void motech_gl_pass_begin(MoTechGlPasses *passes, const MoTechProfileSite *site) {
    if (!passes || passes->depth++ > 0 || !passes->recording) {
        return;
    }
    Frame *frame = &passes->ring[passes->at];
    int32_t running = 0;
    passes->driver.get_query(GL_ELAPSED, GL_CURRENT, &running);
    if (running != 0 || frame->count == passes->room) {
        passes->lost = true;
        return;
    }
    Pass *pass = &frame->passes[frame->count++];
    pass->site = site;
    pass->began = motech_profile_now();
    if (passes->placed) {
        passes->driver.mark(pass->moment, GL_MOMENT);
    }
    passes->driver.begin(GL_ELAPSED, pass->elapsed);
    passes->open = true;
}

void motech_gl_pass_end(MoTechGlPasses *passes) {
    if (passes && passes->depth > 0 && --passes->depth == 0) {
        end_query(passes);
    }
}

#endif
