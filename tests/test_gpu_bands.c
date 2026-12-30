#include "check.h"
#include "gpu_scene.h"

/*
 * The software device splits its rows into bands. No picture may depend on the split, on the order
 * of the bands or on how the scaler keeps its rows. Each part is a test of its own.
 */

constexpr uint32_t SEEDS = 2;
constexpr uint32_t MOST_PARTS = 1024;

static Scene g_whole;
static Scene g_split;
static uint32_t g_runs;
static uint32_t g_most_parts;

/* Workers without a thread that do the last part first. */
static void backwards(void *self, MoTechWork work, void *context, uint32_t parts) {
    (void)self;
    g_runs++;
    g_most_parts = parts > g_most_parts ? parts : g_most_parts;
    CHECK(parts > 1 && parts <= MOST_PARTS);
    for (uint32_t i = parts; i > 0; i--) {
        work(context, i - 1);
    }
}

static MoTechWorkers workers_of(uint32_t threads) {
    return (MoTechWorkers){MOTECH_TABLE_HEADER(MoTechWorkers), nullptr, threads, backwards};
}

/* The same pictures with and without workers. */
static void same_pixels(uint32_t threads, uint32_t first) {
    MoTechGpuSoft *whole = motech_gpu_soft_create();
    MoTechGpuSoft *split = motech_gpu_soft_create();
    CHECK(whole && split);
    const MoTechWorkers workers = workers_of(threads);
    CHECK_EQ(motech_gpu_soft_set_workers(split, &workers), MOTECH_OK);
    for (uint32_t seed = first; seed < first + SEEDS; seed++) {
        CHECK(scene_draw(&g_whole, whole, seed));
        CHECK(scene_draw(&g_split, split, seed));
        CHECK_EQ(memcmp(g_whole.shown, g_split.shown, sizeof g_whole.shown), 0);
    }
    CHECK(g_runs >= SEEDS); /* the picture was large enough to be split */
    CHECK(g_most_parts > 2);
    motech_gpu_soft_destroy(whole);
    motech_gpu_soft_destroy(split);
}

static void two_threads(void) {
    same_pixels(2, 0);
}

static void three_threads(void) {
    same_pixels(3, 10);
}

static void most_threads(void) {
    same_pixels(MOTECH_WORKERS_MOST, 20);
}

/* The pictures of the device as it was before its loops became vector code. A change of the
 * software renderer that is only about speed keeps them. */
static void known_pictures(void) {
    static const uint64_t known[] = {0x6c86a9a18da7883au, 0x33991482d1b638e5u, 0x1d09c17267aee3e9u,
                                     0x0709ec8e6d68a007u};
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    CHECK(soft);
    for (uint32_t seed = 0; seed < sizeof known / sizeof known[0]; seed++) {
        uint64_t hash = 14695981039346656037u;
        CHECK(scene_draw(&g_whole, soft, seed));
        for (size_t i = 0; i < SCENE_SHOW_PIXELS; i++) {
            hash = (hash ^ g_whole.shown[i]) * 1099511628211u;
        }
        CHECK(hash == known[seed]);
    }
    motech_gpu_soft_destroy(soft);
}

static void test_refusals(void) {
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    MoTechWorkers workers = workers_of(4);
    CHECK_EQ(motech_gpu_soft_set_workers(nullptr, &workers), MOTECH_ERR_INVALID);
    workers.threads = 0;
    CHECK_EQ(motech_gpu_soft_set_workers(soft, &workers), MOTECH_ERR_INVALID);
    workers.threads = MOTECH_WORKERS_MOST + 1;
    CHECK_EQ(motech_gpu_soft_set_workers(soft, &workers), MOTECH_ERR_INVALID);
    workers = workers_of(4);
    workers.run = nullptr;
    CHECK_EQ(motech_gpu_soft_set_workers(soft, &workers), MOTECH_ERR_INVALID);
    workers = workers_of(4);
    workers.table.struct_size--;
    CHECK_EQ(motech_gpu_soft_set_workers(soft, &workers), MOTECH_ERR_CONTRACT);
    workers.table.abi_version = 0;
    CHECK_EQ(motech_gpu_soft_set_workers(soft, &workers), MOTECH_ERR_VERSION);

    /* one thread needs no hand over, and nullptr takes the threads back */
    const uint32_t before = g_runs;
    workers = workers_of(1);
    CHECK_EQ(motech_gpu_soft_set_workers(soft, &workers), MOTECH_OK);
    CHECK(scene_draw(&g_split, soft, 0));
    CHECK_EQ(g_runs, before);
    workers = workers_of(4);
    CHECK_EQ(motech_gpu_soft_set_workers(soft, &workers), MOTECH_OK);
    CHECK_EQ(motech_gpu_soft_set_workers(soft, nullptr), MOTECH_OK);
    CHECK(scene_draw(&g_split, soft, 0));
    CHECK_EQ(g_runs, before);
    motech_gpu_soft_destroy(soft);
}

