#ifndef GD_PARSE_H
#define GD_PARSE_H

#include "gd_base.h"
#include "gd_text.h"

/** Hard limits of the clean code rules, the Quake 3 bar and slightly stricter. */
enum {
    GD_MAX_FUNCTION_LINES = 60,
    GD_MAX_FUNCTION_STATEMENTS = 40,
    GD_MAX_COMPLEXITY = 15,
    GD_MAX_COGNITIVE = 15,
    GD_MAX_NESTING = 4,
    GD_MAX_PARAMETERS = 5,
    GD_MIN_REPEAT_LENGTH = 4,
    GD_MAX_LITERAL_REPEATS = 2,
    GD_KIND_CAP = 8
};

/** Metrics measured over one function body. */
typedef struct GdMetrics {
    int complexity;
    int cognitive;
    int nesting;
    int statements;
} GdMetrics;

/** One function definition found at file scope with its measured metrics. */
typedef struct GdFunc {
    char name[GD_NAME_CAP];
    int line;
    int end_line;
    int params;
    GdMetrics metrics;
    bool documented;
    bool is_static;
    size_t head_off;
    size_t body_off;
    size_t doc_begin;
    size_t doc_end;
} GdFunc;

/** One struct, union, enum or class definition found at file scope. */
typedef struct GdAggregate {
    char name[GD_NAME_CAP];
    char kind[GD_KIND_CAP];
    int line;
    bool documented;
    size_t doc_begin;
    size_t doc_end;
} GdAggregate;

/** One source file parsed once, with the views every clean rule reads. */
typedef struct GdParsed {
    const char *path;
    const char *raw;
    size_t len;
    char *strs;
    char *code;
    GdLines lines;
    GdVec funcs;
    GdVec aggs;
} GdParsed;

/** Measures the cyclomatic and cognitive complexity, nesting and statements of a body. */
GdMetrics gd_measure_body(const char *body, size_t len);

/** Parses a source file into function and aggregate definitions. */
void gd_parse(GdParsed *out, const char *path, const char *raw, size_t len);

/** Frees everything a parse allocated. */
void gd_parsed_free(GdParsed *parsed);

/** Returns the name before the first open paren of a function header. */
void gd_function_name(GdSpan header, char *name, size_t cap);

/** Counts the top level parameters of a function header, where void and empty are zero. */
int gd_count_params(GdSpan header);

#endif
