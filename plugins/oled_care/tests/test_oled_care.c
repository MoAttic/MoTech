#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech_oled_care.h"

/*
 * The filter against a device that records every show, and once against the software device. The
 * filter under test is compiled so that its heap calls land in the counters below.
 */

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

enum { RUNS = 2, QUADS = 3, VERTICES = QUADS * 4, SIZES = 3, RATES = 2 };
enum { SIDE = 128, PIXELS = SIDE * SIDE };

constexpr uint64_t NS_PER_SECOND = 1000000000ull;
constexpr uint64_t STEP_NS = 250000000ull;
constexpr uint64_t ORBIT_SECONDS = 8;
constexpr int32_t STRONG_RADIUS = 4;

static const int32_t SIZE_LIST[SIZES][2] = {{20000, 10984}, {1337, 777}, {419, 1999}};
static const uint32_t RATE_LIST[RATES] = {37, 984};

static int failures;
static size_t heap_calls;

void *counted_malloc(size_t bytes);
void *counted_calloc(size_t count, size_t bytes);
void *counted_realloc(void *old, size_t bytes);
void counted_free(void *old);

void *counted_malloc(size_t bytes) {
    heap_calls++;
    return malloc(bytes);
}

void *counted_calloc(size_t count, size_t bytes) {
    heap_calls++;
    return calloc(count, bytes);
}

void *counted_realloc(void *old, size_t bytes) {
    heap_calls++;
    return realloc(old, bytes);
}

void counted_free(void *old) {
    heap_calls++;
    free(old);
}

/** What the recording device saw. */
typedef struct Mock {
    const MoTechGpuShow *pointer;
    MoTechGpuShow show;
    MoTechGpuOverlayRun runs[RUNS];
    MoTechGpuOverlayQuad quads[QUADS];
    MoTechGpuOverlayVertex vertices[VERTICES];
    int shows, replays, others;
} Mock;

static int mock_show(void *self, const MoTechGpuShow *show) {
    Mock *mock = self;
    mock->shows++;
    mock->pointer = show;
    if (!show) {
        return MOTECH_ERR_INVALID;
    }
    mock->show = *show;
    size_t used = 0;
    size_t corners = 0;
    for (size_t i = 0; show->overlay && i < show->overlay_count && i < RUNS; i++) {
        mock->runs[i] = show->overlay[i];
        for (size_t k = 0; k < show->overlay[i].quad_count && used < QUADS; k++) {
            mock->quads[used++] = show->overlay[i].quads[k];
        }
        for (size_t k = 0; k < show->overlay[i].vertex_count && corners < VERTICES; k++) {
            mock->vertices[corners++] = show->overlay[i].vertices[k];
        }
    }
    return MOTECH_OK;
}

static int mock_replay(void *self, [[maybe_unused]] const MoTechGpuList *list) {
    ((Mock *)self)->replays++;
    return MOTECH_OK;
}

static int mock_limits(void *self, [[maybe_unused]] MoTechGpuLimits *out) {
    ((Mock *)self)->others++;
    return MOTECH_OK;
}

static int mock_gpu_time(void *self, [[maybe_unused]] uint64_t *ns) {
    ((Mock *)self)->others++;
    return MOTECH_ERR_UNSUPPORTED;
}

static void mock_forget(void *self) {
    ((Mock *)self)->others++;
}

static const char *mock_error([[maybe_unused]] void *self) {
    return "device";
}

static MoTechGpuApi mock_api(Mock *mock) {
    return (MoTechGpuApi){.table = MOTECH_TABLE_HEADER(MoTechGpuApi),
                          .self = mock,
                          .replay = mock_replay,
                          .show = mock_show,
                          .limits = mock_limits,
                          .gpu_time = mock_gpu_time,
                          .forget = mock_forget,
                          .error = mock_error};
}