/* The bilinear filter written out for one color of one pixel, as the contract of a show tells it.
 */
static float mixed(const uint32_t *pixels, int32_t side, float x, float y, uint32_t shift) {
    const float left = floorf(x - 0.5f);
    const float top = floorf(y - 0.5f);
    const float across = x - 0.5f - left;
    const float down = y - 0.5f - top;
    float rows[2];
    for (int32_t i = 0; i < 2; i++) {
        float ends[2];
        for (int32_t k = 0; k < 2; k++) {
            const float column = fminf(fmaxf(left + (float)k, 0.0f), (float)(side - 1));
            const float row = fminf(fmaxf(top + (float)i, 0.0f), (float)(side - 1));
            const uint32_t pixel = pixels[(int32_t)row * side + (int32_t)column];
            ends[k] = (float)(pixel >> shift & 0xffu) / 255.0f;
        }
        rows[i] = ends[0] + (ends[1] - ends[0]) * across;
    }
    return rows[0] + (rows[1] - rows[0]) * down;
}

/* A stretch by a broken factor, up and down, against the filter written out. */
static void test_stretch(void) {
    constexpr int32_t SIDE = 24;
    constexpr int32_t LARGEST = 61;
    static uint32_t shown[LARGEST * LARGEST];
    static const int32_t sizes[] = {LARGEST, SIDE, 7};
    uint32_t pixels[SIDE * SIDE];
    scene_make(&g_whole, 0);
    scene_texels(&g_whole, pixels, sizeof pixels / sizeof pixels[0]);
    MoTechGpuSoft *soft = motech_gpu_soft_create();
    const MoTechGpuApi *api = motech_gpu_soft_api(soft);
    const MoTechGpuCommand c[] = {
        {.kind = MOTECH_GPU_CREATE_TARGET, .as.target = {1, SIDE, SIDE, 0}},
        {.kind = MOTECH_GPU_UPLOAD_TARGET,
         .as.upload = {.name = 1,
                       .rect = {0, 0, SIDE, SIDE},
                       .grid_width = SIDE,
                       .grid_height = SIDE,
                       .pixels = pixels,
                       .pixel_count = sizeof pixels / sizeof pixels[0]}}};
    CHECK(scene_replay(&g_whole, api, c, 2));
    for (size_t n = 0; n < sizeof sizes / sizeof sizes[0]; n++) {
        const int32_t size = sizes[n];
        int status = MOTECH_ERR_IO;
        const MoTechGpuReadback capture = {.rect = {0, 0, size, size},
                                           .pixels = shown,
                                           .pixel_count = (size_t)size * (size_t)size,
                                           .done = scene_done,
                                           .user = &status};
        const MoTechGpuShow show = {.table = MOTECH_TABLE_HEADER(MoTechGpuShow),
                                    .target = 1,
                                    .source = {0, 0, SIDE, SIDE},
                                    .dest = {0, 0, size, size},
                                    .linear = 1,
                                    .brightness = 1.0f,
                                    .capture = &capture};
        CHECK_EQ(motech_gpu_soft_set_output(soft, size, size), MOTECH_OK);
        CHECK_EQ(api->show(api->self, &show), MOTECH_OK);
        int wrong = 0;
        for (int32_t i = 0; i < size * size; i++) {
            const int32_t column = i % size;
            const int32_t row = i / size;
            const float x = ((float)column + 0.5f) * (float)SIDE / (float)size;
            const float y = ((float)row + 0.5f) * (float)SIDE / (float)size;
            for (uint32_t shift = 0; shift < 24; shift += 8) {
                const float want = mixed(pixels, SIDE, x, y, shift) * 255.0f;
                const float got = (float)(shown[i] >> shift & 0xffu);
                wrong += fabsf(want - got) > 0.501f;
            }
            wrong += shown[i] >> 24u != 0xffu;
        }
        CHECK_EQ(wrong, 0);
    }
    motech_gpu_soft_destroy(soft);
}

int main(int argc, char **argv) {
    static const TestPart parts[] = {{"two", two_threads},        {"three", three_threads},
                                     {"most", most_threads},      {"known", known_pictures},
                                     {"refusals", test_refusals}, {"stretch", test_stretch}};
    test_begin();
    test_run_part(argc, argv, parts, sizeof parts / sizeof parts[0]);
    return test_finish();
}
