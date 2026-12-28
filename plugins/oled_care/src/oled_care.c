#include "motech_oled_care.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>

/* The bytes of a show that the filter reads. */
constexpr size_t SHOW_BYTES = offsetof(MoTechGpuShow, capture) + sizeof(void *);
/* The sides of the square orbit. */
constexpr uint32_t ORBIT_SIDES = 4;
/* The channels of a quad color that are dimmed: red, green and blue, not alpha. */
constexpr size_t DIMMED_CHANNELS = 3;
/* All channels of a quad color. */
constexpr size_t COLOR_CHANNELS = 4;
/* The mesh vertices that the filter holds for each quad of its capacity. */
constexpr uint32_t VERTICES_PER_QUAD = 4;

/* The settings that ship for Gentle. */
constexpr uint32_t GENTLE_SHIFT_PX = 2;
constexpr float GENTLE_PICTURE_SCALE = 0.95f;
constexpr float GENTLE_OVERLAY_SCALE = 0.9f;
constexpr uint64_t GENTLE_STEP_NS = 30000000000ull;
/* The settings that ship for Strong. */
constexpr uint32_t STRONG_SHIFT_PX = 4;
constexpr float STRONG_PICTURE_SCALE = 0.85f;
constexpr float STRONG_OVERLAY_SCALE = 0.7f;
constexpr uint64_t STRONG_STEP_NS = 15000000000ull;

/** The filter: the driver under it, its settings and the copies that it dims and moves. */
struct MoTechOledHealthFilter {
    MoTechGpuApi inner;
    MoTechGpuApi api;
    MoTechOledCareConfig config;
    uint64_t now_ns;
    const char *refusal; /* why the filter refused the last call, or nullptr */
    MoTechGpuOverlayRun *runs;
    MoTechGpuOverlayQuad *quads;
    MoTechGpuOverlayVertex *vertices;
    uint32_t run_capacity;
    uint32_t quad_capacity;
    uint32_t vertex_capacity;
};

int motech_oled_care_preset(uint32_t mode, MoTechOledCareConfig *out) {
    if (!out || mode > MOTECH_OLED_CARE_STRONG) {
        return MOTECH_ERR_INVALID;
    }
    MoTechOledCareConfig config = {.table = MOTECH_TABLE_HEADER(MoTechOledCareConfig),
                                   .mode = mode,
                                   .shift_px = 0,
                                   .picture_scale = 1.0f,
                                   .overlay_scale = 1.0f,
                                   .step_ns = GENTLE_STEP_NS};
    if (mode == MOTECH_OLED_CARE_GENTLE) {
        config.shift_px = GENTLE_SHIFT_PX;
        config.picture_scale = GENTLE_PICTURE_SCALE;
        config.overlay_scale = GENTLE_OVERLAY_SCALE;
    } else if (mode == MOTECH_OLED_CARE_STRONG) {
        config.shift_px = STRONG_SHIFT_PX;
        config.picture_scale = STRONG_PICTURE_SCALE;
        config.overlay_scale = STRONG_OVERLAY_SCALE;
        config.step_ns = STRONG_STEP_NS;
    }
    *out = config;
    return MOTECH_OK;
}

/** True for a factor in range. A NaN fails. */
static bool scale_ok(float scale) {
    return scale >= MOTECH_OLED_CARE_MIN_SCALE && scale <= 1.0f;
}

int motech_oled_care_set_config(MoTechOledHealthFilter *filter,
                                const MoTechOledCareConfig *config) {
    if (!filter || !config) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&config->table,
                                MOTECH_TABLE_BYTES_THROUGH(MoTechOledCareConfig, step_ns));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool named = config->mode <= MOTECH_OLED_CARE_STRONG;
    bool orbit = config->shift_px <= MOTECH_OLED_CARE_MAX_SHIFT_PX &&
                 config->step_ns >= MOTECH_OLED_CARE_MIN_STEP_NS &&
                 config->step_ns <= MOTECH_OLED_CARE_MAX_STEP_NS;
    bool scales = scale_ok(config->picture_scale) && scale_ok(config->overlay_scale);
    if (!named || !orbit || !scales) {
        return MOTECH_ERR_INVALID;
    }
    filter->config = *config;
    return MOTECH_OK;
}

int motech_oled_care_set_time(MoTechOledHealthFilter *filter, uint64_t now_ns) {
    if (!filter) {
        return MOTECH_ERR_INVALID;
    }
    filter->now_ns = now_ns;
    return MOTECH_OK;
}

/** A place of the orbit, in pixels away from where the caller put dest. */
typedef struct Offset {
    int32_t x, y;
} Offset;

/** The radius that the settings and the size of dest allow. */
static int32_t orbit_radius(const MoTechOledCareConfig *config, MoTechGpuRect dest) {
    int32_t side = dest.width < dest.height ? dest.width : dest.height;
    int32_t room = side > 0 ? side / MOTECH_OLED_CARE_SHIFT_DIVISOR : 0;
    int32_t wanted = (int32_t)config->shift_px;
    return room < wanted ? room : wanted;
}

