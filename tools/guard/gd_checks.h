#ifndef GD_CHECKS_H
#define GD_CHECKS_H

#include "gd_base.h"
#include "gd_config.h"

/** The loaded tree and the config every check reads. */
typedef struct GdCtx {
    const GdTree *tree;
    const GdConfig *cfg;
} GdCtx;

/** Counts the guard reports at the end of a run. */
typedef struct GdStats {
    size_t files_linted;
    size_t functions_judged;
    size_t modules;
    size_t headers;
} GdStats;

/** Where a run puts its findings: those that fail it and those that only warn. */
typedef struct GdReport {
    GdVec *failed;
    GdVec *warnings;
} GdReport;

/** Checks the module graph, the includes and the CMake links against the declared modules. */
void gd_check_graph(const GdCtx *ctx, GdVec *out);

/** Checks that plugins see only public headers, build alone and are never named by the engine. */
void gd_check_plugins(const GdCtx *ctx, GdVec *out);

/** Checks the C23 bans, the OS isolation, the size bounds and the symbol rules. */
void gd_check_c23(const GdCtx *ctx, GdVec *out);

/** Checks that every public header and function carries the required docblock tags. */
void gd_check_docblocks(const GdCtx *ctx, GdVec *out);

/** Checks the docs folder rules and the one to one parity with the sources. */
void gd_check_docs(const GdCtx *ctx, GdVec *out);

/** Checks that public files hold no internal token and no game name. */
void gd_check_hygiene(const GdCtx *ctx, GdVec *out);

/** Checks that each source of the colocated folders has its test beside it, and the reverse. */
void gd_check_colocated(const GdCtx *ctx, GdVec *out);

/** Checks for bare rates, pixel sizes and aspects and returns how many files were scanned. */
size_t gd_check_timing(const GdCtx *ctx, GdVec *out);

/** Makes the list of every name the checks key of a config accepts, which needs at least one. */
GdVec gd_check_names(void);

/** Runs the selected checks, applies the clean code baseline and fills the statistics. */
void gd_check_all(const GdCtx *ctx, GdReport *report, GdStats *stats);

/** Writes the baseline text that would allow the current debt of the selected clean rules. */
void gd_baseline_text(const GdCtx *ctx, GdBuf *text);

/** Builds the expected generated documentation tree, updating index files that exist. */
void gd_docs_expected(const GdCtx *ctx, GdTree *expected, GdVec *out);

#endif
