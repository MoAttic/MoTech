#ifndef GD_FIXTURE_H
#define GD_FIXTURE_H

#include <string.h>

#include "check.h"
#include "gd_checks.h"
#include "gd_clean.h"

/* Every check and every rule family of the guard. */
#define FX_CHECKS                                                                                  \
    "checks = graph plugins c23 docblocks docs hygiene colocated timing clean safety\n"

/* A config without the checks key, which a test that selects its own checks adds to. */
#define FX_CFG_CORE                                                                                \
    "root = .\n"                                                                                   \
    "profile = c23\n"                                                                              \
    "boundary_marker = motech:cartridge-boundary\n"                                                \
    "baseline = base.txt\n"                                                                        \
    "clean_dirs = src\n"                                                                           \
    "header_dirs = include/motech\n"                                                               \
    "source_dirs = src\n"                                                                          \
    "suppress_dirs = include src tests\n"                                                          \
    "symbol_prefix = motech_\n"                                                                    \
    "guard_prefix = MOTECH_\n"                                                                     \
    "os_allow = src/core/fs.c\n"                                                                   \
    "banned_calls = strcpy atoi gets\n"                                                            \
    "stdio_calls = puts putchar\n"

/* A small config that most tests share. Every list is in memory, no test touches the disk. */
#define FX_CFG_BASE FX_CFG_CORE FX_CHECKS

/* Adds one file to a tree. */
static inline void fx_add(GdTree *tree, const char *path, const char *text) {
    gd_tree_add(tree, path, text, strlen(text));
}

/* Runs every check of a tree, returns the failing findings and fills the warnings. */
static inline GdVec fx_run_warned(const char *cfg_text, GdTree *tree, GdVec *warnings) {
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    GdStats stats = {0};
    if (!gd_config_parse(&cfg, "test.cfg", cfg_text, &found)) {
        gd_config_free(&cfg);
        return found;
    }
    gd_tree_sort(tree);
    GdCtx ctx = {.tree = tree, .cfg = &cfg};
    GdReport report = {.failed = &found, .warnings = warnings};
    gd_check_all(&ctx, &report, &stats);
    gd_config_free(&cfg);
    return found;
}

/* Runs every check of a tree under a config text and returns the failing findings. */
static inline GdVec fx_run(const char *cfg_text, GdTree *tree) {
    GdVec warnings = gd_vec_make(sizeof(GdFinding));
    GdVec found = fx_run_warned(cfg_text, tree, &warnings);
    gd_vec_free(&warnings);
    return found;
}

/* Counts the findings of one rule id. */
static inline int fx_count(const GdVec *found, const char *rule) {
    int count = 0;
    for (size_t i = 0; i < found->count; i++) {
        const GdFinding *item = gd_vec_at(found, i);
        count += strcmp(item->rule, rule) == 0 ? 1 : 0;
    }
    return count;
}

/* Counts the findings whose rule id starts with a prefix. */
static inline int fx_count_prefix(const GdVec *found, const char *prefix) {
    int count = 0;
    for (size_t i = 0; i < found->count; i++) {
        const GdFinding *item = gd_vec_at(found, i);
        count += strncmp(item->rule, prefix, strlen(prefix)) == 0 ? 1 : 0;
    }
    return count;
}

/* Runs one source file under the base config and counts one rule. */
static inline int fx_rule_in(const char *path, const char *code, const char *rule) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, path, code);
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(FX_CFG_BASE, &tree);
    int count = fx_count(&found, rule);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return count;
}

#endif
