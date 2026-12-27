#ifndef GD_CLI_H
#define GD_CLI_H

#include <stdio.h>

/** Exit codes of the guard binary. */
enum { GD_EXIT_OK = 0, GD_EXIT_FINDINGS = 1, GD_EXIT_USAGE = 2 };

/** Where the guard writes. */
typedef struct GdStreams {
    FILE *out; /* results and baselines */
    FILE *err; /* findings and refusals */
} GdStreams;

/**
 * Runs the guard over the command line of the binary. It reads files through gd_host.h alone.
 * Returns the exit code.
 */
int gd_cli(int argc, char **argv, const GdStreams *io);

#endif
