#ifndef MOTECH_UI_POWERED_BY_H
#define MOTECH_UI_POWERED_BY_H

#include "motech/extract_screen.h"

/*
 * Private seam of the badge that every screen of MoTech shows in its top right corner. Only the
 * screens of this folder include this header.
 */

/** The badge in a corner: both parts of the wordmark and the line at its left. */
typedef struct MoTechPoweredBy {
    MoTechExtractQuad wordmark[MOTECH_EXTRACT_WORDMARK_PARTS];
    MoTechExtractLine label;
} MoTechPoweredBy;

/** Places the badge against the corner at right and top. A scale of 1 is its design size. */
void motech_powered_by_place(float right, float top, float scale, MoTechPoweredBy *out);

/* Design pixels from the left edge of a screen to its release, as the wordmark stands from the
 * right one. */
constexpr float MOTECH_RELEASE_MARGIN = 40.0f;

/** Places the release of a game from the x of its left end, on the baseline of `POWERED BY`. */
void motech_release_place(float left, float top, float scale, const char *release,
                          MoTechExtractLine *out);

#endif
