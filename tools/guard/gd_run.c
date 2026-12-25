#include "gd_checks.h"
#include "gd_clean.h"

void gd_check_all(const GdCtx *ctx, GdVec *out, GdStats *stats) {
    gd_check_graph(ctx, out);
    gd_check_plugins(ctx, out);
    gd_check_c23(ctx, out);
    gd_check_docblocks(ctx, out);
    gd_check_docs(ctx, out);
    gd_check_hygiene(ctx, out);
    gd_check_colocated(ctx, out);
    stats->files_linted = gd_check_timing(ctx, out);
    stats->modules = gd_cfg_list(ctx->cfg, GD_KEY_MODULE)->count;
    stats->headers = gd_cfg_list(ctx->cfg, GD_KEY_HEADER)->count;
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdVec registry = gd_registry_default();
    stats->functions_judged = gd_run_clean(ctx->tree, ctx->cfg, &registry, &found);
    GdVec allowed = gd_vec_make(sizeof(GdBaseEntry));
    if (gd_baseline_load(ctx->tree, ctx->cfg, &allowed, out)) {
        gd_baseline_apply(&found, &allowed, gd_cfg_one(ctx->cfg, GD_KEY_BASELINE), out);
    }
    gd_vec_free(&allowed);
    gd_vec_free(&registry);
    gd_vec_free(&found);
}

void gd_baseline_text(const GdCtx *ctx, GdBuf *text) {
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdVec registry = gd_registry_default();
    (void)gd_run_clean(ctx->tree, ctx->cfg, &registry, &found);
    gd_baseline_render(&found, text);
    gd_vec_free(&registry);
    gd_vec_free(&found);
}
