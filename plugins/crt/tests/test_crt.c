#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech_crt.h"

/*
 * The filter against a device that records every show, and against the pixels of the software
 * device. The filter under test is compiled so that its heap calls land in the counters below.
 */

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

enum { RUNS = 2, SEEN = RUNS + 1, WIDE = 4, TALLEST = 2160, PIXELS = WIDE * TALLEST };
enum { BAR = 7, SCENE_WIDE = 2, SCENE_HIGH = 5 };

constexpr uint32_t BLACK = 0xff000000u;
constexpr double CLOSE = 1e-6;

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

/** The device under the filter: it keeps the last show, or hands a moved and dimmed one on. */
typedef struct Under {
    MoTechGpuApi api;
    const MoTechGpuApi *next; /* nullptr for a device that only records */
    const MoTechGpuShow *pointer;
    MoTechGpuShow show;
    MoTechGpuOverlayRun runs[SEEN];
    MoTechGpuOverlayQuad lines;
    uint32_t texels[MOTECH_CRT_MAX_ROWS];
    int shows, others;
} Under;

/** What OLED Care does to a show: it moves dest and lowers the brightness. */
static int care_show(void *self, const MoTechGpuShow *show) {
    const Under *under = self;
    if (!show || !under->next) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGpuShow cared = *show;
    cared.dest.x += 1;
    cared.dest.y -= 2;
    cared.brightness *= 0.5f;
    return under->next->show(under->next->self, &cared);
}

static int under_show(void *self, const MoTechGpuShow *show) {
    Under *under = self;
    under->shows++;
    under->pointer = show;
    if (!show) {
        return MOTECH_ERR_INVALID;
    }
    under->show = *show;
    for (size_t i = 0; i < show->overlay_count && i < SEEN; i++) {
        under->runs[i] = show->overlay[i];
    }
    const MoTechGpuOverlayRun *last =
        show->overlay_count > 0 ? &show->overlay[show->overlay_count - 1] : nullptr;
    if (last && last->texels) {
        under->lines = last->quads[0];
        memcpy(under->texels, last->texels, (size_t)last->texture_height * sizeof(uint32_t));
    }
    return MOTECH_OK;
}

static int under_replay(void *self, const MoTechGpuList *list) {
    Under *under = self;
    under->others++;
    return under->next ? under->next->replay(under->next->self, list) : MOTECH_OK;
}

static int under_limits(void *self, [[maybe_unused]] MoTechGpuLimits *out) {
    ((Under *)self)->others++;
    return MOTECH_OK;
}

static int under_gpu_time(void *self, [[maybe_unused]] uint64_t *ns) {
    ((Under *)self)->others++;
    return MOTECH_ERR_UNSUPPORTED;
}

static void under_forget(void *self) {
    ((Under *)self)->others++;
}

static const char *under_error([[maybe_unused]] void *self) {
    return "device";
}

static void under_init(Under *under, const MoTechGpuApi *next) {
    *under = (Under){.next = next};
    under->api = (MoTechGpuApi){.table = MOTECH_TABLE_HEADER(MoTechGpuApi),
                                .self = under,
                                .replay = under_replay,
                                .show = next ? care_show : under_show,
                                .limits = under_limits,
                                .gpu_time = under_gpu_time,
                                .forget = under_forget,
                                .error = under_error};
}

static MoTechCrtFilter *filter_around(const MoTechGpuApi *inner) {
    MoTechCrtFilter *filter = nullptr;
    CHECK(motech_crt_create(inner, RUNS, &filter) == MOTECH_OK);
    return filter;
}

/** The table of a filter, which no test asks of a null one. */
static const MoTechGpuApi *table_of(const MoTechCrtFilter *filter) {
    const MoTechGpuApi *api = motech_crt_api(filter);
    if (!api) {
        abort();
    }
    return api;
}