static const MoTechGpuOverlayQuad HUD[QUADS] = {
    {.x = 1.0f, .width = 2.0f, .height = 2.0f, .color = {1.0f, 0.5f, 0.0f, 0.5f}},
    {.y = 1.0f, .width = 2.0f, .height = 2.0f, .color = {1.0f, 1.0f, 1.0f, 1.0f}},
    {.width = 1.0f, .height = 1.0f, .color = {0.0f, 1.0f, 1.0f, 1.0f}}};

static const MoTechGpuOverlayRun HUD_RUNS[RUNS] = {{.quads = HUD, .quad_count = 2},
                                                   {.quads = &HUD[2], .quad_count = 1}};

static MoTechGpuShow hud_show(int32_t width, int32_t height) {
    return (MoTechGpuShow){.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                           .source = {0, 0, width, height},
                           .dest = {0, 0, width, height},
                           .brightness = 1.0f,
                           .design_width = width,
                           .design_height = height,
                           .overlay = HUD_RUNS,
                           .overlay_count = RUNS};
}

static MoTechOledCareConfig preset(uint32_t mode) {
    MoTechOledCareConfig config = {0};
    CHECK(motech_oled_care_preset(mode, &config) == MOTECH_OK);
    return config;
}

static void use(MoTechOledHealthFilter *filter, MoTechOledCareConfig config) {
    CHECK(motech_oled_care_set_config(filter, &config) == MOTECH_OK);
}

static int show_at(MoTechOledHealthFilter *filter, uint64_t now_ns, const MoTechGpuShow *show) {
    const MoTechGpuApi *api = motech_oled_care_api(filter);
    CHECK(motech_oled_care_set_time(filter, now_ns) == MOTECH_OK);
    return api->show(api->self, show);
}

static void check_off(MoTechOledHealthFilter *filter, Mock *mock) {
    const MoTechGpuApi *api = motech_oled_care_api(filter);
    CHECK(motech_gpu_api_check(api) == MOTECH_OK);
    MoTechGpuShow show = hud_show(SIZE_LIST[1][0], SIZE_LIST[1][1]);
    CHECK(show_at(filter, NS_PER_SECOND, &show) == MOTECH_OK);
    CHECK(mock->pointer == &show);
    CHECK(mock->show.overlay == HUD_RUNS && mock->show.brightness == 1.0f);
    CHECK(api->show(api->self, nullptr) == MOTECH_ERR_INVALID);
    CHECK(api->replay(api->self, nullptr) == MOTECH_OK && mock->replays == 1);
    CHECK(api->limits(api->self, nullptr) == MOTECH_OK);
    CHECK(api->gpu_time(api->self, nullptr) == MOTECH_ERR_UNSUPPORTED);
    api->forget(api->self);
    CHECK(mock->others == 3 && strcmp(api->error(api->self), "device") == 0);
    mock->replays = 0;
}

static void check_cared(const Mock *mock, const MoTechGpuShow *show, MoTechOledCareConfig config) {
    CHECK(mock->pointer != show);
    CHECK(mock->show.brightness == show->brightness * config.picture_scale);
    CHECK(mock->show.dest.width == show->dest.width && mock->show.dest.height == show->dest.height);
    CHECK(abs(mock->show.dest.x - show->dest.x) <= (int)config.shift_px);
    CHECK(abs(mock->show.dest.y - show->dest.y) <= (int)config.shift_px);
    CHECK(mock->show.overlay_count == RUNS && mock->runs[1].quad_count == 1);
    for (size_t i = 0; i < QUADS; i++) {
        for (size_t c = 0; c + 1 < 4; c++) {
            CHECK(mock->quads[i].color[c] == HUD[i].color[c] * config.overlay_scale);
        }
        CHECK(mock->quads[i].color[3] == HUD[i].color[3] && mock->quads[i].x == HUD[i].x);
    }
}

