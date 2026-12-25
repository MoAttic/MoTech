#ifndef GD_PATHS_H
#define GD_PATHS_H

#include "gd_base.h"

/** True when the path lies inside this directory. */
bool gd_path_in_dir(const char *path, const char *dir);

/** True when the path lies inside any directory of the list. */
bool gd_path_under(const char *path, const GdVec *dirs);

/** True for test files and fixtures, which are measured but never judged. */
bool gd_is_fixture(const char *path);

/** True for a source or header file of the active profile. */
bool gd_is_source_ext(const char *path, bool cpp);

/** True for a C or C++ header file. */
bool gd_is_header(const char *path);

/** True for a CMakeLists.txt or a .cmake file. */
bool gd_is_cmake(const char *path);

/** True when the path is hidden, a build folder or a skipped folder, so no lint reads it. */
bool gd_is_skipped(const char *path, const GdVec *skip);

/** Returns the part of the path after the last slash. */
const char *gd_basename(const char *path);

/** Copies the file name without its last extension. */
void gd_stem(const char *path, char *out, size_t cap);

/** Copies the folder part of the path, empty when there is none. */
void gd_dirname(const char *path, char *out, size_t cap);

/** Joins two path parts with one slash, or copies the second when the first is empty. */
void gd_join(const char *left, const char *right, char *out, size_t cap);

/** Removes dot and dot dot parts from a slash separated path. */
void gd_normpath(const char *path, char *out, size_t cap);

/** Writes the path of target as seen from the folder from_dir. */
void gd_relpath(const char *from_dir, const char *target, char *out, size_t cap);

#endif
