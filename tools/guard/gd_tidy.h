#ifndef GD_TIDY_H
#define GD_TIDY_H

#include "gd_checks.h"

/** What one clang-tidy run covered and what it found. */
typedef struct GdTidyRun {
    bool full;
    bool analyzer;
    GdVec files;
    GdVec found;
} GdTidyRun;

/**
 * Reads the report of cmake/motech_tidy.sh. It holds the line tidy-run with the mode, a line
 * tidy-file for each checked file and then the output of clang-tidy. A report without a mode or
 * without a file is refused, since it would pass for a clean run.
 */
bool gd_tidy_parse(const char *text, size_t len, GdTidyRun *run, GdVec *out);

/** Frees the lists of a run. */
void gd_tidy_free(GdTidyRun *run);

/**
 * Holds the findings of a run to the baseline of the config. A line whose debt this run could not
 * see whole, because it skipped the file or the analyzer, is never called stale.
 */
void gd_tidy_check(const GdCtx *ctx, const GdTidyRun *run, GdVec *out);

#endif
