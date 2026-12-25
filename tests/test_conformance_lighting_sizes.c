#include "check.h"
#include "motech/conformance.h"
#include "param.h"
#include "weird.h"

/*
 * The shared lighting check at the weird surfaces. Each side of a surface is drawn as a strip, so
 * that the frame stays inside the CPU budget. The argument names the surface. The strips of the
 * largest surface are a test each.
 */

typedef struct Surface {
    const char *name;
    MoTechParamSize strips[2];
    size_t strip_count;
} Surface;

/* Runs the check at the size of the case. */
static bool lit_at_size(const MoTechParamCase *item, void *user) {
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    int status = motech_conformance_lighting_size(&report, user, (uint32_t)item->width,
                                                  (uint32_t)item->height);
    if (status != MOTECH_OK) {
        (void)fprintf(stderr, "%s\n", report.first_failure);
    }
    return status == MOTECH_OK && report.failed == 0 && report.passed > 0;
}

int main(int argc, char **argv) {
    test_begin();
    static const Surface surfaces[4] = {
        {"max_wide", {{(int)WEIRD_MAX_W, 2}}, 1},
        {"max_tall", {{2, (int)WEIRD_MAX_H}}, 1},
        {"mid", {{(int)WEIRD_MID_W, 6}, {6, (int)WEIRD_MID_H}}, 2},
        {"tall", {{(int)WEIRD_TALL_W, 5}, {5, (int)WEIRD_TALL_H}}, 2},
    };
    MoTechSoftScene *scene = motech_soft_scene_create();
    CHECK(scene != nullptr);
    MoTechSceneApi api = *motech_soft_scene_api(scene);
    size_t ran = 0;
    for (size_t i = 0; i < 4; i++) {
        if (argc != 2 || strcmp(argv[1], surfaces[i].name) != 0) {
            continue;
        }
        const MoTechParamTable table = {.sizes = surfaces[i].strips,
                                        .size_count = surfaces[i].strip_count};
        const MoTechParamRun run = {lit_at_size, motech_param_print, &api};
        CHECK(motech_param_ok(motech_param_run(&table, &run)));
        ran++;
    }
    CHECK_EQ(ran, 1u);
    motech_soft_scene_destroy(scene);
    return test_finish();
}
