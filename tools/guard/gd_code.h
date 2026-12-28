#ifndef GD_CODE_H
#define GD_CODE_H

#include "gd_base.h"
#include "gd_text.h"

/** Returns a copy of C source with comments and the inside of literals blanked. */
char *gd_strip_code(const char *text, size_t len);

/** Moves past white space and the backslashes that continue a macro line. */
size_t gd_code_skip_blank(GdSpan code, size_t at);

/** Moves past the token when it is next in the code. */
bool gd_code_take(GdSpan code, size_t *at, const char *token);

/** Moves back over the token when it ends just before the position. */
bool gd_code_take_back(GdSpan code, size_t *at, const char *token);

/** Reads the identifier that is next in the code, which may be empty. */
GdSpan gd_code_take_word(GdSpan code, size_t *at);

/** Reads the identifier that ends before the position and moves to its start. */
GdSpan gd_code_word_before(GdSpan code, size_t *at);

/**
 * Returns the position after the null mark that starts at the position, such as
 * MOTECH_NULLABLE(const char *), or the position when none does. The mark wraps the type before a
 * name, so its parentheses open no parameter list.
 */
size_t gd_null_mark_end(GdSpan code, size_t at);

/** Returns a copy of a CMake text with every comment blanked and line numbers kept. */
char *gd_strip_cmake_comments(const char *text, size_t len);

/** Finds the next run of word bytes at or after pos and moves pos past it. */
bool gd_next_identifier(GdSpan code, size_t *pos, GdSpan *word);

/** Finds the next CMake argument word at or after pos and moves pos past it. */
bool gd_next_cmake_word(GdSpan code, size_t *pos, GdSpan *word);

#endif