static MoTechCrtConfig preset(uint32_t mode) {
    MoTechCrtConfig config = {0};
    CHECK(motech_crt_preset(mode, &config) == MOTECH_OK);
    return config;
}

static void use(MoTechCrtFilter *filter, MoTechCrtConfig config) {
    CHECK(motech_crt_set_config(filter, &config) == MOTECH_OK);
}

static int show_on(const MoTechCrtFilter *filter, const MoTechGpuShow *show) {
    const MoTechGpuApi *api = table_of(filter);
    return api->show(api->self, show);
}

static MoTechGpuShow plain_show(int32_t width, int32_t height) {
    return (MoTechGpuShow){.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                           .dest = {0, 0, width, height},
                           .brightness = 1.0f};
}

/** The numbers of the shared row rule, worked out by hand. */
static void check_rule(void) {
    static const struct {
        int32_t height;
        uint32_t lines, rows;
    } counts[] = {{2160, 240, 9}, {1440, 240, 6}, {1080, 240, 5}, {720, 240, 3},
                  {100, 240, 3},  {1, 720, 3},    {1080, 720, 3}, {2160, 100, 22}};
    for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
        CHECK(motech_crt_rows(counts[i].height, counts[i].lines) == counts[i].rows);
    }
    CHECK(motech_crt_rows(0, 240) == 0 && motech_crt_rows(-5, 240) == 0);
    CHECK(motech_crt_rows(1080, 0) == 0 && motech_crt_rows(INT32_MAX, 1) == (uint32_t)INT32_MAX);

    CHECK(fabs(motech_crt_row_light(0, 3, 40) - 0.7) < CLOSE);
    CHECK(fabs(motech_crt_row_light(1, 3, 40) - 1.0) < CLOSE);
    CHECK(fabs(motech_crt_row_light(2, 3, 40) - 0.7) < CLOSE);
    CHECK(fabs(motech_crt_row_light(0, 9, 35) - 0.660554) < CLOSE);
    CHECK(fabs(motech_crt_row_light(4, 9, 35) - 1.0) < CLOSE);
    CHECK(motech_crt_row_light(13, 9, 35) == motech_crt_row_light(4, 9, 35));
    CHECK(motech_crt_row_light(5, 0, 35) == 1.0);
}

/** A new filter is Off, and Off changes nothing. */
static void check_off(const MoTechCrtFilter *filter, Under *under) {
    const MoTechGpuApi *api = table_of(filter);
    CHECK(motech_gpu_api_check(api) == MOTECH_OK);
    const MoTechGpuShow show = plain_show(640, 480);
    CHECK(show_on(filter, &show) == MOTECH_OK && under->pointer == &show);
    CHECK(show_on(filter, nullptr) == MOTECH_ERR_INVALID && under->pointer == nullptr);
    CHECK(api->replay(api->self, nullptr) == MOTECH_OK);
    CHECK(api->limits(api->self, nullptr) == MOTECH_OK);
    CHECK(api->gpu_time(api->self, nullptr) == MOTECH_ERR_UNSUPPORTED);
    api->forget(api->self);
    CHECK(under->others == 4 && strcmp(api->error(api->self), "device") == 0);
}

static const MoTechGpuOverlayQuad HUD = {
    .width = 320.0f, .height = 240.0f, .color = {1.0f, 1.0f, 1.0f, 1.0f}};
static const MoTechGpuOverlayRun HUD_RUNS[RUNS] = {{.quads = &HUD, .quad_count = 1}, {.key = 0}};

