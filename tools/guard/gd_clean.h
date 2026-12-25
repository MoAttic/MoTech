#ifndef GD_CLEAN_H
#define GD_CLEAN_H

#include "gd_base.h"
#include "gd_config.h"
#include "gd_parse.h"

/** One parsed file plus the context every clean rule may read. */
typedef struct GdCleanFile {
    const GdParsed *parsed;
    const GdVec *declared;
    bool env_allowed;
    bool clean;
    bool cmake;
} GdCleanFile;

/** A judge reads one parsed file and appends its violations. */
typedef void (*GdJudgeFn)(const GdCleanFile *file, GdVec *out);

/**
 * The files a rule judges. A clean rule reads the clean folders without tests. A wide rule also
 * reads the suppression folders, tests included. A build rule is wide and also reads every CMake
 * file of the tree.
 */
typedef enum GdReach { GD_REACH_CLEAN, GD_REACH_WIDE, GD_REACH_BUILD } GdReach;

/** One registered clean rule: a stable id, its judge and the files it reads. */
typedef struct GdRule {
    const char *id;
    GdJudgeFn judge;
    GdReach reach;
} GdRule;

/** One shrink only baseline line: a rule, a file and the debt that is allowed. */
typedef struct GdBaseEntry {
    char rule[GD_RULE_CAP];
    char path[GD_PATH_CAP];
    int count;
} GdBaseEntry;

/** Makes an empty rule registry. */
GdVec gd_registry_make(void);

/** Adds a rule and returns false when the id is already registered. */
bool gd_registry_add(GdVec *registry, const char *id, GdJudgeFn judge, GdReach reach);

/** Makes the registry holding every built in clean rule. */
GdVec gd_registry_default(void);

/** Judges function size and statements. */
void gd_judge_function_size(const GdCleanFile *file, GdVec *out);

/** Judges cyclomatic complexity and nesting. */
void gd_judge_complexity(const GdCleanFile *file, GdVec *out);

/** Judges cognitive complexity. */
void gd_judge_cognitive(const GdCleanFile *file, GdVec *out);

/** Judges the parameter count. */
void gd_judge_parameters(const GdCleanFile *file, GdVec *out);

/** Judges that every function and aggregate has a docblock. */
void gd_judge_undocumented(const GdCleanFile *file, GdVec *out);

/** Judges that a docblock states intent and matches the signature. */
void gd_judge_doc_signature(const GdCleanFile *file, GdVec *out);

/** Judges repeated string literals. */
void gd_judge_repeated_literal(const GdCleanFile *file, GdVec *out);

/** Judges bare numeric literals. */
void gd_judge_magic_number(const GdCleanFile *file, GdVec *out);

/** Judges reads of the process environment. */
void gd_judge_env(const GdCleanFile *file, GdVec *out);

/** Judges comments that hold disabled code. */
void gd_judge_commented_code(const GdCleanFile *file, GdVec *out);

/** Judges void casts that throw away an error or a cut reported by the C library. */
void gd_judge_void_discard(const GdCleanFile *file, GdVec *out);

/** Judges extern function prototypes inside C and C++ source files. */
void gd_judge_local_extern(const GdCleanFile *file, GdVec *out);

/** Judges bare long types, whose width differs between LP64 and LLP64. */
void gd_judge_bare_long(const GdCleanFile *file, GdVec *out);

/** Judges pointer casts of an address and the CMake switch that hides them. */
void gd_judge_pointer_punning(const GdCleanFile *file, GdVec *out);

/** Collects the names of functions whose prototype in a header carries a docblock. */
void gd_collect_declared(const GdTree *tree, const GdConfig *cfg, GdVec *names);

/** Runs every rule over every judged file and returns the number of functions judged. */
size_t gd_run_clean(const GdTree *tree, const GdConfig *cfg, const GdVec *registry, GdVec *out);

/** Reads the baseline file of the config into entries, reporting a malformed line. */
bool gd_baseline_load(const GdTree *tree, const GdConfig *cfg, GdVec *entries, GdVec *out);

/** Keeps the findings that exceed the baseline and reports stale baseline lines. */
void gd_baseline_apply(const GdVec *found, const GdVec *allowed, const char *where, GdVec *out);

/** Renders the baseline text that would allow exactly the given findings. */
void gd_baseline_render(const GdVec *found, GdBuf *out);

#endif
