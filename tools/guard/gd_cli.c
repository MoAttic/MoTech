#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_clean.h"
#include "gd_cli.h"
#include "gd_docs.h"
#include "gd_host.h"
#include "gd_paths.h"
#include "gd_tidy.h"

/** The things the binary can do with a config. */
typedef enum GdMode {
    GD_RUN_CHECK,
    GD_RUN_BASELINE,
    GD_RUN_GENERATE,
    GD_RUN_TIDY,
    GD_RUN_TIDY_BASELINE,
    GD_RUN_REACH
} GdMode;

/** The flag of every mode but the plain check. */
static const struct {
    const char *flag;
    GdMode mode;
} GD_FLAGS[] = {{"--baseline", GD_RUN_BASELINE},
                {"--generate-docs", GD_RUN_GENERATE},
                {"--tidy", GD_RUN_TIDY},
                {"--tidy-baseline", GD_RUN_TIDY_BASELINE},
                {"--reach", GD_RUN_REACH}};

/** Prints every finding to the error stream, one per line. */
static void gd_print_findings(const GdVec *found, const GdStreams *io) {
    for (size_t i = 0; i < found->count; i++) {
        const GdFinding *item = gd_vec_at(found, i);
        if (item->line > 0) {
            (void)fprintf(io->err, "%s:%d: %s: %s\n", item->path, item->line, item->rule,
                          item->message);
        } else {
            (void)fprintf(io->err, "%s: %s: %s\n", item->path, item->rule, item->message);
        }
    }
}

/** Prints the findings and how many there are, and returns the exit code of a failed run. */
static int gd_fail(const GdVec *found, const GdStreams *io) {
    gd_print_findings(found, io);
    (void)fprintf(io->err, "guard: %zu finding(s) failed\n", found->count);
    return GD_EXIT_FINDINGS;
}

/** Runs the checks and prints the result line. */
static int gd_mode_check(const GdCtx *ctx, const GdStreams *io) {
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdStats stats = {.files_linted = 0, .functions_judged = 0, .modules = 0, .headers = 0};
    gd_check_all(ctx, &found, &stats);
    int code = found.count > 0 ? gd_fail(&found, io) : GD_EXIT_OK;
    if (found.count == 0) {
        (void)fprintf(io->out,
                      "guard: 0 findings (%zu files linted, %zu functions judged clean, "
                      "%zu modules, %zu public headers)\n",
                      stats.files_linted, stats.functions_judged, stats.modules, stats.headers);
    }
    gd_vec_free(&found);
    return code;
}

/** Prints baseline text and frees it. */
static int gd_print_baseline(GdBuf *text, const GdStreams *io) {
    bool written = text->len == 0 || fputs(text->data, io->out) != EOF;
    written = fflush(io->out) == 0 && written;
    gd_buf_free(text);
    if (!written) {
        (void)fputs("guard: cannot write the baseline\n", io->err);
        return GD_EXIT_FINDINGS;
    }
    return GD_EXIT_OK;
}

/** Prints the baseline that would allow the current debt of the guard rules. */
static int gd_mode_baseline(const GdCtx *ctx, const GdStreams *io) {
    GdBuf text = {.data = nullptr, .len = 0, .cap = 0};
    gd_baseline_text(ctx, &text);
    return gd_print_baseline(&text, io);
}

/** Holds a clang-tidy run to the baseline, or prints the baseline that would allow it. */
static int gd_judge_tidy(const GdCtx *ctx, const GdTidyRun *run, bool print, const GdStreams *io) {
    if (print && !run->full) {
        (void)fputs("guard: only a full clang-tidy run makes a baseline\n", io->err);
        return GD_EXIT_USAGE;
    }
    if (print) {
        GdBuf text = {.data = nullptr, .len = 0, .cap = 0};
        gd_baseline_render(&run->found, &text);
        return gd_print_baseline(&text, io);
    }
    GdVec out = gd_vec_make(sizeof(GdFinding));
    gd_tidy_check(ctx, run, &out);
    int code = out.count > 0 ? gd_fail(&out, io) : GD_EXIT_OK;
    if (out.count == 0) {
        (void)fprintf(io->out, "guard: clang-tidy is clean over %zu files\n", run->files.count);
    }
    gd_vec_free(&out);
    return code;
}

/** Reads a clang-tidy report from standard input and judges it. */
static int gd_mode_tidy(const GdCtx *ctx, bool print, const GdStreams *io) {
    char *text = nullptr;
    size_t len = 0;
    if (!gd_host_read_input(&text, &len)) {
        (void)fputs("guard: cannot read the clang-tidy report\n", io->err);
        return GD_EXIT_USAGE;
    }
    GdVec problems = gd_vec_make(sizeof(GdFinding));
    GdTidyRun run;
    int code = gd_tidy_parse(text, len, &run, &problems) ? gd_judge_tidy(ctx, &run, print, io)
                                                         : gd_fail(&problems, io);
    gd_tidy_free(&run);
    gd_vec_free(&problems);
    free(text);
    return code;
}

