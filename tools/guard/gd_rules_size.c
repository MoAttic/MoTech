#include "gd_clean.h"

/** Rule id for function length and statement count. */
static const char *const RULE_SIZE = "clean.function-size";

/** Rule id for cyclomatic complexity. */
static const char *const RULE_COMPLEXITY = "clean.function-complexity";

/** Rule id for nesting depth. */
static const char *const RULE_NESTING = "clean.nesting";

/** Rule id for cognitive complexity. */
static const char *const RULE_COGNITIVE = "clean.cognitive-complexity";

/** Rule id for the parameter count. */
static const char *const RULE_PARAMETERS = "clean.parameters";

/** Returns function number index of the parsed file, counted in source order. */
static const GdFunc *gd_func_at(const GdCleanFile *file, size_t index) {
    return gd_vec_at(&file->parsed->funcs, index);
}

void gd_judge_function_size(const GdCleanFile *file, GdVec *out) {
    for (size_t i = 0; i < file->parsed->funcs.count; i++) {
        const GdFunc *fn = gd_func_at(file, i);
        GdSite site = {.rule = RULE_SIZE, .path = file->parsed->path, .line = fn->line};
        int length = fn->end_line - fn->line + 1;
        if (length > GD_MAX_FUNCTION_LINES) {
            gd_report(out, site, "\"%s\" is %d lines, limit %d, split it", fn->name, length,
                      GD_MAX_FUNCTION_LINES);
        } else if (fn->metrics.statements > GD_MAX_FUNCTION_STATEMENTS) {
            gd_report(out, site, "\"%s\" has %d statements, limit %d, split it", fn->name,
                      fn->metrics.statements, GD_MAX_FUNCTION_STATEMENTS);
        }
    }
}

void gd_judge_complexity(const GdCleanFile *file, GdVec *out) {
    for (size_t i = 0; i < file->parsed->funcs.count; i++) {
        const GdFunc *fn = gd_func_at(file, i);
        GdSite site = {.rule = RULE_COMPLEXITY, .path = file->parsed->path, .line = fn->line};
        int over = fn->metrics.complexity - file->max_complexity;
        if (over > 0) {
            gd_report(out, site, "\"%s\" has complexity %d, limit %d, extract branches", fn->name,
                      fn->metrics.complexity, file->max_complexity);
            gd_weigh(out, over);
        }
    }
}

void gd_judge_nesting(const GdCleanFile *file, GdVec *out) {
    for (size_t i = 0; i < file->parsed->funcs.count; i++) {
        const GdFunc *fn = gd_func_at(file, i);
        GdSite site = {.rule = RULE_NESTING, .path = file->parsed->path, .line = fn->line};
        if (fn->metrics.nesting > GD_MAX_NESTING) {
            gd_report(out, site, "\"%s\" nests %d deep, limit %d, use early returns", fn->name,
                      fn->metrics.nesting, GD_MAX_NESTING);
        }
    }
}

void gd_judge_duplicate(const GdCleanFile *file, GdVec *out) {
    (void)out; /* a copy is known once every file is in */
    gd_clones_add(file->clones, file->parsed);
}

void gd_judge_cognitive(const GdCleanFile *file, GdVec *out) {
    for (size_t i = 0; i < file->parsed->funcs.count; i++) {
        const GdFunc *fn = gd_func_at(file, i);
        GdSite site = {.rule = RULE_COGNITIVE, .path = file->parsed->path, .line = fn->line};
        if (fn->metrics.cognitive > GD_MAX_COGNITIVE) {
            gd_report(out, site, "\"%s\" has cognitive complexity %d, limit %d, simplify it",
                      fn->name, fn->metrics.cognitive, GD_MAX_COGNITIVE);
        }
    }
}

void gd_judge_parameters(const GdCleanFile *file, GdVec *out) {
    for (size_t i = 0; i < file->parsed->funcs.count; i++) {
        const GdFunc *fn = gd_func_at(file, i);
        GdSite site = {.rule = RULE_PARAMETERS, .path = file->parsed->path, .line = fn->line};
        if (fn->params > GD_MAX_PARAMETERS) {
            gd_report(out, site, "\"%s\" takes %d parameters, limit %d, pass a struct", fn->name,
                      fn->params, GD_MAX_PARAMETERS);
        }
    }
}
