#ifndef GD_CLONES_H
#define GD_CLONES_H

#include "gd_base.h"
#include "gd_parse.h"

/** The tokens of every function body of a tree, held to find the blocks that were copied. */
typedef struct GdClones {
    GdVec tokens;
    GdVec bodies;
} GdClones;

/** Makes an empty set of function bodies. */
GdClones gd_clones_make(void);

/** Adds the tokens of every function body of a parsed file, whose path must outlive the set. */
void gd_clones_add(GdClones *clones, const GdParsed *parsed);

/**
 * Reports every block of whole statements that another place of the set repeats. Names that a copy
 * renames one for one and the values of literals make no difference. Called functions, members,
 * keywords and upper case constants do. Statements of one form count once, so a table written as
 * calls is no block. The debt of a finding is the tokens that no earlier finding covers.
 */
void gd_clones_report(const GdClones *clones, size_t least, GdVec *out);

/** Frees the tokens and the bodies of a set. */
void gd_clones_free(GdClones *clones);

#endif