/** On sends the runs of the title and one more, and leaves the rest of the show alone. */
static void check_run(MoTechCrtFilter *filter, Under *under) {
    use(filter, preset(MOTECH_CRT_ON));
    MoTechGpuShow show = plain_show(1920, 1080);
    CHECK(show_on(filter, &show) == MOTECH_OK);
    CHECK(under->pointer != &show && under->show.overlay_count == 1);
    CHECK(under->show.design_width == 1920 && under->show.design_height == 1080);
    CHECK(under->show.brightness == 1.0f && under->show.dest.height == 1080);
    const MoTechGpuOverlayRun *lines = &under->runs[0];
    CHECK((lines->key & ~0xffffffull) == MOTECH_CRT_KEY && lines->repeat == 1);
    CHECK(lines->texture_width == 1 && lines->texture_height == 5 && lines->linear == 0);
    CHECK(under->lines.height == 1080.0f && under->lines.v1 == 216.0f);
    CHECK(under->texels[2] == 0 && under->texels[0] > under->texels[1]);
    CHECK((under->texels[0] & 0xffffffu) == 0 && under->texels[0] == under->texels[4]);

    const uint64_t key = lines->key;
    show.overlay = HUD_RUNS;
    show.overlay_count = RUNS;
    show.design_width = 320;
    show.design_height = 240;
    CHECK(show_on(filter, &show) == MOTECH_OK);
    CHECK(under->show.overlay_count == RUNS + 1 && under->runs[0].quads == &HUD);
    CHECK(under->runs[RUNS].key == key && under->show.design_width == 320);
    CHECK(under->lines.width == 320.0f && under->lines.height == 240.0f);

    /* another depth or another number of rows is another texture */
    MoTechCrtConfig config = preset(MOTECH_CRT_ON);
    config.depth = MOTECH_CRT_MAX_DEPTH;
    use(filter, config);
    CHECK(show_on(filter, &show) == MOTECH_OK);
    const uint64_t deeper = under->runs[RUNS].key;
    show.dest.height = TALLEST;
    CHECK(show_on(filter, &show) == MOTECH_OK);
    CHECK(deeper != key && under->runs[RUNS].key != deeper && under->runs[RUNS].key != key);
}

static void on_done(void *user, int status) {
    *(int *)user = status;
}

static void refused(const MoTechCrtFilter *filter, const Under *under, MoTechGpuShow show,
                    int status) {
    int done = MOTECH_OK;
    const int shows = under->shows;
    const MoTechGpuReadback capture = {.done = on_done, .user = &done};
    show.capture = &capture;
    CHECK(show_on(filter, &show) == status && done == status && under->shows == shows);
    const MoTechGpuApi *api = table_of(filter);
    CHECK(strcmp(api->error(api->self), "device") != 0);
}

static void check_hostile_shows(MoTechCrtFilter *filter, const Under *under) {
    MoTechCrtConfig config = preset(MOTECH_CRT_ON);
    config.lines = MOTECH_CRT_MIN_LINES;
    use(filter, config);
    const MoTechGpuShow good = plain_show(640, 480);
    MoTechGpuShow show = good;
    show.overlay_count = 1;
    refused(filter, under, show, MOTECH_ERR_INVALID);
    show.overlay = HUD_RUNS;
    show.overlay_count = RUNS + 1;
    refused(filter, under, show, MOTECH_ERR_FULL);
    show = good;
    show.dest.height = INT32_MAX;
    refused(filter, under, show, MOTECH_ERR_FULL);
    show.dest.height = (int32_t)(MOTECH_CRT_MAX_ROWS * MOTECH_CRT_MIN_LINES);
    CHECK(show_on(filter, &show) == MOTECH_OK);
    show.dest.height += (int32_t)MOTECH_CRT_MIN_LINES;
    refused(filter, under, show, MOTECH_ERR_FULL);

    /* a dest without a row has no line, and the device judges it */
    show = plain_show(0, 480);
    CHECK(show_on(filter, &show) == MOTECH_OK && under->pointer == &show);
    show = plain_show(640, -1);
    CHECK(show_on(filter, &show) == MOTECH_OK && under->pointer == &show);

    const MoTechGpuApi *api = table_of(filter);
    CHECK(show_on(filter, nullptr) == MOTECH_ERR_INVALID);
    show = good;
    show.table.struct_size = sizeof show.table;
    CHECK(show_on(filter, &show) == MOTECH_ERR_CONTRACT);
    CHECK(strcmp(api->error(api->self), "device") != 0);
    CHECK(api->show(nullptr, &good) == MOTECH_ERR_INVALID);
    CHECK(api->replay(nullptr, nullptr) == MOTECH_ERR_INVALID);
    CHECK(api->limits(nullptr, nullptr) == MOTECH_ERR_INVALID);
    CHECK(api->gpu_time(nullptr, nullptr) == MOTECH_ERR_INVALID);
    api->forget(nullptr);
    CHECK(strcmp(api->error(nullptr), "there is no filter") == 0);
    CHECK(show_on(filter, &good) == MOTECH_OK && strcmp(api->error(api->self), "device") == 0);
}

