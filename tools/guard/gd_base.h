#ifndef GD_BASE_H
#define GD_BASE_H

#include <stdarg.h>
#include <stddef.h>

/** Fixed capacities for names, paths and one finding message. */
enum { GD_NAME_CAP = 96, GD_PATH_CAP = 512, GD_RULE_CAP = 96, GD_MSG_CAP = 768 };

/** A growable byte buffer that always keeps a terminating NUL once it holds data. */
typedef struct GdBuf {
    char *data;
    size_t len;
    size_t cap;
} GdBuf;

/** A growable array of fixed size elements, zero initialised on push. */
typedef struct GdVec {
    void *data;
    size_t count;
    size_t cap;
    size_t elem;
} GdVec;

/** A borrowed run of text that is not NUL terminated. */
typedef struct GdSpan {
    const char *ptr;
    size_t len;
} GdSpan;

/** One guardrail finding: a stable rule id, a place, a message and its share of a baseline. */
typedef struct GdFinding {
    char rule[GD_RULE_CAP];
    char path[GD_PATH_CAP];
    int line;
    int debt;
    char message[GD_MSG_CAP];
} GdFinding;

/** The place a finding points at, passed by value to keep calls short. */
typedef struct GdSite {
    const char *rule;
    const char *path;
    int line;
} GdSite;

/** One loaded file: a repository relative path with forward slashes and its bytes. */
typedef struct GdFile {
    char path[GD_PATH_CAP];
    char *text;
    size_t len;
} GdFile;

/** An in memory file tree, so every check runs without touching the disk. */
typedef struct GdTree {
    GdVec files;
} GdTree;

/** Allocates memory or stops the process, so no caller handles a null result. */
void *gd_xalloc(size_t size);

/** Resizes memory or stops the process. */
void *gd_xrealloc(void *old, size_t size);

/** Copies a NUL terminated string into new memory. */
char *gd_xstrdup(const char *text);

/** Copies at most cap minus one bytes and always terminates the destination. */
void gd_copy(char *dst, size_t cap, const char *src);

/** Makes an empty vector of the given element size. */
GdVec gd_vec_make(size_t elem);

/** Appends one zeroed element and returns a pointer to it. */
void *gd_vec_push(GdVec *vec);

/** Returns a pointer to element index of the vector. */
void *gd_vec_at(const GdVec *vec, size_t index);

/** Frees the storage of a vector and resets it. */
void gd_vec_free(GdVec *vec);

/** Makes an empty list of owned strings. */
GdVec gd_list_make(void);

/** Appends a copy of the text to a string list. */
void gd_list_add(GdVec *list, const char *text);

/** Returns string number index of a string list. */
const char *gd_list_get(const GdVec *list, size_t index);

/** Tells whether a string list holds exactly this text. */
bool gd_list_has(const GdVec *list, const char *text);

/** Frees every string of a list and the list itself. */
void gd_list_free(GdVec *list);

/** Appends bytes to a buffer. */
void gd_buf_add(GdBuf *buf, const char *text, size_t len);

/** Appends a NUL terminated string to a buffer. */
void gd_buf_puts(GdBuf *buf, const char *text);

/** Appends printf style text to a buffer. */
[[gnu::format(printf, 2, 3)]] void gd_buf_addf(GdBuf *buf, const char *fmt, ...);

/** Frees a buffer and resets it. */
void gd_buf_free(GdBuf *buf);

/** Records one finding with a printf style message and a debt of 1. */
[[gnu::format(printf, 3, 4)]] void gd_report(GdVec *out, GdSite site, const char *fmt, ...);

/** Sets the debt of the finding that was recorded last. */
void gd_weigh(GdVec *out, int debt);

/** Makes an empty file tree. */
GdTree gd_tree_make(void);

/** Adds a copy of one file to the tree. */
void gd_tree_add(GdTree *tree, const char *path, const char *text, size_t len);

/** Returns the file with this exact path, or null. */
const GdFile *gd_tree_find(const GdTree *tree, const char *path);

/** Returns file number index of the tree. */
const GdFile *gd_tree_at(const GdTree *tree, size_t index);

/** Orders the tree by path so every run sees the same sequence. */
void gd_tree_sort(GdTree *tree);

/** Frees every file of the tree. */
void gd_tree_free(GdTree *tree);

#endif
