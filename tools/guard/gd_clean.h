#ifndef GD_CLEAN_H
#define GD_CLEAN_H

#include "gd_base.h"
#include "gd_clones.h"
#include "gd_config.h"
#include "gd_parse.h"

/** One parsed file plus the context every clean rule may read. */
typedef struct GdCleanFile {
    const GdParsed *parsed;
    const GdVec *declared;
    const GdVec *features;        /* the features of one game that the config lists */
    const GdVec *genre_words;     /* the words of one genre that the config lists */
    const GdVec *port_prefixes;   /* the prefixes of ports and original code */
    const GdVec *engine_prefixes; /* the prefixes that belong to the engine */
    GdClones *clones;             /* the function bodies of the run, compared once all are in */
    GdSpan code;                  /* the code with its macros, set by the rule that reads it */
    int max_complexity;
    bool engine; /* the config holds the engine, and a port otherwise */
    bool env_allowed;
    bool clean;
    bool cmake;
    bool schema;          /* a JSON schema, of which the member names alone are read */
    bool optional_module; /* the config gives the file to a module of genre_modules */
    bool utf8_owner;      /* the file is part of the UTF-8 passthrough contract */
} GdCleanFile;

/** A judge reads one parsed file and appends its violations. */
typedef void (*GdJudgeFn)(const GdCleanFile *file, GdVec *out);

/**
 * The files a rule judges. A clean rule reads the clean folders without tests. A wide rule also
 * reads the suppression folders, tests included. A build rule is wide and also reads every CMake
 * file of the tree. An all rule also reads the shaders and the C++ files of a C profile there. A
 * schema rule is an all rule that also reads every JSON schema of the tree.
 */
typedef enum GdReach {
    GD_REACH_CLEAN,
    GD_REACH_WIDE,
    GD_REACH_BUILD,
    GD_REACH_ALL,
    GD_REACH_SCHEMA
} GdReach;

/** One registered clean rule: a stable id, its judge, and the files it reads. */
typedef struct GdRule {
    const char *id;
    GdJudgeFn judge;
    GdReach reach;
} GdRule;

/** Start of the baseline rules that hold findings of clang-tidy. */
#define GD_TIDY_FAMILY "tidy."

/** The two owners of debt that share one baseline file: the guard and clang-tidy. */
typedef enum GdDebt { GD_DEBT_GUARD, GD_DEBT_TIDY } GdDebt;

/** One shrink only baseline line: a rule, a file and the debt that is allowed. */
typedef struct GdBaseEntry {
    char rule[GD_RULE_CAP];
    char path[GD_PATH_CAP];
    int count;
} GdBaseEntry;

/** Makes an empty rule registry. */
GdVec gd_registry_make(void);

/** Adds a rule and returns false when the id is already registered. */
bool gd_registry_add(GdVec *registry, GdRule rule);

/** Makes the registry holding every built in clean rule. */
GdVec gd_registry_default(void);

/** Judges one place of a word in the code of a file. */
typedef void (*GdWordFn)(const GdParsed *parsed, GdSpan code, size_t word, GdVec *out);

/** Hands every place of a whole word to the judge, with comments and literals blanked. */
void gd_judge_each_word(const GdParsed *parsed, const char *word, GdWordFn judge, GdVec *out);

/** Judges function size and statements. */
void gd_judge_function_size(const GdCleanFile *file, GdVec *out);

/** Judges cyclomatic complexity. The debt of a function is the amount over the limit. */
void gd_judge_complexity(const GdCleanFile *file, GdVec *out);

/** Judges how deep the blocks of a function nest. */
void gd_judge_nesting(const GdCleanFile *file, GdVec *out);

/** Hands the functions of a file to the search for copied blocks, which spans every file. */
void gd_judge_duplicate(const GdCleanFile *file, GdVec *out);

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

/** Judges statements that hold more than one ternary, stacked and nested ones included. */
void gd_judge_ternary(const GdCleanFile *file, GdVec *out);

/** Judges boolean expressions of more than 2 operators or of both kinds. */
void gd_judge_boolean_chain(const GdCleanFile *file, GdVec *out);

/** Judges memory that is used before its pointer was tested for null. */
void gd_judge_unchecked_allocation(const GdCleanFile *file, GdVec *out);

/** Judges files and identifiers that are named after a feature of one game. */
void gd_judge_game_feature(const GdCleanFile *file, GdVec *out);

/** Judges string handling that leaves the UTF-8 passthrough contract. */
void gd_judge_utf8_passthrough(const GdCleanFile *file, GdVec *out);

/** Judges a contract file that names a screen or a save of a game. */
void gd_judge_utf8_knowledge(const GdCleanFile *file, GdVec *out);

/** Judges words of one genre outside the optional modules. */
void gd_judge_genre_word(const GdCleanFile *file, GdVec *out);

/** Judges identifiers of the engine that carry a prefix of a port or an original address. */
void gd_judge_port_identifier(const GdCleanFile *file, GdVec *out);

/** Judges macros, types and functions of a port that only rename a part of the engine. */
void gd_judge_engine_alias(const GdCleanFile *file, GdVec *out);

/** Judges functions, types and macros of a port that are defined under an engine prefix. */
void gd_judge_engine_definition(const GdCleanFile *file, GdVec *out);

/** Judges functions of a port that open the options menu from a host key or button. */
void gd_judge_canonical_options(const GdCleanFile *file, GdVec *out);

/** Collects the names of functions whose prototype in a header carries a docblock. */
void gd_collect_declared(const GdTree *tree, const GdConfig *cfg, GdVec *names);

/** Runs every rule over every judged file and returns the number of functions judged. */
size_t gd_run_clean(const GdTree *tree, const GdConfig *cfg, const GdVec *registry, GdVec *out);

/** Reads the baseline file of the config into entries, reporting a malformed line. */
bool gd_baseline_load(const GdTree *tree, const GdConfig *cfg, GdVec *entries, GdVec *out);

/** Drops every baseline entry that belongs to the other owner. */
void gd_baseline_keep(GdVec *entries, GdDebt owner);

/** Reports the findings of every rule and file whose debt exceeds the baseline. */
void gd_baseline_excess(const GdVec *found, const GdVec *allowed, GdVec *out);

/** Reports every baseline entry that allows more than was found. */
void gd_baseline_stale(const GdVec *found, const GdVec *allowed, const char *where, GdVec *out);

/** Renders the baseline text that would allow exactly the given findings. */
void gd_baseline_render(const GdVec *found, GdBuf *out);

#endif