static void check_config(MoTechCrtFilter *filter) {
    const MoTechCrtConfig good = preset(MOTECH_CRT_ON);
    CHECK(good.lines == 240 && good.depth == 35 && preset(MOTECH_CRT_OFF).lines == 240);
    const uint32_t fine[][2] = {{MOTECH_CRT_MIN_LINES, MOTECH_CRT_MIN_DEPTH},
                                {MOTECH_CRT_MAX_LINES, MOTECH_CRT_MAX_DEPTH}};
    for (size_t i = 0; i < sizeof fine / sizeof fine[0]; i++) {
        MoTechCrtConfig config = good;
        config.lines = fine[i][0];
        config.depth = fine[i][1];
        use(filter, config);
    }
    const uint32_t bad[][3] = {{MOTECH_CRT_ON + 1, 240, 35},
                               {MOTECH_CRT_OFF, MOTECH_CRT_MIN_LINES - 1, 35},
                               {MOTECH_CRT_ON, MOTECH_CRT_MAX_LINES + 1, 35},
                               {MOTECH_CRT_ON, 240, MOTECH_CRT_MIN_DEPTH - 1},
                               {MOTECH_CRT_ON, 240, MOTECH_CRT_MAX_DEPTH + 1}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        MoTechCrtConfig config = good;
        config.mode = bad[i][0];
        config.lines = bad[i][1];
        config.depth = bad[i][2];
        CHECK(motech_crt_set_config(filter, &config) == MOTECH_ERR_INVALID);
    }
    MoTechCrtConfig old = good;
    old.table.struct_size = sizeof old.table;
    CHECK(motech_crt_set_config(filter, &old) == MOTECH_ERR_CONTRACT);
    CHECK(motech_crt_set_config(filter, nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_crt_set_config(nullptr, &good) == MOTECH_ERR_INVALID);
    CHECK(motech_crt_preset(MOTECH_CRT_ON + 1, &old) == MOTECH_ERR_INVALID);
    CHECK(motech_crt_preset(MOTECH_CRT_ON, nullptr) == MOTECH_ERR_INVALID);
}

static void check_create(const MoTechGpuApi *inner) {
    MoTechCrtFilter *none = nullptr;
    CHECK(motech_crt_create(nullptr, 1, &none) == MOTECH_ERR_INVALID);
    CHECK(motech_crt_create(inner, MOTECH_CRT_MAX_RUNS + 1, &none) == MOTECH_ERR_INVALID);
    CHECK(motech_crt_create(inner, 1, nullptr) == MOTECH_ERR_INVALID);
    MoTechGpuApi broken = *inner;
    broken.error = nullptr;
    CHECK(motech_crt_create(&broken, 1, &none) == MOTECH_ERR_CONTRACT && none == nullptr);
    CHECK(motech_crt_api(nullptr) == nullptr);
    motech_crt_destroy(nullptr);

    /* a title without an overlay needs no room */
    CHECK(motech_crt_create(inner, 0, &none) == MOTECH_OK);
    if (none) {
        use(none, preset(MOTECH_CRT_ON));
        const MoTechGpuShow show = plain_show(8, 8);
        CHECK(show_on(none, &show) == MOTECH_OK);
    }
    motech_crt_destroy(none);
}

/** The software device with a picture of the title and the pixels of its last shows. */
typedef struct Screen {
    MoTechGpuSoft *soft;
    uint32_t scene[SCENE_WIDE * SCENE_HIGH];
    uint32_t bare[PIXELS], lined[PIXELS];
    int32_t height;
} Screen;

static void take(const Screen *screen, const MoTechGpuApi *api, MoTechGpuShow show,
                 uint32_t *pixels) {
    int done = MOTECH_ERR_IO;
    const MoTechGpuReadback capture = {.rect = {0, 0, WIDE, screen->height},
                                       .pixels = pixels,
                                       .pixel_count = (size_t)WIDE * (size_t)screen->height,
                                       .done = on_done,
                                       .user = &done};
    show.capture = &capture;
    CHECK(api->show(api->self, &show) == MOTECH_OK && done == MOTECH_OK);
}

/** The picture of the title in black bars, with a white overlay over its right half or without. */
static MoTechGpuShow screen_show(Screen *screen, int32_t height, bool overlaid) {
    static const MoTechGpuOverlayQuad half = {
        .x = 160.0f, .width = 160.0f, .height = 240.0f, .color = {1.0f, 1.0f, 1.0f, 1.0f}};
    static const MoTechGpuOverlayRun run = {.quads = &half, .quad_count = 1};
    screen->height = height;
    CHECK(motech_gpu_soft_set_output(screen->soft, WIDE, height) == MOTECH_OK);
    MoTechGpuShow show = plain_show(WIDE, height - 2 * BAR);
    show.dest.y = BAR;
    show.target = 1;
    show.source = (MoTechGpuRect){0, 0, SCENE_WIDE, SCENE_HIGH};
    show.design_width = 320;
    show.design_height = 240;
    show.overlay = &run;
    show.overlay_count = overlaid ? 1 : 0;
    return show;
}

/** True when both pictures of the current output are the same bits. */
static bool same_pixels(const Screen *screen) {
    size_t bytes = (size_t)WIDE * (size_t)screen->height * sizeof(uint32_t);
    return memcmp(screen->bare, screen->lined, bytes) == 0;
}

/** The largest distance of a byte of a pixel from the bare one times a factor. The alpha stays. */
static int pixel_error(uint32_t bare, uint32_t lined, double keep) {
    int worst = 0;
    for (uint32_t shift = 0; shift < 32; shift += 8) {
        double from = (double)(bare >> shift & 0xffu);
        int want = (int)lround(shift == 24 ? from : from * keep);
        int off = abs(want - (int)(lined >> shift & 0xffu));
        worst = off > worst ? off : worst;
    }
    return worst;
}

/** Every pixel is the bare one times the rule, within the rounding of its byte and of the alpha. */
static void check_pixels(const Screen *screen, int32_t high, uint32_t rows, uint32_t depth) {
    int worst = 0;
    for (uint32_t row = 0; row < (uint32_t)high; row++) {
        double keep = pow(motech_crt_row_light(row, rows, depth), 1.0 / 2.2);
        for (size_t x = 0; x < WIDE; x++) {
            size_t at = ((size_t)row + BAR) * WIDE + x;
            int off = pixel_error(screen->bare[at], screen->lined[at], keep);
            worst = off > worst ? off : worst;
        }
    }
    CHECK(worst <= 1);
    const size_t below = ((size_t)high + BAR) * WIDE;
    for (size_t i = 0; i < (size_t)BAR * WIDE; i++) {
        CHECK(screen->lined[i] == BLACK && screen->lined[below + i] == BLACK);
    }
}

static void check_software(Screen *screen, MoTechCrtFilter *filter) {
    static const struct {
        int32_t height;
        uint32_t lines, depth;
    } cases[] = {{2160, 240, 35}, {1080, 240, 35}, {1080, 100, 80}, {97, 720, 80}, {480, 240, 1}};
    const MoTechGpuApi *plain = motech_gpu_soft_api(screen->soft);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        MoTechCrtConfig config = preset(MOTECH_CRT_ON);
        config.lines = cases[i].lines;
        config.depth = cases[i].depth;
        const MoTechGpuShow show = screen_show(screen, cases[i].height, i % 2 == 0);
        take(screen, plain, show, screen->bare);
        config.mode = MOTECH_CRT_OFF;
        use(filter, config);
        take(screen, table_of(filter), show, screen->lined);
        CHECK(same_pixels(screen));
        config.mode = MOTECH_CRT_ON;
        use(filter, config);
        take(screen, table_of(filter), show, screen->lined);
        CHECK(!same_pixels(screen));
        check_pixels(screen, show.dest.height, motech_crt_rows(show.dest.height, config.lines),
                     config.depth);
    }
}