static void check_modes(MoTechOledHealthFilter *filter, Mock *mock) {
    for (uint32_t mode = MOTECH_OLED_CARE_GENTLE; mode <= MOTECH_OLED_CARE_STRONG; mode++) {
        MoTechOledCareConfig config = preset(mode);
        use(filter, config);
        for (size_t i = 0; i < SIZES; i++) {
            MoTechGpuShow show = hud_show(SIZE_LIST[i][0], SIZE_LIST[i][1]);
            uint64_t now = config.step_ns * (i + 1);
            CHECK(show_at(filter, now, &show) == MOTECH_OK);
            check_cared(mock, &show, config);
            MoTechGpuRect first = mock->show.dest;
            CHECK(show_at(filter, now, &show) == MOTECH_OK);
            CHECK(memcmp(&first, &mock->show.dest, sizeof first) == 0);
            CHECK(show_at(filter, UINT64_MAX, &show) == MOTECH_OK);
            check_cared(mock, &show, config);
        }
    }
    CHECK(preset(MOTECH_OLED_CARE_STRONG).picture_scale <
          preset(MOTECH_OLED_CARE_GENTLE).picture_scale);
    CHECK(mock->replays == 0 && HUD[0].color[0] == 1.0f);
}

/** One whole orbit at one rate: how far it goes, how it steps and where it averages. */
static void check_orbit(MoTechOledHealthFilter *filter, Mock *mock, uint32_t rate) {
    MoTechGpuShow show = hud_show(SIZE_LIST[2][0], SIZE_LIST[2][1]);
    MoTechGpuRect last = {0};
    int64_t sum_x = 0;
    int64_t sum_y = 0;
    for (uint64_t frame = 0; frame < ORBIT_SECONDS * rate; frame++) {
        CHECK(show_at(filter, frame * NS_PER_SECOND / rate, &show) == MOTECH_OK);
        MoTechGpuRect at = mock->show.dest;
        CHECK(abs(at.x) == STRONG_RADIUS || abs(at.y) == STRONG_RADIUS);
        CHECK(abs(at.x) <= STRONG_RADIUS && abs(at.y) <= STRONG_RADIUS);
        CHECK(frame == 0 || abs(at.x - last.x) + abs(at.y - last.y) <= 1);
        last = at;
        sum_x += at.x;
        sum_y += at.y;
    }
    /* Each of the 32 places holds for the same time, up to one frame of rounding. */
    CHECK(llabs(sum_x) <= (long long)ORBIT_SECONDS * STRONG_RADIUS * 4);
    CHECK(llabs(sum_y) <= (long long)ORBIT_SECONDS * STRONG_RADIUS * 4);
}

static void check_rates(MoTechOledHealthFilter *filter, Mock *mock) {
    MoTechOledCareConfig config = preset(MOTECH_OLED_CARE_STRONG);
    config.step_ns = STEP_NS;
    use(filter, config);
    for (size_t i = 0; i < RATES; i++) {
        check_orbit(filter, mock, RATE_LIST[i]);
    }
    MoTechGpuShow tiny = hud_show(MOTECH_OLED_CARE_SHIFT_DIVISOR - 1, SIZE_LIST[0][1]);
    CHECK(show_at(filter, 0, &tiny) == MOTECH_OK);
    CHECK(mock->show.dest.x == 0 && mock->show.dest.y == 0);
    MoTechGpuShow edge = hud_show(SIZE_LIST[1][0], SIZE_LIST[1][1]);
    edge.dest.x = INT32_MIN;
    edge.dest.y = INT32_MIN;
    CHECK(show_at(filter, 0, &edge) == MOTECH_OK);
    CHECK(mock->show.dest.x == INT32_MIN && mock->show.dest.y == INT32_MIN);
}

static void on_done(void *user, int status) {
    *(int *)user = status;
}

