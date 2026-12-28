#ifndef GD_TEXT_H
#define GD_TEXT_H

#include "gd_base.h"

/** One comment found in C source: its byte range and whether it is a docblock. */
typedef struct GdComment {
    size_t begin;
    size_t end;
    bool block;
    bool doc;
} GdComment;

/** Line start offsets of one text, so an offset maps to a line number in log time. */
typedef struct GdLines {
    size_t *starts;
    size_t count;
} GdLines;

/** True for a letter, a digit or an underscore. */
bool gd_is_word(char ch);

/** True for a space, tab, newline or carriage return. */
bool gd_is_space(char ch);

/** True for a space or a tab, which keeps a reader on its line. */
bool gd_is_blank(char ch);

/** True for a decimal digit. */
bool gd_is_digit(char ch);

/** True when the string begins with the prefix. */
bool gd_starts_with(const char *text, const char *prefix);

/** True when the string ends with the suffix. */
bool gd_ends_with(const char *text, const char *suffix);

/** Makes a span over a whole NUL terminated string. */
GdSpan gd_span_of(const char *text);

/** Drops leading and trailing white space from a span. */
GdSpan gd_span_trim(GdSpan span);

/** True when the span holds exactly this text. */
bool gd_span_is(GdSpan span, const char *text);

/** True when the span starts with this text. */
bool gd_span_starts(GdSpan span, const char *text);

/** Finds a whole word in a span and returns its offset, or the span length when absent. */
size_t gd_find_word(GdSpan span, const char *word);

/**
 * Finds a name that is a part of its own, in any spelling: BigName, big_name and BIG_NAME hold
 * bigname, and so does BigName2 or a plural. Returns its offset, or the span length when absent.
 * The name has lower case letters and digits alone.
 */
size_t gd_find_part(GdSpan span, const char *name);

/** Finds a piece of text anywhere in a span and returns its offset, or the span length. */
size_t gd_find_text(GdSpan span, const char *needle);

/**
 * Finds the next place of a piece of text at or after pos, writes it to at and moves pos one past
 * its start. Returns false when none is left.
 */
bool gd_next_text(GdSpan span, size_t *pos, const char *needle, size_t *at);

/** Finds the next place of a whole word the way gd_next_text finds a piece of text. */
bool gd_next_whole_word(GdSpan span, size_t *pos, const char *word, size_t *at);

/** Finds a call of the named function, a word then optional blanks then an open paren. */
size_t gd_find_call(GdSpan span, const char *name);

/** Reads the next line of a text into line, without its newline, and moves pos past it. */
bool gd_next_line(const char *text, size_t len, size_t *pos, GdSpan *line);

/** Counts the lines of a text the way an editor does. */
int gd_count_lines(const char *text, size_t len);

/** Builds the line index of a text. */
GdLines gd_lines_build(const char *text, size_t len);

/** Returns the one based line number of a byte offset. */
int gd_lines_of(const GdLines *lines, size_t offset);

/** Frees a line index. */
void gd_lines_free(GdLines *lines);

/** Splits a preprocessor line into its directive word and the trimmed text after it. */
bool gd_directive(GdSpan line, GdSpan *word, GdSpan *rest);

/** Finds the next comment at or after pos, skipping string and character literals. */
bool gd_next_comment(const char *text, size_t len, size_t *pos, GdComment *out);

/** Returns a copy of the text where every comment is blanked and line numbers are kept. */
char *gd_strip_comments(const char *text, size_t len);

/** Blanks the inside of string and character literals in place, keeping the length. */
void gd_blank_literals(char *code, size_t len);

/** Blanks preprocessor directives and their continuation lines in place. */
void gd_blank_preprocessor(char *code, size_t len);

/**
 * Returns the position after the C++ template parameter list whose keyword starts at pos, or pos
 * when none does. The text must have its comments and literals blanked.
 */
size_t gd_template_end(const char *code, size_t len, size_t pos);

/** Finds the end of a quoted literal that opens at index open and reports if it closed. */
size_t gd_quote_end(const char *text, size_t len, size_t open, bool *closed);

/** Finds the next string literal at or after pos, quotes included, skipping character literals. */
bool gd_next_string(const char *text, size_t len, size_t *pos, GdSpan *literal);

/**
 * Removes the digit separators of a code text in place and returns its new length. Line breaks
 * stay, so line numbers are kept.
 */
size_t gd_drop_separators(char *code, size_t len);

/**
 * Finds the next number token that starts on a token boundary and moves pos past it. A digit
 * separator stays inside its token.
 */
bool gd_next_number(GdSpan code, size_t *pos, GdSpan *token);

/** Returns a lower case copy of the text. */
char *gd_lower(const char *text, size_t len);

/** Reads a number made only of digits that fits an int, or returns minus one. */
int gd_parse_count(const char *text);

/** Splits a text on white space and appends each word to the list. */
void gd_split_words(const char *text, GdVec *words);

#endif
