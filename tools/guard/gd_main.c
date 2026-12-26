#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gd_checks.h"
#include "gd_clean.h"
#include "gd_docs.h"
#include "gd_host.h"
#include "gd_paths.h"
#include "gd_tidy.h"

/** Exit codes of the guard binary. */
enum { GD_EXIT_OK = 0, GD_EXIT_FINDINGS = 1, GD_EXIT_USAGE = 2 };

/** The things the binary can do with a config. */
typedef enum GdMode {
    GD_RUN_CHECK,
    GD_RUN_BASELINE,
    GD_RUN_GENERATE,
    GD_RUN_TIDY,
    GD_RUN_TIDY_BASELINE
} GdMode;

/** The flag of every mode but the plain check. */
static const struct {
    const char *flag;
    GdMode mode;
} GD_FLAGS[] = {{"--baseline", GD_RUN_BASELINE},
                {"--generate-docs", GD_RUN_GENERATE},
                {"--tidy", GD_RUN_TIDY},
                {"--tidy-baseline", GD_RUN_TIDY_BASELINE}};

/** Prints every finding to standard error, one per line, after the word of its level. */
static void gd_print_findings(const GdVec *found, const char *level) {
    for (size_t i = 0; i < found->count; i++) {
        const GdFinding *item = gd_vec_at(found, i);
        if (item->line > 0) {
            (void)fprintf(stderr, "%s:%d: %s: %s%s\n", item->path, item->line, item->rule, level,
                          item->message);
        } else {
            (void)fprintf(stderr, "%s: %s: %s%s\n", item->path, item->rule, level, item->message);
        }
    }
}

/** Prints the findings and how many there are, and returns the exit code of a failed run. */
static int gd_fail(const GdVec *found) {
    gd_print_findings(found, "");
    (void)fprintf(stderr, "guard: %zu finding(s) failed\n", found->count);
    return GD_EXIT_FINDINGS;
}

/** Runs the checks and prints the result line. */
static int gd_mode_check(const GdCtx *ctx) {
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdVec warnings = gd_vec_make(sizeof(GdFinding));
    GdStats stats = {.files_linted = 0, .functions_judged = 0, .modules = 0, .headers = 0};
    GdReport report = {.failed = &found, .warnings = &warnings};
    gd_check_all(ctx, &report, &stats);
    if (warnings.count > 0) {
        gd_print_findings(&warnings, "warning: ");
        (void)fprintf(stderr, "guard: %zu warning(s), which do not fail the run\n", warnings.count);
    }
    gd_vec_free(&warnings);
    int code = found.count > 0 ? gd_fail(&found) : GD_EXIT_OK;
    if (found.count == 0) {
        (void)printf(
            "guard: 0 findings (%zu files linted, %zu functions judged clean, %zu modules, "
            "%zu public headers)\n",
            stats.files_linted, stats.functions_judged, stats.modules, stats.headers);
    }
    gd_vec_free(&found);
    return code;
}

/** Prints baseline text and frees it. */
static int gd_print_baseline(GdBuf *text) {
    bool written = text->len == 0 || fputs(text->data, stdout) != EOF;
    written = fflush(stdout) == 0 && written;
    gd_buf_free(text);
    if (!written) {
        (void)fputs("guard: cannot write the baseline\n", stderr);
        return GD_EXIT_FINDINGS;
    }
    return GD_EXIT_OK;
}

/** Prints the baseline that would allow the current debt of the guard rules. */
static int gd_mode_baseline(const GdCtx *ctx) {
    GdBuf text = {.data = nullptr, .len = 0, .cap = 0};
    gd_baseline_text(ctx, &text);
    return gd_print_baseline(&text);
}

/** Holds a clang-tidy run to the baseline, or prints the baseline that would allow it. */
static int gd_judge_tidy(const GdCtx *ctx, const GdTidyRun *run, bool print) {
    if (print && !run->full) {
        (void)fputs("guard: only a full clang-tidy run makes a baseline\n", stderr);
        return GD_EXIT_USAGE;
    }
    if (print) {
        GdBuf text = {.data = nullptr, .len = 0, .cap = 0};
        gd_baseline_render(&run->found, &text);
        return gd_print_baseline(&text);
    }
    GdVec out = gd_vec_make(sizeof(GdFinding));
    gd_tidy_check(ctx, run, &out);
    int code = out.count > 0 ? gd_fail(&out) : GD_EXIT_OK;
    if (out.count == 0) {
        (void)printf("guard: clang-tidy is clean over %zu files\n", run->files.count);
    }
    gd_vec_free(&out);
    return code;
}