static void refused(MoTechOledHealthFilter *filter, Mock *mock, MoTechGpuShow show, int status) {
    int done = MOTECH_OK;
    MoTechGpuReadback capture = {.done = on_done, .user = &done};
    show.capture = &capture;
    int shows = mock->shows;
    const MoTechGpuApi *api = motech_oled_care_api(filter);
    CHECK(api->show(api->self, &show) == status);
    CHECK(mock->shows == shows && done == status);
    CHECK(strcmp(api->error(api->self), "device") != 0);
}

static void check_hostile_shows(MoTechOledHealthFilter *filter, Mock *mock) {
    use(filter, preset(MOTECH_OLED_CARE_GENTLE));
    const MoTechGpuApi *api = motech_oled_care_api(filter);
    const MoTechGpuShow good = hud_show(SIZE_LIST[1][0], SIZE_LIST[1][1]);
    const float bad_brightness[] = {NAN, INFINITY, -0.5f, 1.01f};
    for (size_t i = 0; i < sizeof bad_brightness / sizeof bad_brightness[0]; i++) {
        MoTechGpuShow show = good;
        show.brightness = bad_brightness[i];
        refused(filter, mock, show, MOTECH_ERR_INVALID);
    }
    MoTechGpuShow show = good;
    show.overlay = nullptr;
    refused(filter, mock, show, MOTECH_ERR_INVALID);
    show = good;
    show.overlay_count = RUNS + 1;
    refused(filter, mock, show, MOTECH_ERR_FULL);
    MoTechGpuOverlayRun run = {.quads = nullptr, .quad_count = 1};
    show.overlay = &run;
    show.overlay_count = 1;
    refused(filter, mock, show, MOTECH_ERR_INVALID);
    run = (MoTechGpuOverlayRun){.quads = HUD, .quad_count = SIZE_MAX};
    refused(filter, mock, show, MOTECH_ERR_FULL);
    MoTechGpuOverlayQuad quad = HUD[0];
    quad.color[3] = NAN;
    run = (MoTechGpuOverlayRun){.quads = &quad, .quad_count = 1};
    refused(filter, mock, show, MOTECH_ERR_INVALID);
    CHECK(api->show(api->self, nullptr) == MOTECH_ERR_INVALID);
    show = good;
    show.table.struct_size = sizeof show.table;
    CHECK(api->show(api->self, &show) == MOTECH_ERR_CONTRACT);
    CHECK(api->show(nullptr, &good) == MOTECH_ERR_INVALID);
    CHECK(api->replay(nullptr, nullptr) == MOTECH_ERR_INVALID);
    CHECK(show_at(filter, 0, &good) == MOTECH_OK);
    CHECK(strcmp(api->error(api->self), "device") == 0);
}

/** A scale of 1 keeps every color, and the overlay is refused as at any other scale. */
static void check_full_overlay_scale(MoTechOledHealthFilter *filter, Mock *mock) {
    MoTechOledCareConfig config = preset(MOTECH_OLED_CARE_GENTLE);
    config.overlay_scale = 1.0f;
    use(filter, config);
    const MoTechGpuShow good = hud_show(SIZE_LIST[1][0], SIZE_LIST[1][1]);
    CHECK(show_at(filter, 0, &good) == MOTECH_OK);
    check_cared(mock, &good, config);
    MoTechGpuShow show = good;
    show.overlay = nullptr;
    refused(filter, mock, show, MOTECH_ERR_INVALID);
    show = good;
    show.overlay_count = RUNS + 1;
    refused(filter, mock, show, MOTECH_ERR_FULL);
    MoTechGpuOverlayQuad quad = HUD[0];
    quad.color[0] = NAN;
    MoTechGpuOverlayRun run = {.quads = &quad, .quad_count = 1};
    show.overlay = &run;
    show.overlay_count = 1;
    refused(filter, mock, show, MOTECH_ERR_INVALID);
    run = (MoTechGpuOverlayRun){.quads = HUD, .quad_count = QUADS + 1};
    refused(filter, mock, show, MOTECH_ERR_FULL);
}

