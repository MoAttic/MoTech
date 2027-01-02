#ifndef MOTECH_SHADER_SET_H
#define MOTECH_SHADER_SET_H

#include <stddef.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The programs that a renderer builds from one shader text. Each row of a set is a choice
 * of defines. A GPU that draws in tiles skips a pixel behind a nearer surface, but only when the
 * program in front has no discard in its text. So a row whose draws may drop pixels gives two
 * programs, and a draw that keeps all of its own runs the one without the discard. The set makes
 * the lines that stand before the text, and no game writes each pair by hand.
 */

/* The programs that a row takes in the numbering, whether it has one or both. */
constexpr size_t MOTECH_SHADER_ROW_PROGRAMS = 2;

/**
 * One choice of defines.
 * @behavior Holds whole lines, each with its line end. `drops_pixels` says that some of its draws
 * drop pixels, so the row has a second program that keeps them all.
 */
typedef struct MoTechShaderRow {
    const char *defines;
    bool drops_pixels;
} MoTechShaderRow;

/**
 * The rows of a shader.
 * @behavior Holds the version line, the line that takes the discard out of the text and the rows.
 * @invariant Both lines have their line end, and no text is null. A program has the number
 * MOTECH_SHADER_ROW_PROGRAMS times its row, and one more when it keeps every pixel of a row that
 * also drops some. The other number of a row with one program stands for none.
 */
typedef struct MoTechShaderSet {
    const char *version;
    const char *keeps_all;
    const MoTechShaderRow *rows MOTECH_COUNTED_BY(row_count);
    size_t row_count;
} MoTechShaderSet;

/**
 * The program of a draw.
 * @behavior Returns the number of the program that draws with a row, for a draw that keeps all of
 * its pixels or for one that may drop some.
 * @invariant `row` is under row_count.
 */
[[nodiscard]] size_t motech_shader_program(MOTECH_NONNULL(const MoTechShaderSet *) set, size_t row,
                                           bool keeps_all);
/**
 * Tells whether a number stands for a program.
 * @behavior Returns false for the second number of a row with one program and past the last row.
 */
[[nodiscard]] bool motech_shader_exists(MOTECH_NONNULL(const MoTechShaderSet *) set,
                                        size_t program);
/**
 * Counts the programs of a set.
 * @behavior Returns one for each row and one more for each that drops pixels.
 */
[[nodiscard]] size_t motech_shader_count(MOTECH_NONNULL(const MoTechShaderSet *) set);
/**
 * Writes the lines that stand before the text of a program.
 * @behavior Writes the version line, the defines of the row and, for the second program of a row,
 * the line that keeps every pixel.
 * @invariant Returns MOTECH_ERR_NOT_FOUND for a number without a program and MOTECH_ERR_FULL when
 * `cap` bytes do not hold the lines and their end. The output is then empty, if it has a byte.
 */
[[nodiscard]] int motech_shader_head(MOTECH_NONNULL(const MoTechShaderSet *) set, size_t program,
                                     char *out, size_t cap);

#endif
