#include "gd_paths.h"

#include <string.h>

#include "gd_text.h"

/** Most segments a path can hold, one for every other byte, so none is ever dropped. */
enum { GD_SEGMENT_CAP = GD_PATH_CAP / 2 };

/** Folder names whose files are test fixtures. */
static const char *const GD_FIXTURE_DIRS[] = {"tests", "test", "fixtures", "fixture"};

/** File extensions of C sources and headers. */
static const char *const GD_C_EXTS[] = {".c", ".h"};

/** File extensions that only the C++ profile adds. */
static const char *const GD_CPP_EXTS[] = {".cc", ".cpp", ".cxx", ".hpp", ".hh", ".inl"};

/** File extensions of headers that declare symbols. */
static const char *const GD_HEADER_EXTS[] = {".h", ".hh", ".hpp"};

/** Folder names that no lint reads. */
static const char *const GD_BUILD_PREFIXES[] = {"build", "cmake-build"};

bool gd_path_in_dir(const char *path, const char *dir) {
    size_t len = strlen(dir);
    return strncmp(path, dir, len) == 0 && path[len] == '/';
}

bool gd_path_under(const char *path, const GdVec *dirs) {
    for (size_t i = 0; i < dirs->count; i++) {
        if (gd_path_in_dir(path, gd_list_get(dirs, i))) {
            return true;
        }
    }
    return false;
}

/** Splits a path into segments and returns how many it found, up to the capacity. */
static size_t gd_segments(const char *path, GdSpan *segs, size_t cap) {
    size_t count = 0;
    size_t len = strlen(path);
    size_t i = 0;
    while (i < len && count < cap) {
        size_t start = i;
        while (i < len && path[i] != '/') {
            i++;
        }
        if (i > start) {
            segs[count++] = (GdSpan){.ptr = path + start, .len = i - start};
        }
        i++;
    }
    return count;
}

/** True when the segment equals one of the names. */
static bool gd_segment_in(GdSpan seg, const char *const *names, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (gd_span_is(seg, names[i])) {
            return true;
        }
    }
    return false;
}

bool gd_is_fixture(const char *path) {
    GdSpan segs[GD_SEGMENT_CAP];
    size_t count = gd_segments(path, segs, GD_SEGMENT_CAP);
    for (size_t i = 0; i + 1 < count; i++) {
        if (gd_segment_in(segs[i], GD_FIXTURE_DIRS,
                          sizeof GD_FIXTURE_DIRS / sizeof GD_FIXTURE_DIRS[0])) {
            return true;
        }
    }
    const char *name = gd_basename(path);
    char stem[GD_NAME_CAP];
    gd_stem(path, stem, sizeof stem);
    return gd_starts_with(name, "test_") || gd_ends_with(stem, "_test") ||
           gd_ends_with(stem, "_tests");
}

/** True when the path ends with any extension of the list. */
static bool gd_has_ext(const char *path, const char *const *exts, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (gd_ends_with(path, exts[i])) {
            return true;
        }
    }
    return false;
}

bool gd_is_source_ext(const char *path, bool cpp) {
    bool is_c = gd_has_ext(path, GD_C_EXTS, sizeof GD_C_EXTS / sizeof GD_C_EXTS[0]);
    bool is_cpp =
        !is_c && cpp && gd_has_ext(path, GD_CPP_EXTS, sizeof GD_CPP_EXTS / sizeof GD_CPP_EXTS[0]);
    return is_c || is_cpp;
}

bool gd_is_header(const char *path) {
    return gd_has_ext(path, GD_HEADER_EXTS, sizeof GD_HEADER_EXTS / sizeof GD_HEADER_EXTS[0]);
}

bool gd_is_cmake(const char *path) {
    return strcmp(gd_basename(path), "CMakeLists.txt") == 0 || gd_ends_with(path, ".cmake");
}

