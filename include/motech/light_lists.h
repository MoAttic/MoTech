#ifndef MOTECH_LIGHT_LISTS_H
#define MOTECH_LIGHT_LISTS_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"

/**
 * @module The lists of numbers that the draws of a picture hand their shader, such as the lights
 * that reach a draw. They lie in rows of four floats behind the light rows, where the shader reads
 * them, so no uniform block holds a list and no list has a fixed length. Draws with equal lists
 * share one, such as one wall in many views. Nothing here locks.
 */

/**
 * The lists of one picture after another.
 * @behavior Holds rows of four floats and finds a list by its content in constant time.
 * @invariant Its memory grows to the largest picture and stays, so a later picture allocates
 * nothing.
 */
typedef struct MoTechLightLists MoTechLightLists;

/**
 * Makes empty lists.
 * @behavior Allocates the holder alone.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument and MOTECH_ERR_NOMEM. A refused call
 * leaves out unchanged.
 */
[[nodiscard]] int motech_light_lists_create(MoTechLightLists **out);
/**
 * Frees the lists. Null is fine.
 * @behavior Frees the rows with them.
 * @invariant Rows that motech_light_lists_rows gave are dead after it.
 */
void motech_light_lists_destroy(MoTechLightLists *lists);
/**
 * Starts the next picture.
 * @behavior Forgets every list and keeps the memory.
 * @invariant Takes the same time however many lists there were.
 */
void motech_light_lists_begin(MoTechLightLists *lists);
/**
 * Adds a list to the picture.
 * @behavior Writes the row the list starts in, counted from the first row of the lists. A list whose
 * count and bits are those of one before takes the place of that one. The rest of a last row is
 * zero. An empty list takes no row and starts in row 0.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument, MOTECH_ERR_NOMEM, and MOTECH_ERR_FULL
 * for more rows than a float can number one by one. A refused call changes no list and leaves row
 * unchanged. values MUST NOT lie in the rows of the lists.
 */
[[nodiscard]] int motech_light_lists_add(MoTechLightLists *lists, const float *values, size_t count,
                                         uint32_t *row);
/**
 * Gives the rows of the picture, four floats each.
 * @behavior Returns the first float and writes the count of rows.
 * @invariant Null with a count of 0 before the first list. The next add MAY move the rows.
 */
[[nodiscard]] const float *motech_light_lists_rows(const MoTechLightLists *lists, size_t *count);

#endif