/** After ten million seconds the orbit still steps on time, and empty surfaces stay put. */
static void check_long_run(MoTechOledHealthFilter *filter, Mock *mock) {
    MoTechOledCareConfig config = preset(MOTECH_OLED_CARE_STRONG);
    config.step_ns = STEP_NS;
    use(filter, config);
    const MoTechGpuShow show = hud_show(SIZE_LIST[2][0], SIZE_LIST[2][1]);
    const uint64_t late = 10000000ull * NS_PER_SECOND;
    CHECK(show_at(filter, late, &show) == MOTECH_OK);
    MoTechGpuRect last = mock->show.dest;
    for (size_t i = 0; i < RATES; i++) {
        /* one step later the picture has moved by exactly one pixel */
        CHECK(show_at(filter, late + STEP_NS * (i + 1), &show) == MOTECH_OK);
        MoTechGpuRect at = mock->show.dest;
        CHECK(abs(at.x - last.x) + abs(at.y - last.y) == 1);
        last = at;
    }
    const int32_t empty[][2] = {{0, 0}, {1, 1}, {-SIDE, SIDE}};
    for (size_t i = 0; i < sizeof empty / sizeof empty[0]; i++) {
        MoTechGpuShow small = hud_show(empty[i][0], empty[i][1]);
        CHECK(show_at(filter, late, &small) == MOTECH_OK);
        CHECK(mock->show.dest.x == 0 && mock->show.dest.y == 0);
    }
}

static void refused_config(MoTechOledHealthFilter *filter, MoTechOledCareConfig config) {
    CHECK(motech_oled_care_set_config(filter, &config) == MOTECH_ERR_INVALID);
}