bool gd_is_skipped(const char *path, const GdVec *skip) {
    GdSpan segs[GD_SEGMENT_CAP];
    size_t count = gd_segments(path, segs, GD_SEGMENT_CAP);
    for (size_t i = 0; i + 1 < count; i++) {
        if (segs[i].ptr[0] == '.') {
            return true;
        }
        for (size_t p = 0; p < sizeof GD_BUILD_PREFIXES / sizeof GD_BUILD_PREFIXES[0]; p++) {
            if (gd_span_starts(segs[i], GD_BUILD_PREFIXES[p])) {
                return true;
            }
        }
        for (size_t s = 0; s < skip->count; s++) {
            if (gd_span_is(segs[i], gd_list_get(skip, s))) {
                return true;
            }
        }
    }
    return false;
}

const char *gd_basename(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash != nullptr ? slash + 1 : path;
}

void gd_stem(const char *path, char *out, size_t cap) {
    const char *name = gd_basename(path);
    const char *dot = strrchr(name, '.');
    size_t len = dot != nullptr && dot != name ? (size_t)(dot - name) : strlen(name);
    len = len < cap - 1 ? len : cap - 1;
    memcpy(out, name, len);
    out[len] = '\0';
}

void gd_dirname(const char *path, char *out, size_t cap) {
    const char *slash = strrchr(path, '/');
    size_t len = slash != nullptr ? (size_t)(slash - path) : 0;
    len = len < cap - 1 ? len : cap - 1;
    memcpy(out, path, len);
    out[len] = '\0';
}

void gd_join(const char *left, const char *right, char *out, size_t cap) {
    GdBuf buf = {.data = nullptr, .len = 0, .cap = 0};
    if (left[0] != '\0') {
        gd_buf_puts(&buf, left);
        gd_buf_puts(&buf, "/");
    }
    gd_buf_puts(&buf, right);
    gd_copy(out, cap, buf.data);
    gd_buf_free(&buf);
}

void gd_normpath(const char *path, char *out, size_t cap) {
    GdSpan segs[GD_SEGMENT_CAP];
    GdSpan kept[GD_SEGMENT_CAP];
    size_t count = gd_segments(path, segs, GD_SEGMENT_CAP);
    size_t top = 0;
    for (size_t i = 0; i < count; i++) {
        if (gd_span_is(segs[i], ".")) {
            continue;
        }
        if (gd_span_is(segs[i], "..") && top > 0 && !gd_span_is(kept[top - 1], "..")) {
            top--;
        } else {
            kept[top++] = segs[i];
        }
    }
    GdBuf buf = {.data = nullptr, .len = 0, .cap = 0};
    for (size_t i = 0; i < top; i++) {
        if (i > 0) {
            gd_buf_puts(&buf, "/");
        }
        gd_buf_add(&buf, kept[i].ptr, kept[i].len);
    }
    gd_copy(out, cap, buf.data != nullptr ? buf.data : "");
    gd_buf_free(&buf);
}

void gd_relpath(const char *from_dir, const char *target, char *out, size_t cap) {
    GdSpan from[GD_SEGMENT_CAP];
    GdSpan to[GD_SEGMENT_CAP];
    size_t nfrom = gd_segments(from_dir, from, GD_SEGMENT_CAP);
    size_t nto = gd_segments(target, to, GD_SEGMENT_CAP);
    size_t common = 0;
    while (common < nfrom && common + 1 < nto) {
        bool same = from[common].len == to[common].len &&
                    memcmp(from[common].ptr, to[common].ptr, from[common].len) == 0;
        if (!same) {
            break;
        }
        common++;
    }
    GdBuf buf = {.data = nullptr, .len = 0, .cap = 0};
    for (size_t i = common; i < nfrom; i++) {
        gd_buf_puts(&buf, "../");
    }
    for (size_t i = common; i < nto; i++) {
        gd_buf_add(&buf, to[i].ptr, to[i].len);
        gd_buf_puts(&buf, i + 1 < nto ? "/" : "");
    }
    gd_copy(out, cap, buf.data != nullptr ? buf.data : "");
    gd_buf_free(&buf);
}