/** The place on the edge of a square of `radius`, one pixel further in every step. */
static Offset orbit_offset(int32_t radius, uint64_t step) {
    if (radius == 0) {
        return (Offset){0, 0};
    }
    int32_t side = radius * 2;
    int32_t at = (int32_t)(step % (uint64_t)((uint32_t)side * ORBIT_SIDES));
    int32_t along = at % side;
    switch (at / side) {
    case 0:
        return (Offset){along - radius, -radius};
    case 1:
        return (Offset){radius, along - radius};
    case 2:
        return (Offset){radius - along, radius};
    default:
        return (Offset){-radius, radius - along};
    }
}

/** Moves a coordinate, or keeps it when the move would leave int32_t. */
static int32_t shifted(int32_t at, int32_t by) {
    int64_t moved = (int64_t)at + by;
    return moved >= INT32_MIN && moved <= INT32_MAX ? (int32_t)moved : at;
}

/** Records why the filter refused and returns the status. */
static int refuse(MoTechOledHealthFilter *filter, int status, const char *reason) {
    filter->refusal = reason;
    return status;
}

/** True when every channel of a color is finite. */
static bool color_finite(const float *color) {
    bool finite = true;
    for (size_t i = 0; i < COLOR_CHANNELS; i++) {
        finite = finite && isfinite(color[i]);
    }
    return finite;
}

/** Dims a color, or refuses one that is not finite. */
static int dim_color(MoTechOledHealthFilter *filter, float *color) {
    if (!color_finite(color)) {
        return refuse(filter, MOTECH_ERR_INVALID, "an overlay color is not finite");
    }
    for (size_t c = 0; c < DIMMED_CHANNELS; c++) {
        color[c] *= filter->config.overlay_scale;
    }
    return MOTECH_OK;
}

/** What the runs of a show have taken of the room of the filter. */
typedef struct Room {
    size_t quads, vertices;
} Room;

/** Copies the quads of one run with their color dimmed. */
static int dim_quads(MoTechOledHealthFilter *filter, MoTechGpuOverlayRun *run, Room *used) {
    if (run->quad_count > 0 && !run->quads) {
        return refuse(filter, MOTECH_ERR_INVALID, "the quads of an overlay run are missing");
    }
    if (run->quad_count > filter->quad_capacity - used->quads) {
        return refuse(filter, MOTECH_ERR_FULL, "the overlay has more quads than the filter holds");
    }
    MoTechGpuOverlayQuad *out = &filter->quads[used->quads];
    int rc = MOTECH_OK;
    for (size_t i = 0; i < run->quad_count && rc == MOTECH_OK; i++) {
        out[i] = run->quads[i];
        rc = dim_color(filter, out[i].color);
    }
    run->quads = out;
    used->quads += run->quad_count;
    return rc;
}

/** Copies the vertices of one run with their color dimmed. The indices stay those of the caller. */
static int dim_vertices(MoTechOledHealthFilter *filter, MoTechGpuOverlayRun *run, Room *used) {
    if (run->vertex_count > 0 && !run->vertices) {
        return refuse(filter, MOTECH_ERR_INVALID, "the vertices of an overlay run are missing");
    }
    if (run->vertex_count > filter->vertex_capacity - used->vertices) {
        return refuse(filter, MOTECH_ERR_FULL,
                      "the overlay has more vertices than the filter holds");
    }
    MoTechGpuOverlayVertex *out = &filter->vertices[used->vertices];
    int rc = MOTECH_OK;
    for (size_t i = 0; i < run->vertex_count && rc == MOTECH_OK; i++) {
        out[i] = run->vertices[i];
        rc = dim_color(filter, out[i].color);
    }
    run->vertices = out;
    used->vertices += run->vertex_count;
    return rc;
}

