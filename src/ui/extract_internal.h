#ifndef MOTECH_UI_EXTRACT_INTERNAL_H
#define MOTECH_UI_EXTRACT_INTERNAL_H

#include "motech/extract_screen.h"

/*
 * Private seam between the screen in extract_screen.c and its packs in extract_packs.c. No other
 * file includes this header.
 */

/** Tells whether a screen was set up. */
bool motech_extract_live(const MoTechExtractScreen *screen);

/** Tells whether a text is there, not empty and printable ASCII. */
bool motech_extract_printable(const char *text);

/** Ends an active last row as done. A failed row stays failed. */
void motech_extract_finish_row(MoTechExtractScreen *screen);

#endif
