#include "param.h"

#include <stdio.h>

/* True when the size axis is absent or every one of its entries is positive. */
static bool sizes_valid(const MoTechParamTable *table) {
    if ((table->sizes == nullptr) != (table->size_count == 0)) {
        return false;
    }
    for (size_t i = 0; i < table->size_count; i++) {
        if (table->sizes[i].width <= 0 || table->sizes[i].height <= 0) {
            return false;
        }
    }
    return true;
}

/* True when the rate axis is absent or every one of its entries is positive. */
static bool rates_valid(const MoTechParamTable *table) {
    if ((table->rates == nullptr) != (table->rate_count == 0)) {
        return false;
    }
    for (size_t i = 0; i < table->rate_count; i++) {
        if (table->rates[i] <= 0) {
            return false;
        }
    }
    return true;
}

static bool accepted(const MoTechParamTable *table, const MoTechParamRun *run) {
    if (table == nullptr || run == nullptr || run->check == nullptr || run->fail == nullptr) {
        return false;
    }
    bool any_axis = table->size_count > 0 || table->rate_count > 0;
    return any_axis && sizes_valid(table) && rates_valid(table);
}

/* Runs the cases of one size, one for each rate or a single one without a rate axis. */
static void run_rates(const MoTechParamTable *table, const MoTechParamRun *run,
                      MoTechParamCase item, MoTechParamResult *result) {
    size_t count = table->rate_count > 0 ? table->rate_count : 1;
    for (size_t i = 0; i < count; i++) {
        item.index = result->cases;
        item.hz = table->rate_count > 0 ? table->rates[i] : 0;
        result->cases++;
        if (!run->check(&item, run->user)) {
            result->failed++;
            run->fail(&item, run->user);
        }
    }
}

MoTechParamResult motech_param_run(const MoTechParamTable *table, const MoTechParamRun *run) {
    MoTechParamResult result = {.cases = 0, .failed = 0, .refused = !accepted(table, run)};
    if (result.refused) {
        return result;
    }
    size_t count = table->size_count > 0 ? table->size_count : 1;
    for (size_t i = 0; i < count; i++) {
        MoTechParamCase item = {0};
        if (table->size_count > 0) {
            item.width = table->sizes[i].width;
            item.height = table->sizes[i].height;
        }
        run_rates(table, run, item, &result);
    }
    return result;
}

bool motech_param_ok(MoTechParamResult result) {
    return !result.refused && result.cases > 0 && result.failed == 0;
}

void motech_param_print(const MoTechParamCase *item, void *) {
    (void)fprintf(stderr, "case %zu failed: size %dx%d, rate %d Hz\n", item->index, item->width,
                  item->height, item->hz);
}
