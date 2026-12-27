#include <string.h>

#include "gd_checks.h"
#include "gd_clean.h"

/** One top level check: the name the checks key selects it by and the function that runs it. */
typedef struct GdCheck {
    const char *name;
    void (*run)(const GdCtx *ctx, GdVec *out);
} GdCheck;

static const GdCheck GD_CHECKS[] = {
    {"graph", gd_check_graph},
    {"plugins", gd_check_plugins},
    {"c23", gd_check_c23},
    {"docblocks", gd_check_docblocks},
    {"docs", gd_check_docs},
    {"hygiene", gd_check_hygiene},
    {"colocated", gd_check_colocated},
    {"quality.warnings", gd_check_warnings},
    {"quality.clang-tidy", gd_check_tidy_config},
    {"quality.sanitizers", gd_check_sanitizers},
    {"quality.mocked-io", gd_check_mocked_io},
    {"quality.c23-header", gd_check_c23_header},
    {"quality.stray-language", gd_check_stray_language},
    {"cache.thinlto", gd_check_thinlto},
    {"cache.third-party-lto", gd_check_third_party_lto},
    {"cache.pch", gd_check_pch},
    {"cache.revision", gd_check_revision},
    {"cache.offline", gd_check_offline},
};

/** Number of rows in the check table. */
static const size_t GD_CHECK_ROWS = sizeof GD_CHECKS / sizeof GD_CHECKS[0];

/** Name of the timing check, which also counts the files it scans. */
static const char *const GD_TIMING = "timing";

/** The check and rule families. The name of one selects every id that starts with it. */
static const char *const GD_FAMILIES[] = {"clean", "safety", "boundary", "quality", "cache"};

/** True when the config runs this name. */
static bool gd_selected(const GdConfig *cfg, const char *name) {
    return gd_list_has(gd_cfg_list(cfg, GD_KEY_CHECKS), name);
}

/** True when the config runs a check or a rule, by its own id or by its family. */
static bool gd_rule_selected(const GdConfig *cfg, const char *id) {
    for (size_t i = 0; i < sizeof GD_FAMILIES / sizeof GD_FAMILIES[0]; i++) {
        size_t len = strlen(GD_FAMILIES[i]);
        if (strncmp(id, GD_FAMILIES[i], len) == 0 && id[len] == '.' &&
            gd_selected(cfg, GD_FAMILIES[i])) {
            return true;
        }
    }
    return gd_selected(cfg, id);
}

/** Makes the registry of the clean, safety and boundary rules the config runs. */
static GdVec gd_selected_rules(const GdConfig *cfg) {
    GdVec all = gd_registry_default();
    GdVec chosen = gd_registry_make();
    for (size_t i = 0; i < all.count; i++) {
        const GdRule *rule = gd_vec_at(&all, i);
        if (gd_rule_selected(cfg, rule->id)) {
            (void)gd_registry_add(&chosen, *rule);
        }
    }
    gd_vec_free(&all);
    return chosen;
}

GdVec gd_check_names(void) {
    GdVec names = gd_list_make();
    for (size_t i = 0; i < GD_CHECK_ROWS; i++) {
        gd_list_add(&names, GD_CHECKS[i].name);
    }
    gd_list_add(&names, GD_TIMING);
    for (size_t i = 0; i < sizeof GD_FAMILIES / sizeof GD_FAMILIES[0]; i++) {
        gd_list_add(&names, GD_FAMILIES[i]);
    }
    GdVec registry = gd_registry_default();
    for (size_t i = 0; i < registry.count; i++) {
        const GdRule *rule = gd_vec_at(&registry, i);
        gd_list_add(&names, rule->id);
    }
    gd_vec_free(&registry);
    return names;
}

/** Runs the chosen clean rules and holds their findings against the baseline. */
static void gd_check_clean(const GdCtx *ctx, const GdVec *registry, GdVec *out, GdStats *stats) {
    GdVec found = gd_vec_make(sizeof(GdFinding));
    stats->functions_judged = gd_run_clean(ctx->tree, ctx->cfg, registry, &found);
    GdVec allowed = gd_vec_make(sizeof(GdBaseEntry));
    if (gd_baseline_load(ctx->tree, ctx->cfg, &allowed, out)) {
        gd_baseline_keep(&allowed, GD_DEBT_GUARD);
        gd_baseline_excess(&found, &allowed, out);
        gd_baseline_stale(&found, &allowed, gd_cfg_one(ctx->cfg, GD_KEY_BASELINE), out);
    }
    gd_vec_free(&allowed);
    gd_vec_free(&found);
}

void gd_check_all(const GdCtx *ctx, GdVec *out, GdStats *stats) {
    for (size_t i = 0; i < GD_CHECK_ROWS; i++) {
        if (gd_rule_selected(ctx->cfg, GD_CHECKS[i].name)) {
            GD_CHECKS[i].run(ctx, out);
        }
    }
    if (gd_selected(ctx->cfg, GD_TIMING)) {
        stats->files_linted = gd_check_timing(ctx, out);
    }
    stats->modules = gd_cfg_list(ctx->cfg, GD_KEY_MODULE)->count;
    stats->headers = gd_cfg_list(ctx->cfg, GD_KEY_HEADER)->count;
    GdVec registry = gd_selected_rules(ctx->cfg);
    if (registry.count > 0) {
        gd_check_clean(ctx, &registry, out, stats);
    }
    gd_vec_free(&registry);
}

void gd_baseline_text(const GdCtx *ctx, GdBuf *text) {
    GdVec registry = gd_selected_rules(ctx->cfg);
    if (registry.count > 0) {
        GdVec found = gd_vec_make(sizeof(GdFinding));
        (void)gd_run_clean(ctx->tree, ctx->cfg, &registry, &found);
        gd_baseline_render(&found, text);
        gd_vec_free(&found);
    }
    gd_vec_free(&registry);
}