/** A filter that moves and dims a show gives the same pixels above and below the lines. */
static void check_orders(Screen *screen, const MoTechGpuApi *device) {
    Under below;
    Under above;
    under_init(&below, device);
    MoTechCrtFilter *outer = filter_around(&below.api);
    MoTechCrtFilter *inner = filter_around(device);
    if (outer && inner) {
        use(outer, preset(MOTECH_CRT_ON));
        use(inner, preset(MOTECH_CRT_ON));
        under_init(&above, table_of(inner));
        const MoTechGpuShow show = screen_show(screen, 1080, true);
        take(screen, table_of(outer), show, screen->lined);
        take(screen, &above.api, show, screen->bare);
        CHECK(same_pixels(screen));
        /* dest moved by 2 rows, and its first row with it */
        size_t first = (size_t)(BAR - 2) * WIDE + 1;
        CHECK(screen->lined[first] != BLACK && screen->lined[first - WIDE] == BLACK);
    }
    motech_crt_destroy(outer);
    motech_crt_destroy(inner);
}

static void check_screen(void) {
    static Screen screen;
    screen.soft = motech_gpu_soft_create();
    if (!screen.soft) {
        CHECK(screen.soft != nullptr);
        return;
    }
    for (uint32_t i = 0; i < SCENE_WIDE * SCENE_HIGH; i++) {
        screen.scene[i] = BLACK | (255 - i * 20) | (40 + i * 11) << 8 | (i * 25) << 16;
    }
    const MoTechGpuApi *device = motech_gpu_soft_api(screen.soft);
    MoTechCrtFilter *filter = filter_around(device);
    if (filter) {
        const MoTechGpuCommand loan = {
            .kind = MOTECH_GPU_BORROW_TARGET,
            .as.borrow = {
                .target = 1, .width = SCENE_WIDE, .height = SCENE_HIGH, .object = screen.scene}};
        const MoTechGpuList list = {MOTECH_TABLE_HEADER(MoTechGpuList), &loan, 1, nullptr, 0};
        const MoTechGpuApi *api = table_of(filter);
        CHECK(api->replay(api->self, &list) == MOTECH_OK);
        check_software(&screen, filter);
        check_orders(&screen, device);
    }
    motech_crt_destroy(filter);
    motech_gpu_soft_destroy(screen.soft);
}

int main(void) {
    static Under under;
    under_init(&under, nullptr);
    MoTechCrtFilter *filter = filter_around(&under.api);
    if (!filter) {
        return 1;
    }
    const size_t made = heap_calls;
    CHECK(made > 0);
    check_rule();
    check_off(filter, &under);
    check_run(filter, &under);
    check_hostile_shows(filter, &under);
    check_config(filter);
    CHECK(heap_calls == made);
    motech_crt_destroy(filter);
    check_create(&under.api);
    check_screen();
    return failures ? 1 : 0;
}
