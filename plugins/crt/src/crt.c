#include "motech_crt.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>

/* The bytes of a show that the filter reads. */
constexpr size_t SHOW_BYTES = offsetof(MoTechGpuShow, capture) + sizeof(void *);

/* The lines that ship: a picture of 2160 rows gives nine to each. */
constexpr uint32_t SHIPPED_LINES = 2160 / 9;
/* The depth that ships, in percent. */
constexpr uint32_t SHIPPED_DEPTH = 35;

/* One whole wave of the cosine, in radians. */
constexpr double WAVE = 6.283185307179586;
/* The gamma of the output, which turns a share of the light into a factor of a color. */
constexpr double GAMMA = 2.2;
/* A whole share in percent. */
constexpr double WHOLE = 100.0;
/* The largest alpha of a texel and its place in it. */
constexpr double MOST_ALPHA = 255.0;
constexpr uint32_t ALPHA_SHIFT = 24;
/* The place of the rows in a texture key. The depth lies below them. */
constexpr uint32_t KEY_ROWS_SHIFT = 8;

/** The filter: the driver under it, its settings and the overlay that it sends. */
struct MoTechCrtFilter {
    MoTechGpuApi inner;
    MoTechGpuApi api;
    MoTechCrtConfig config;
    const char *refusal; /* why the filter refused the last call, or nullptr */
    uint64_t key;        /* of the texels, or 0 before the first line is painted */
    uint32_t texels[MOTECH_CRT_MAX_ROWS];
    MoTechGpuOverlayQuad quad;
    uint32_t run_capacity;
    MoTechGpuOverlayRun runs[]; /* those of the title and then the lines */
};

uint32_t motech_crt_rows(int32_t height, uint32_t lines) {
    if (height < 1 || lines < 1) {
        return 0;
    }
    uint64_t rows = ((uint64_t)height * 2 + lines) / ((uint64_t)lines * 2);
    return rows > MOTECH_CRT_MIN_ROWS ? (uint32_t)rows : MOTECH_CRT_MIN_ROWS;
}

double motech_crt_row_light(uint32_t row, uint32_t rows, uint32_t depth) {
    if (rows == 0) {
        return 1.0;
    }
    double at = (row % rows + 0.5) / rows;
    return 1.0 - depth / WHOLE * (0.5 + 0.5 * cos(WAVE * at));
}

int motech_crt_preset(uint32_t mode, MoTechCrtConfig *out) {
    if (!out || mode > MOTECH_CRT_ON) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechCrtConfig){.table = MOTECH_TABLE_HEADER(MoTechCrtConfig),
                             .mode = mode,
                             .lines = SHIPPED_LINES,
                             .depth = SHIPPED_DEPTH};
    return MOTECH_OK;
}

int motech_crt_set_config(MoTechCrtFilter *filter, const MoTechCrtConfig *config) {
    if (!filter || !config) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&config->table, MOTECH_TABLE_BYTES_THROUGH(MoTechCrtConfig, depth));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool lines = config->lines >= MOTECH_CRT_MIN_LINES && config->lines <= MOTECH_CRT_MAX_LINES;
    bool depth = config->depth >= MOTECH_CRT_MIN_DEPTH && config->depth <= MOTECH_CRT_MAX_DEPTH;
    if (config->mode > MOTECH_CRT_ON || !lines || !depth) {
        return MOTECH_ERR_INVALID;
    }
    filter->config = *config;
    return MOTECH_OK;
}

/** Records why the filter refused and returns the status. */
static int refuse(MoTechCrtFilter *filter, int status, const char *reason) {
    filter->refusal = reason;
    return status;
}

/** Paints the texture of one line: black, with the alpha that takes the light of each row. */
static void paint_line(MoTechCrtFilter *filter, uint32_t rows) {
    uint32_t depth = filter->config.depth;
    uint64_t key = MOTECH_CRT_KEY | (uint64_t)rows << KEY_ROWS_SHIFT | depth;
    if (key == filter->key) {
        return;
    }
    for (uint32_t row = 0; row < rows; row++) {
        double lost = 1.0 - pow(motech_crt_row_light(row, rows, depth), 1.0 / GAMMA);
        filter->texels[row] = (uint32_t)lround(lost * MOST_ALPHA) << ALPHA_SHIFT;
    }
    filter->key = key;
}