static void check_hostile_setup(MoTechOledHealthFilter *filter, const MoTechGpuApi *inner) {
    const MoTechOledCareConfig good = preset(MOTECH_OLED_CARE_STRONG);
    MoTechOledCareConfig bad = good;
    bad.mode = MOTECH_OLED_CARE_STRONG + 1;
    refused_config(filter, bad);
    bad = good;
    bad.shift_px = MOTECH_OLED_CARE_MAX_SHIFT_PX + 1;
    refused_config(filter, bad);
    bad = good;
    bad.picture_scale = NAN;
    refused_config(filter, bad);
    bad = good;
    bad.overlay_scale = INFINITY;
    refused_config(filter, bad);
    bad = good;
    bad.step_ns = 0;
    refused_config(filter, bad);
    bad.step_ns = UINT64_MAX;
    refused_config(filter, bad);
    CHECK(motech_oled_care_set_config(filter, nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_oled_care_set_config(nullptr, &good) == MOTECH_ERR_INVALID);
    CHECK(motech_oled_care_set_time(nullptr, 0) == MOTECH_ERR_INVALID);
    CHECK(motech_oled_care_preset(MOTECH_OLED_CARE_STRONG + 1, &bad) == MOTECH_ERR_INVALID);
    CHECK(motech_oled_care_preset(MOTECH_OLED_CARE_OFF, nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_oled_care_api(nullptr) == nullptr);
    MoTechOledHealthFilter *none = nullptr;
    CHECK(motech_oled_care_create(nullptr, 1, 1, &none) == MOTECH_ERR_INVALID);
    CHECK(motech_oled_care_create(inner, 0, 1, &none) == MOTECH_ERR_INVALID);
    CHECK(motech_oled_care_create(inner, 1, MOTECH_OLED_CARE_MAX_QUADS + 1, &none) ==
          MOTECH_ERR_INVALID);
    CHECK(motech_oled_care_create(inner, 1, 1, nullptr) == MOTECH_ERR_INVALID);
    MoTechGpuApi broken = *inner;
    broken.show = nullptr;
    CHECK(motech_oled_care_create(&broken, 1, 1, &none) == MOTECH_ERR_CONTRACT);
    CHECK(none == nullptr);
}

/** Every setting is taken at its bounds and refused one step past them. */
static void check_config_bounds(MoTechOledHealthFilter *filter, Mock *mock) {
    MoTechOledCareConfig config = preset(MOTECH_OLED_CARE_STRONG);
    config.shift_px = MOTECH_OLED_CARE_MAX_SHIFT_PX;
    config.picture_scale = MOTECH_OLED_CARE_MIN_SCALE;
    config.overlay_scale = MOTECH_OLED_CARE_MIN_SCALE;
    config.step_ns = MOTECH_OLED_CARE_MAX_STEP_NS;
    use(filter, config);
    config.step_ns = MOTECH_OLED_CARE_MIN_STEP_NS;
    use(filter, config);

    /* the short side of dest holds the radius below the setting */
    const MoTechGpuShow show = hud_show(SIZE_LIST[2][0], SIZE_LIST[2][1]);
    const int32_t radius = SIZE_LIST[2][0] / MOTECH_OLED_CARE_SHIFT_DIVISOR;
    CHECK(show_at(filter, 0, &show) == MOTECH_OK);
    CHECK(mock->show.dest.x == -radius && mock->show.dest.y == -radius);

    MoTechOledCareConfig bad = config;
    bad.picture_scale = nextafterf(MOTECH_OLED_CARE_MIN_SCALE, 0.0f);
    refused_config(filter, bad);
    bad = config;
    bad.overlay_scale = nextafterf(1.0f, 2.0f);
    refused_config(filter, bad);
    bad = config;
    bad.overlay_scale = -1.0f;
    refused_config(filter, bad);
    bad = config;
    bad.step_ns = MOTECH_OLED_CARE_MIN_STEP_NS - 1;
    refused_config(filter, bad);
    bad.step_ns = MOTECH_OLED_CARE_MAX_STEP_NS + 1;
    refused_config(filter, bad);

    config.shift_px = 0;
    use(filter, config);
    CHECK(show_at(filter, UINT64_MAX, &show) == MOTECH_OK);
    CHECK(mock->show.dest.x == 0 && mock->show.dest.y == 0);
}

/** The quad room is shared by all runs, an empty run needs no quads and a color stays finite. */
static void check_run_room(MoTechOledHealthFilter *filter, Mock *mock) {
    use(filter, preset(MOTECH_OLED_CARE_GENTLE));
    MoTechGpuShow show = hud_show(SIZE_LIST[1][0], SIZE_LIST[1][1]);
    MoTechGpuOverlayRun runs[RUNS] = {{.quads = HUD, .quad_count = 2},
                                      {.quads = HUD, .quad_count = 2}};
    show.overlay = runs;
    refused(filter, mock, show, MOTECH_ERR_FULL);
    runs[0] = (MoTechGpuOverlayRun){.quads = HUD, .quad_count = QUADS};
    runs[1] = (MoTechGpuOverlayRun){.quads = nullptr, .quad_count = 0};
    CHECK(show_at(filter, 0, &show) == MOTECH_OK);
    CHECK(mock->runs[0].quad_count == QUADS && mock->runs[1].quad_count == 0);
    MoTechGpuOverlayQuad quad = HUD[0];
    quad.color[2] = -INFINITY;
    runs[0] = (MoTechGpuOverlayRun){.quads = &quad, .quad_count = 1};
    refused(filter, mock, show, MOTECH_ERR_INVALID);
}

/** Triangles are dimmed like quads. Their indices, blend and repeat go through, and each quad of
 * the capacity gives room for four vertices, which all runs share. */
static void check_triangles(MoTechOledHealthFilter *filter, Mock *mock) {
    static const uint32_t indices[] = {0, 1, 2};
    MoTechGpuOverlayVertex corners[VERTICES + 1];
    for (size_t i = 0; i < VERTICES + 1; i++) {
        corners[i] =
            (MoTechGpuOverlayVertex){.x = (float)i, .u = 1.5f, .color = {1.0f, 0.5f, 0.25f, 0.75f}};
    }
    const MoTechOledCareConfig config = preset(MOTECH_OLED_CARE_STRONG);
    use(filter, config);
    MoTechGpuShow show = hud_show(SIZE_LIST[1][0], SIZE_LIST[1][1]);
    MoTechGpuOverlayRun runs[RUNS] = {{.vertices = corners,
                                       .vertex_count = VERTICES - 4,
                                       .indices = indices,
                                       .index_count = 3,
                                       .blend = MOTECH_GPU_OVERLAY_BLEND_ADDITIVE,
                                       .repeat = 1},
                                      {.quads = HUD,
                                       .quad_count = 1,
                                       .vertices = corners,
                                       .vertex_count = 4,
                                       .indices = indices,
                                       .index_count = 3}};
    show.overlay = runs;
    CHECK(show_at(filter, 0, &show) == MOTECH_OK);
    CHECK(mock->runs[0].indices == indices && mock->runs[0].index_count == 3);
    CHECK(mock->runs[0].blend == MOTECH_GPU_OVERLAY_BLEND_ADDITIVE && mock->runs[0].repeat == 1);
    CHECK(mock->runs[0].vertices != corners && corners[0].color[0] == 1.0f);
    for (size_t i = 0; i < VERTICES; i++) {
        const MoTechGpuOverlayVertex *got = &mock->vertices[i];
        const MoTechGpuOverlayVertex *from = &corners[i < VERTICES - 4 ? i : i - (VERTICES - 4)];
        CHECK(got->x == from->x && got->u == from->u && got->color[3] == from->color[3]);
        for (size_t c = 0; c < 3; c++) {
            CHECK(got->color[c] == from->color[c] * config.overlay_scale);
        }
    }
    runs[1].vertex_count = 5;
    refused(filter, mock, show, MOTECH_ERR_FULL);
    runs[1].vertex_count = SIZE_MAX;
    refused(filter, mock, show, MOTECH_ERR_FULL);
    runs[1].vertex_count = 4;
    runs[1].vertices = nullptr;
    refused(filter, mock, show, MOTECH_ERR_INVALID);
    corners[1].color[1] = NAN;
    runs[1].vertices = corners;
    refused(filter, mock, show, MOTECH_ERR_INVALID);
}

/** Shows one white overlay square and reads the output back. */
static void capture_square(const MoTechGpuApi *api, uint32_t *pixels) {
    static const MoTechGpuOverlayQuad square = {.x = (float)SIDE / 4.0f,
                                                .y = (float)SIDE / 4.0f,
                                                .width = (float)SIDE / 2.0f,
                                                .height = (float)SIDE / 2.0f,
                                                .color = {1.0f, 1.0f, 1.0f, 1.0f}};
    const MoTechGpuOverlayRun run = {.quads = &square, .quad_count = 1};
    int done = MOTECH_ERR_IO;
    MoTechGpuReadback capture = {.rect = {0, 0, SIDE, SIDE},
                                 .pixels = pixels,
                                 .pixel_count = PIXELS,
                                 .done = on_done,
                                 .user = &done};
    MoTechGpuShow show = hud_show(SIDE, SIDE);
    show.overlay = &run;
    show.overlay_count = 1;
    show.capture = &capture;
    CHECK(api->show(api->self, &show) == MOTECH_OK && done == MOTECH_OK);
}

static void check_software_device(void) {
    static uint32_t plain[PIXELS];
    static uint32_t cared[PIXELS];
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    CHECK(soft && motech_gpu_soft_set_output(soft, SIDE, SIDE) == MOTECH_OK);
    MoTechOledHealthFilter *filter = nullptr;
    CHECK(motech_oled_care_create(motech_gpu_soft_api(soft), 1, 1, &filter) == MOTECH_OK);
    if (filter) {
        capture_square(motech_gpu_soft_api(soft), plain);
        capture_square(motech_oled_care_api(filter), cared);
        CHECK(memcmp(plain, cared, sizeof plain) == 0);
        use(filter, preset(MOTECH_OLED_CARE_STRONG));
        capture_square(motech_oled_care_api(filter), cared);
        /* The orbit starts up and left, by 2 pixels for a side of 128. */
        size_t middle = (size_t)SIDE * (SIDE / 2) + SIDE / 2;
        size_t moved = (size_t)SIDE * (SIDE / 4 - 1) + (SIDE / 4 - 1);
        CHECK(plain[moved] == 0xff000000u && cared[moved] != 0xff000000u);
        CHECK(plain[middle] == 0xffffffffu && cared[middle] != plain[middle]);
    }
    motech_oled_care_destroy(filter);
    motech_gpu_soft_destroy(soft);
}

/** The filter hands a loan through, and moves and dims the picture of the title as any other. */
static void check_borrowed_target(void) {
    static uint32_t scene[PIXELS];
    static uint32_t cared[PIXELS];
    for (size_t i = 0; i < PIXELS; i++) {
        scene[i] = 0xffffffffu;
    }
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    CHECK(soft && motech_gpu_soft_set_output(soft, SIDE, SIDE) == MOTECH_OK);
    MoTechOledHealthFilter *filter = nullptr;
    CHECK(motech_oled_care_create(motech_gpu_soft_api(soft), 1, 1, &filter) == MOTECH_OK);
    if (filter) {
        const MoTechGpuApi *api = motech_oled_care_api(filter);
        const MoTechGpuCommand loan = {
            .kind = MOTECH_GPU_BORROW_TARGET,
            .as.borrow = {.target = 1, .width = SIDE, .height = SIDE, .object = scene}};
        const MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), &loan, 1, nullptr, 0};
        CHECK(api->replay(api->self, &list) == MOTECH_OK);
        use(filter, preset(MOTECH_OLED_CARE_STRONG));
        int done = MOTECH_ERR_IO;
        const MoTechGpuReadback capture = {.rect = {0, 0, SIDE, SIDE},
                                           .pixels = cared,
                                           .pixel_count = PIXELS,
                                           .done = on_done,
                                           .user = &done};
        MoTechGpuShow show = hud_show(SIDE, SIDE);
        show.target = 1;
        show.overlay_count = 0;
        show.capture = &capture;
        CHECK(show_at(filter, 0, &show) == MOTECH_OK && done == MOTECH_OK);
        /* 85 percent of white, and 2 pixels up and left, which leaves a black edge */
        CHECK(cared[0] == 0xffd9d9d9u && cared[PIXELS - 1] == 0xff000000u);
        CHECK(scene[0] == 0xffffffffu);
    }
    motech_oled_care_destroy(filter);
    motech_gpu_soft_destroy(soft);
}

int main(void) {
    static Mock mock;
    const MoTechGpuApi inner = mock_api(&mock);
    MoTechOledHealthFilter *filter = nullptr;
    CHECK(motech_oled_care_create(&inner, RUNS, QUADS, &filter) == MOTECH_OK);
    if (!filter) {
        return 1;
    }
    size_t made = heap_calls;
    CHECK(made > 0);
    check_off(filter, &mock);
    check_modes(filter, &mock);
    check_rates(filter, &mock);
    check_hostile_shows(filter, &mock);
    check_full_overlay_scale(filter, &mock);
    check_long_run(filter, &mock);
    check_hostile_setup(filter, &inner);
    check_config_bounds(filter, &mock);
    check_run_room(filter, &mock);
    check_triangles(filter, &mock);
    CHECK(heap_calls == made);
    motech_oled_care_destroy(filter);
    motech_oled_care_destroy(nullptr);
    check_software_device();
    check_borrowed_target();
    return failures ? 1 : 0;
}
