#ifndef GD_HOST_H
#define GD_HOST_H

#include "gd_base.h"

/** Reads a whole file into new memory. Returns false and hands out no memory when it cannot. */
bool gd_host_read_file(const char *path, char **text, size_t *len);

/** Reads standard input to its end into new memory. Returns false and hands out none on error. */
bool gd_host_read_input(char **text, size_t *len);

/**
 * Loads every regular file below the root into the tree, skipping hidden build folders. Names each
 * path that it cannot read on standard error and then returns false.
 */
bool gd_host_load_tree(const char *root, const GdVec *skip, GdTree *tree);

/** Writes a file below the root, creating the folders it needs. */
bool gd_host_write_file(const char *root, const char *rel, const char *text, size_t len);

/** Removes a file below the root and then every folder that this left empty. */
bool gd_host_remove_file(const char *root, const char *rel);

#endif