/** Reads a clang-tidy report from standard input and judges it. */
static int gd_mode_tidy(const GdCtx *ctx, bool print) {
    char *text = nullptr;
    size_t len = 0;
    if (!gd_host_read_input(&text, &len)) {
        (void)fputs("guard: cannot read the clang-tidy report\n", stderr);
        return GD_EXIT_USAGE;
    }
    GdVec problems = gd_vec_make(sizeof(GdFinding));
    GdTidyRun run;
    int code = gd_tidy_parse(text, len, &run, &problems) ? gd_judge_tidy(ctx, &run, print)
                                                         : gd_fail(&problems);
    gd_tidy_free(&run);
    gd_vec_free(&problems);
    free(text);
    return code;
}

/** Rewrites the generated documentation on disk. */
static int gd_mode_generate(const GdCtx *ctx, const char *root) {
    int written = gd_generate_docs(ctx, root);
    if (written < 0) {
        return GD_EXIT_FINDINGS;
    }
    (void)printf("guard: wrote %d generated pages\n", written);
    return GD_EXIT_OK;
}

/** Runs the chosen mode over a loaded tree. */
static int gd_dispatch(GdMode mode, const GdCtx *ctx, const char *root) {
    if (mode == GD_RUN_BASELINE) {
        return gd_mode_baseline(ctx);
    }
    if (mode == GD_RUN_GENERATE) {
        return gd_mode_generate(ctx, root);
    }
    if (mode == GD_RUN_TIDY || mode == GD_RUN_TIDY_BASELINE) {
        return gd_mode_tidy(ctx, mode == GD_RUN_TIDY_BASELINE);
    }
    return gd_mode_check(ctx);
}

/** Loads the config file and the tree it names, then runs the mode. */
static int gd_run(GdMode mode, const char *config_path) {
    char *text = nullptr;
    size_t len = 0;
    if (!gd_host_read_file(config_path, &text, &len)) {
        (void)fprintf(stderr, "guard: cannot read the config %s\n", config_path);
        return GD_EXIT_USAGE;
    }
    if (strlen(text) != len) { /* the parser would stop there and skip every later key */
        (void)fprintf(stderr, "guard: the config %s holds a NUL byte\n", config_path);
        free(text);
        return GD_EXIT_USAGE;
    }
    GdVec found = gd_vec_make(sizeof(GdFinding));
    GdConfig cfg;
    int code = GD_EXIT_USAGE;
    if (gd_config_parse(&cfg, config_path, text, &found)) {
        char folder[GD_PATH_CAP];
        char root[GD_PATH_CAP];
        gd_dirname(config_path, folder, sizeof folder);
        gd_join(folder, gd_cfg_one(&cfg, GD_KEY_ROOT), root, sizeof root);
        GdTree tree = gd_tree_make();
        if (gd_host_load_tree(root, gd_cfg_list(&cfg, GD_KEY_SKIP_DIRS), &tree)) {
            GdCtx ctx = {.tree = &tree, .cfg = &cfg};
            code = gd_dispatch(mode, &ctx, root);
        } else {
            (void)fprintf(stderr, "guard: cannot load the config root %s\n", root);
        }
        gd_tree_free(&tree);
    } else {
        gd_print_findings(&found, "");
    }
    gd_config_free(&cfg);
    gd_vec_free(&found);
    free(text);
    return code;
}

/** Reads the command line into a mode and a config path, or returns false on a usage error. */
static bool gd_parse_args(int argc, char **argv, GdMode *mode, const char **config) {
    *mode = GD_RUN_CHECK;
    bool flagged = false;
    for (size_t i = 0; argc > 1 && i < sizeof GD_FLAGS / sizeof GD_FLAGS[0]; i++) {
        if (strcmp(argv[1], GD_FLAGS[i].flag) == 0) {
            *mode = GD_FLAGS[i].mode;
            flagged = true;
        }
    }
    int last = flagged ? 2 : 1;
    if (argc != last + 1) {
        return false;
    }
    *config = argv[last];
    return true;
}

/** Starts the guard with one config file argument and an optional mode flag. */
int main(int argc, char **argv) {
    GdMode mode;
    const char *config = nullptr;
    if (!gd_parse_args(argc, argv, &mode, &config)) {
        (void)fputs("usage: motech_guard [--baseline | --generate-docs | --tidy | "
                    "--tidy-baseline] <config file>\n",
                    stderr);
        return GD_EXIT_USAGE;
    }
    return gd_run(mode, config);
}