/** Rewrites the generated documentation on disk. */
static int gd_mode_generate(const GdCtx *ctx, const char *root, const GdStreams *io) {
    int written = gd_generate_docs(ctx, root);
    if (written < 0) {
        return GD_EXIT_FINDINGS;
    }
    (void)fprintf(io->out, "guard: wrote %d generated pages\n", written);
    return GD_EXIT_OK;
}

/** Judges the link graph that a configure wrote, which needs no source tree. */
static int gd_mode_reach(const GdConfig *cfg, const char *graph_path, const GdStreams *io) {
    char *graph = nullptr;
    size_t len = 0;
    if (!gd_host_read_file(graph_path, &graph, &len)) {
        (void)fprintf(io->err, "guard: cannot read the link graph %s\n", graph_path);
        return GD_EXIT_USAGE;
    }
    GdVec found = gd_vec_make(sizeof(GdFinding));
    gd_check_reach(cfg, graph_path, graph, &found);
    int code = found.count > 0 ? gd_fail(&found, io) : GD_EXIT_OK;
    if (found.count == 0) {
        (void)fputs("guard: every library is linked into a shipping target\n", io->out);
    }
    gd_vec_free(&found);
    free(graph);
    return code;
}

/** Runs the chosen mode over a loaded tree. */
static int gd_dispatch(GdMode mode, const GdCtx *ctx, const char *root, const GdStreams *io) {
    if (mode == GD_RUN_BASELINE) {
        return gd_mode_baseline(ctx, io);
    }
    if (mode == GD_RUN_GENERATE) {
        return gd_mode_generate(ctx, root, io);
    }
    if (mode == GD_RUN_TIDY || mode == GD_RUN_TIDY_BASELINE) {
        return gd_mode_tidy(ctx, mode == GD_RUN_TIDY_BASELINE, io);
    }
    return gd_mode_check(ctx, io);
}

/** Loads the tree that a parsed config names, then runs the mode over it. */
static int gd_run_tree(GdMode mode, const GdConfig *cfg, const char *config_path,
                       const GdStreams *io) {
    char folder[GD_PATH_CAP];
    char root[GD_PATH_CAP];
    gd_dirname(config_path, folder, sizeof folder);
    gd_join(folder, gd_cfg_one(cfg, GD_KEY_ROOT), root, sizeof root);
    GdTree tree = gd_tree_make();
    int code = GD_EXIT_USAGE;
    if (gd_host_load_tree(root, gd_cfg_list(cfg, GD_KEY_SKIP_DIRS), &tree)) {
        GdCtx ctx = {.tree = &tree, .cfg = cfg};
        code = gd_dispatch(mode, &ctx, root, io);
    } else {
        (void)fprintf(io->err, "guard: cannot load the config root %s\n", root);
    }
    gd_tree_free(&tree);
    return code;
}

/** Loads the config file, then runs the mode. The graph path is set for the reach mode alone. */
static int gd_run(GdMode mode, const char *config_path, const char *graph_path,
                  const GdStreams *io) {
    char *text = nullptr;
    size_t len = 0;
    if (!gd_host_read_file(config_path, &text, &len)) {
        (void)fprintf(io->err, "guard: cannot read the config %s\n", config_path);
        return GD_EXIT_USAGE;
    }
    if (strlen(text) != len) { /* the parser would stop there and skip every later key */
        (void)fprintf(io->err, "guard: the config %s holds a NUL byte\n", config_path);
        free(text);
        return GD_EXIT_USAGE;
    }
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    int code = GD_EXIT_USAGE;
    if (!gd_config_parse(&cfg, config_path, text, &found)) {
        gd_print_findings(&found, io);
    } else if (mode == GD_RUN_REACH) {
        code = gd_mode_reach(&cfg, graph_path, io);
    } else {
        code = gd_run_tree(mode, &cfg, config_path, io);
    }
    gd_config_free(&cfg);
    gd_vec_free(&found);
    free(text);
    return code;
}

/** Reads the command line into a mode and its paths, or returns false on a usage error. */
static bool gd_parse_args(int argc, char **argv, GdMode *mode, const char **config,
                          const char **graph) {
    *mode = GD_RUN_CHECK;
    bool flagged = false;
    for (size_t i = 0; argc > 1 && i < sizeof GD_FLAGS / sizeof GD_FLAGS[0]; i++) {
        if (strcmp(argv[1], GD_FLAGS[i].flag) == 0) {
            *mode = GD_FLAGS[i].mode;
            flagged = true;
        }
    }
    int first = flagged ? 2 : 1;
    int last = *mode == GD_RUN_REACH ? first + 1 : first;
    if (argc != last + 1) {
        return false;
    }
    *graph = *mode == GD_RUN_REACH ? argv[first] : nullptr;
    *config = argv[last];
    return true;
}

int gd_cli(int argc, char **argv, const GdStreams *io) {
    GdMode mode;
    const char *config = nullptr;
    const char *graph = nullptr;
    if (!gd_parse_args(argc, argv, &mode, &config, &graph)) {
        (void)fputs("usage: motech_guard [--baseline | --generate-docs | --tidy | "
                    "--tidy-baseline | --reach <link graph>] <config file>\n",
                    io->err);
        return GD_EXIT_USAGE;
    }
    return gd_run(mode, config, graph, io);
}
