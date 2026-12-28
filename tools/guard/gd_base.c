#include "gd_base.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** Smallest capacity a vector or buffer grows to on its first push. */
enum { GD_GROW_MIN = 16 };

/** Stops the process because memory ran out, since no check can go on without it. */
[[noreturn]] static void gd_oom(void) {
    (void)fputs("motech_guard: out of memory\n", stderr);
    abort();
}

void *gd_xalloc(size_t size) {
    void *mem = malloc(size > 0 ? size : 1);
    if (mem == nullptr) {
        gd_oom();
    }
    return mem;
}

void *gd_xrealloc(void *old, size_t size) {
    void *mem = realloc(old, size > 0 ? size : 1);
    if (mem == nullptr) {
        gd_oom();
    }
    return mem;
}

char *gd_xstrdup(const char *text) {
    size_t len = strlen(text);
    char *copy = gd_xalloc(len + 1);
    memcpy(copy, text, len + 1);
    return copy;
}

void gd_copy(char *dst, size_t cap, const char *src) {
    if (cap == 0) {
        return;
    }
    size_t len = strlen(src);
    if (len >= cap) {
        len = cap - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

GdVec gd_vec_make(size_t elem) {
    GdVec vec = {.data = nullptr, .count = 0, .cap = 0, .elem = elem};
    return vec;
}

void *gd_vec_push(GdVec *vec) {
    if (vec->count == vec->cap) {
        size_t cap = vec->cap > 0 ? vec->cap * 2 : GD_GROW_MIN;
        vec->data = gd_xrealloc(vec->data, cap * vec->elem);
        vec->cap = cap;
    }
    void *slot = gd_vec_at(vec, vec->count);
    memset(slot, 0, vec->elem);
    vec->count++;
    return slot;
}

void *gd_vec_at(const GdVec *vec, size_t index) {
    return (char *)vec->data + index * vec->elem;
}

void gd_vec_free(GdVec *vec) {
    free(vec->data);
    vec->data = nullptr;
    vec->count = 0;
    vec->cap = 0;
}

GdVec gd_list_make(void) {
    return gd_vec_make(sizeof(char *));
}

void gd_list_add(GdVec *list, const char *text) {
    char **slot = (char **)gd_vec_push(list);
    *slot = gd_xstrdup(text);
}

const char *gd_list_get(const GdVec *list, size_t index) {
    const char *const *slot = (const char *const *)gd_vec_at(list, index);
    return *slot;
}

bool gd_list_has(const GdVec *list, const char *text) {
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(gd_list_get(list, i), text) == 0) {
            return true;
        }
    }
    return false;
}

void gd_list_free(GdVec *list) {
    for (size_t i = 0; i < list->count; i++) {
        char **slot = (char **)gd_vec_at(list, i);
        free(*slot);
    }
    gd_vec_free(list);
}

/** Grows a buffer so it can hold the extra bytes and a terminating NUL. */
static void gd_buf_reserve(GdBuf *buf, size_t extra) {
    size_t need = buf->len + extra + 1;
    if (need <= buf->cap) {
        return;
    }
    size_t cap = buf->cap > 0 ? buf->cap : GD_GROW_MIN;
    while (cap < need) {
        cap *= 2;
    }
    buf->data = gd_xrealloc(buf->data, cap);
    buf->cap = cap;
}

void gd_buf_add(GdBuf *buf, const char *text, size_t len) {
    gd_buf_reserve(buf, len);
    memcpy(buf->data + buf->len, text, len);
    buf->len += len;
    buf->data[buf->len] = '\0';
}

void gd_buf_puts(GdBuf *buf, const char *text) {
    gd_buf_add(buf, text, strlen(text));
}

void gd_buf_addf(GdBuf *buf, const char *fmt, ...) {
    va_list args;
    va_list again;
    va_start(args, fmt);
    va_copy(again, args);
    int need = vsnprintf(nullptr, 0, fmt, args);
    va_end(args);
    if (need > 0) {
        gd_buf_reserve(buf, (size_t)need);
        if (vsnprintf(buf->data + buf->len, (size_t)need + 1, fmt, again) != need) {
            abort();
        }
        buf->len += (size_t)need;
    }
    va_end(again);
}

void gd_buf_free(GdBuf *buf) {
    free(buf->data);
    buf->data = nullptr;
    buf->len = 0;
    buf->cap = 0;
}

void gd_weigh(GdVec *out, int debt) {
    GdFinding *last = gd_vec_at(out, out->count - 1);
    last->debt = debt;
}

void gd_report(GdVec *out, GdSite site, const char *fmt, ...) {
    GdFinding *found = gd_vec_push(out);
    gd_copy(found->rule, sizeof found->rule, site.rule);
    gd_copy(found->path, sizeof found->path, site.path);
    found->line = site.line;
    found->debt = 1;
    va_list args;
    va_start(args, fmt);
    int need = vsnprintf(found->message, sizeof found->message, fmt, args);
    va_end(args);
    if (need < 0) {
        gd_copy(found->message, sizeof found->message, "the message cannot be formatted");
    } else if ((size_t)need >= sizeof found->message) {
        static const char cut[] = "...";
        memcpy(found->message + sizeof found->message - sizeof cut, cut, sizeof cut);
    }
}

GdTree gd_tree_make(void) {
    GdTree tree = {.files = gd_vec_make(sizeof(GdFile))};
    return tree;
}

void gd_tree_add(GdTree *tree, const char *path, const char *text, size_t len) {
    GdFile *file = gd_vec_push(&tree->files);
    gd_copy(file->path, sizeof file->path, path);
    file->text = gd_xalloc(len + 1);
    memcpy(file->text, text, len);
    file->text[len] = '\0';
    file->len = len;
}

const GdFile *gd_tree_find(const GdTree *tree, const char *path) {
    for (size_t i = 0; i < tree->files.count; i++) {
        const GdFile *file = gd_tree_at(tree, i);
        if (strcmp(file->path, path) == 0) {
            return file;
        }
    }
    return nullptr;
}

const GdFile *gd_tree_at(const GdTree *tree, size_t index) {
    return gd_vec_at(&tree->files, index);
}

/** Orders two files by path for qsort. */
static int gd_file_order(const void *left, const void *right) {
    const GdFile *a = left;
    const GdFile *b = right;
    return strcmp(a->path, b->path);
}

void gd_tree_sort(GdTree *tree) {
    if (tree->files.count > 1) {
        qsort(tree->files.data, tree->files.count, sizeof(GdFile), gd_file_order);
    }
}

void gd_tree_free(GdTree *tree) {
    for (size_t i = 0; i < tree->files.count; i++) {
        GdFile *file = gd_vec_at(&tree->files, i);
        free(file->text);
    }
    gd_vec_free(&tree->files);
}
