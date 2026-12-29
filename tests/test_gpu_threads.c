#include "check.h"
#include "gpu_scene.h"
#include "worker_pool.h"

/* The software device on real threads. ThreadSanitizer runs this test too. */

constexpr uint32_t SEEDS = 2;
constexpr uint32_t THREADS = 4;

static Scene g_alone;
static Scene g_shared;

int main(void) {
    test_begin();
    CHECK(worker_pool_create(0) == nullptr);
    WorkerPool *pool = worker_pool_create(THREADS);
    MoTechGpuSoft *alone = motech_gpu_soft_create();
    MoTechGpuSoft *shared = motech_gpu_soft_create();
    CHECK(pool && alone && shared);
    if (pool && alone && shared) {
        const MoTechWorkers workers = worker_pool_table(pool);
        CHECK_EQ(workers.threads, THREADS);
        CHECK_EQ(motech_gpu_soft_set_workers(shared, &workers), MOTECH_OK);
        for (uint32_t seed = 100; seed < 100 + SEEDS; seed++) {
            CHECK(scene_draw(&g_alone, alone, seed));
            CHECK(scene_draw(&g_shared, shared, seed));
            CHECK_EQ(memcmp(g_alone.shown, g_shared.shown, sizeof g_alone.shown), 0);
        }
    }
    motech_gpu_soft_destroy(shared);
    motech_gpu_soft_destroy(alone);
    worker_pool_destroy(pool);
    return test_finish();
}