/** Points the show at a dimmed copy of its overlay. */
static int dim_overlay(MoTechOledHealthFilter *filter, MoTechGpuShow *show) {
    if (!show->overlay) {
        return refuse(filter, MOTECH_ERR_INVALID, "the overlay is missing");
    }
    if (show->overlay_count > filter->run_capacity) {
        return refuse(filter, MOTECH_ERR_FULL, "the overlay has more runs than the filter holds");
    }
    Room used = {0};
    for (size_t i = 0; i < show->overlay_count; i++) {
        filter->runs[i] = show->overlay[i];
        int rc = dim_quads(filter, &filter->runs[i], &used);
        if (rc == MOTECH_OK) {
            rc = dim_vertices(filter, &filter->runs[i], &used);
        }
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    show->overlay = filter->runs;
    return MOTECH_OK;
}

/** Writes the show that the device gets in place of the one of the caller. */
static int care_for(MoTechOledHealthFilter *filter, const MoTechGpuShow *show, MoTechGpuShow *out) {
    if (!(show->brightness >= 0.0f && show->brightness <= 1.0f)) {
        return refuse(filter, MOTECH_ERR_INVALID, "the brightness is not from 0 to 1");
    }
    *out = *show;
    out->table.struct_size = (uint32_t)sizeof *out;
    out->brightness = show->brightness * filter->config.picture_scale;
    int32_t radius = orbit_radius(&filter->config, show->dest);
    Offset offset = orbit_offset(radius, filter->now_ns / filter->config.step_ns);
    out->dest.x = shifted(show->dest.x, offset.x);
    out->dest.y = shifted(show->dest.y, offset.y);
    /* also at a scale of 1, so that an overlay is checked the same at every setting */
    return show->overlay_count > 0 ? dim_overlay(filter, out) : MOTECH_OK;
}

/** The show callback. */
static int filter_show(void *self, const MoTechGpuShow *show) {
    MoTechOledHealthFilter *filter = (MoTechOledHealthFilter *)self;
    if (!filter) {
        return MOTECH_ERR_INVALID;
    }
    filter->refusal = nullptr;
    if (filter->config.mode == MOTECH_OLED_CARE_OFF) {
        return filter->inner.show(filter->inner.self, show);
    }
    int rc = show ? motech_table_check(&show->table, SHOW_BYTES) : MOTECH_ERR_INVALID;
    if (!show || rc != MOTECH_OK) {
        return refuse(filter, rc, "the show is missing or its prefix is refused");
    }
    MoTechGpuShow cared;
    rc = care_for(filter, show, &cared);
    if (rc == MOTECH_OK) {
        return filter->inner.show(filter->inner.self, &cared);
    }
    if (show->capture && show->capture->done) {
        show->capture->done(show->capture->user, rc);
    }
    return rc;
}

/** The replay callback. */
static int filter_replay(void *self, const MoTechGpuList *list) {
    MoTechOledHealthFilter *filter = (MoTechOledHealthFilter *)self;
    if (!filter) {
        return MOTECH_ERR_INVALID;
    }
    filter->refusal = nullptr;
    return filter->inner.replay(filter->inner.self, list);
}

/** The limits callback. */
static int filter_limits(void *self, MoTechGpuLimits *out) {
    const MoTechOledHealthFilter *filter = (const MoTechOledHealthFilter *)self;
    return filter ? filter->inner.limits(filter->inner.self, out) : MOTECH_ERR_INVALID;
}

/** The gpu_time callback. */
static int filter_gpu_time(void *self, uint64_t *ns) {
    const MoTechOledHealthFilter *filter = (const MoTechOledHealthFilter *)self;
    return filter ? filter->inner.gpu_time(filter->inner.self, ns) : MOTECH_ERR_INVALID;
}

/** The forget callback. */
static void filter_forget(void *self) {
    MoTechOledHealthFilter *filter = (MoTechOledHealthFilter *)self;
    if (filter) {
        filter->refusal = nullptr;
        filter->inner.forget(filter->inner.self);
    }
}

/** The error callback. A refusal of the filter wins, because the device never saw that call. */
static const char *filter_error(void *self) {
    const MoTechOledHealthFilter *filter = (const MoTechOledHealthFilter *)self;
    if (!filter) {
        return "there is no filter";
    }
    return filter->refusal ? filter->refusal : filter->inner.error(filter->inner.self);
}

int motech_oled_care_create(const MoTechGpuApi *inner, uint32_t run_capacity,
                            uint32_t quad_capacity, MoTechOledHealthFilter **out) {
    bool runs_ok = run_capacity >= 1 && run_capacity <= MOTECH_OLED_CARE_MAX_RUNS;
    bool quads_ok = quad_capacity >= 1 && quad_capacity <= MOTECH_OLED_CARE_MAX_QUADS;
    if (!out || !runs_ok || !quads_ok) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_gpu_api_check(inner);
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechOledHealthFilter *filter = calloc(1, sizeof *filter);
    if (!filter) {
        return MOTECH_ERR_NOMEM;
    }
    filter->runs = calloc(run_capacity, sizeof *filter->runs);
    filter->quads = calloc(quad_capacity, sizeof *filter->quads);
    filter->vertex_capacity = quad_capacity * VERTICES_PER_QUAD;
    filter->vertices = calloc(filter->vertex_capacity, sizeof *filter->vertices);
    if (!filter->runs || !filter->quads || !filter->vertices) {
        motech_oled_care_destroy(filter);
        return MOTECH_ERR_NOMEM;
    }
    filter->run_capacity = run_capacity;
    filter->quad_capacity = quad_capacity;
    filter->inner = *inner;
    filter->api = (MoTechGpuApi){.table = MOTECH_TABLE_HEADER(MoTechGpuApi),
                                 .self = filter,
                                 .replay = filter_replay,
                                 .show = filter_show,
                                 .limits = filter_limits,
                                 .gpu_time = filter_gpu_time,
                                 .forget = filter_forget,
                                 .error = filter_error};
    rc = motech_oled_care_preset(MOTECH_OLED_CARE_OFF, &filter->config);
    if (rc != MOTECH_OK) {
        motech_oled_care_destroy(filter);
        return rc;
    }
    *out = filter;
    return MOTECH_OK;
}

void motech_oled_care_destroy(MoTechOledHealthFilter *filter) {
    if (filter) {
        free(filter->runs);
        free(filter->quads);
        free(filter->vertices);
        free(filter);
    }
}

const MoTechGpuApi *motech_oled_care_api(const MoTechOledHealthFilter *filter) {
    return filter ? &filter->api : nullptr;
}
