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

/** Checks the module graph, the includes and the CMake links against the declared modules. */
void gd_check_graph(const GdCtx *ctx, GdVec *out);

/**
 * Holds the link graph of a build to the shipping targets of the config: every library is linked
 * into one of them or stands in reach_allow. The path names the graph in the findings.
 */
void gd_check_reach(const GdConfig *cfg, const char *path, const char *graph, GdVec *out);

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

/** Checks that the CMake files turn every strict warning into an error. */
void gd_check_warnings(const GdCtx *ctx, GdVec *out);

/** Checks that the clang-tidy config names its checks and fails on every warning. */
void gd_check_tidy_config(const GdCtx *ctx, GdVec *out);

/** Checks that address and undefined behavior sanitizer presets exist and CI runs them. */
void gd_check_sanitizers(const GdCtx *ctx, GdVec *out);

/** Checks that no unit test calls a real file, socket, clock or process function. */
void gd_check_mocked_io(const GdCtx *ctx, GdVec *out);

/** Checks that every header of a C23 tree holds no C++ construct. */
void gd_check_c23_header(const GdCtx *ctx, GdVec *out);

/** Checks that a native tree holds no file of a scripting language. */
void gd_check_stray_language(const GdCtx *ctx, GdVec *out);

/** Checks that ThinLTO keeps a capped cache and a capped job count. */
void gd_check_thinlto(const GdCtx *ctx, GdVec *out);

/** Checks that third party static libraries build without LTO. */
void gd_check_third_party_lto(const GdCtx *ctx, GdVec *out);

/** Checks that precompiled headers are off around every fetched dependency. */
void gd_check_pch(const GdCtx *ctx, GdVec *out);

/** Checks that no dependency revision comes from git describe. */
void gd_check_revision(const GdCtx *ctx, GdVec *out);

/** Checks that fetched dependencies never touch the network. */
void gd_check_offline(const GdCtx *ctx, GdVec *out);

/**
 * Checks the milestone gates of a port: the seedable random seam, then the one timing module when
 * the config runs that gate.
 */
void gd_check_milestones(const GdCtx *ctx, GdVec *out);

/** Makes the list of every name the checks key of a config accepts, which needs at least one. */
GdVec gd_check_names(void);

/** Runs the selected checks, applies the clean code baseline and fills the statistics. */
void gd_check_all(const GdCtx *ctx, GdVec *out, GdStats *stats);

/** Writes the baseline text that would allow the current debt of the selected clean rules. */
void gd_baseline_text(const GdCtx *ctx, GdBuf *text);

/** Builds the expected generated documentation tree, updating index files that exist. */
void gd_docs_expected(const GdCtx *ctx, GdTree *expected, GdVec *out);

#endif