/** Points the show at the runs of the title with the lines over them. */
static int add_lines(MoTechCrtFilter *filter, MoTechGpuShow *show) {
    size_t count = show->overlay_count;
    if (count > 0 && !show->overlay) {
        return refuse(filter, MOTECH_ERR_INVALID, "the overlay is missing");
    }
    if (count > filter->run_capacity) {
        return refuse(filter, MOTECH_ERR_FULL, "the overlay has more runs than the filter holds");
    }
    uint32_t rows = motech_crt_rows(show->dest.height, filter->config.lines);
    if (rows > MOTECH_CRT_MAX_ROWS) {
        return refuse(filter, MOTECH_ERR_FULL, "dest is too high for the number of lines");
    }
    paint_line(filter, rows);
    for (size_t i = 0; i < count; i++) {
        filter->runs[i] = show->overlay[i];
    }
    if (count == 0) { /* a show without an overlay may leave its design space empty */
        show->design_width = show->dest.width;
        show->design_height = show->dest.height;
    }
    filter->quad = (MoTechGpuOverlayQuad){.width = (float)show->design_width,
                                          .height = (float)show->design_height,
                                          .u1 = 1.0f,
                                          .v1 = (float)show->dest.height / (float)rows,
                                          .color = {1.0f, 1.0f, 1.0f, 1.0f}};
    filter->runs[count] = (MoTechGpuOverlayRun){.key = filter->key,
                                                .texture_width = 1,
                                                .texture_height = (int32_t)rows,
                                                .texels = filter->texels,
                                                .quads = &filter->quad,
                                                .quad_count = 1,
                                                .repeat = 1};
    show->overlay = filter->runs;
    show->overlay_count = count + 1;
    return MOTECH_OK;
}

/** Checks the prefix of a show. */
static int check_prefix(MoTechCrtFilter *filter, const MoTechGpuShow *show) {
    if (!show) {
        return refuse(filter, MOTECH_ERR_INVALID, "the show is missing");
    }
    int rc = motech_table_check(&show->table, SHOW_BYTES);
    return rc == MOTECH_OK ? rc : refuse(filter, rc, "the prefix of the show is refused");
}

/** The show callback. */
static int filter_show(void *self, const MoTechGpuShow *show) {
    MoTechCrtFilter *filter = (MoTechCrtFilter *)self;
    if (!filter) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechGpuApi *inner = &filter->inner;
    filter->refusal = nullptr;
    if (filter->config.mode == MOTECH_CRT_OFF) {
        return inner->show(inner->self, show);
    }
    int rc = check_prefix(filter, show);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (show->dest.width < 1 || show->dest.height < 1) {
        return inner->show(inner->self, show); /* there is no row, and the device judges it */
    }
    MoTechGpuShow lined = *show;
    lined.table.struct_size = (uint32_t)sizeof lined;
    rc = add_lines(filter, &lined);
    if (rc == MOTECH_OK) {
        return inner->show(inner->self, &lined);
    }
    if (show->capture && show->capture->done) {
        show->capture->done(show->capture->user, rc);
    }
    return rc;
}

/** The replay callback. */
static int filter_replay(void *self, const MoTechGpuList *list) {
    MoTechCrtFilter *filter = (MoTechCrtFilter *)self;
    if (!filter) {
        return MOTECH_ERR_INVALID;
    }
    filter->refusal = nullptr;
    return filter->inner.replay(filter->inner.self, list);
}

/** The limits callback. */
static int filter_limits(void *self, MoTechGpuLimits *out) {
    const MoTechCrtFilter *filter = (const MoTechCrtFilter *)self;
    return filter ? filter->inner.limits(filter->inner.self, out) : MOTECH_ERR_INVALID;
}

/** The gpu_time callback. */
static int filter_gpu_time(void *self, uint64_t *ns) {
    const MoTechCrtFilter *filter = (const MoTechCrtFilter *)self;
    return filter ? filter->inner.gpu_time(filter->inner.self, ns) : MOTECH_ERR_INVALID;
}

/** The forget callback. */
static void filter_forget(void *self) {
    MoTechCrtFilter *filter = (MoTechCrtFilter *)self;
    if (filter) {
        filter->refusal = nullptr;
        filter->inner.forget(filter->inner.self);
    }
}

/** The error callback. A refusal of the filter wins, because the device never saw that call. */
static const char *filter_error(void *self) {
    const MoTechCrtFilter *filter = (const MoTechCrtFilter *)self;
    if (!filter) {
        return "there is no filter";
    }
    return filter->refusal ? filter->refusal : filter->inner.error(filter->inner.self);
}

int motech_crt_create(const MoTechGpuApi *inner, uint32_t run_capacity, MoTechCrtFilter **out) {
    if (!out || run_capacity > MOTECH_CRT_MAX_RUNS) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_gpu_api_check(inner);
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechCrtConfig off;
    rc = motech_crt_preset(MOTECH_CRT_OFF, &off);
    if (rc != MOTECH_OK) {
        return rc;
    }
    size_t runs = (size_t)run_capacity + 1;
    MoTechCrtFilter *filter = calloc(1, sizeof *filter + runs * sizeof filter->runs[0]);
    if (!filter) {
        return MOTECH_ERR_NOMEM;
    }
    filter->inner = *inner;
    filter->config = off;
    filter->run_capacity = run_capacity;
    filter->api = (MoTechGpuApi){.table = MOTECH_TABLE_HEADER(MoTechGpuApi),
                                 .self = filter,
                                 .replay = filter_replay,
                                 .show = filter_show,
                                 .limits = filter_limits,
                                 .gpu_time = filter_gpu_time,
                                 .forget = filter_forget,
                                 .error = filter_error};
    *out = filter;
    return MOTECH_OK;
}

void motech_crt_destroy(MoTechCrtFilter *filter) {
    free(filter);
}

const MoTechGpuApi *motech_crt_api(const MoTechCrtFilter *filter) {
    return filter ? &filter->api : nullptr;
}
