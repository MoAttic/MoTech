#ifndef MOTECH_VIEWPORT_COVER_H
#define MOTECH_VIEWPORT_COVER_H

#include "motech/viewport.h"

/**
 * @module The whole pixels of a view that is placed in fractions of a pixel, such as a split screen
 * laid out in units of its own and scaled to a target. The scissor, the 3D camera and the HUD of a
 * view take them all from here. Nothing here allocates or draws.
 */

/**
 * The pixels of one view.
 * @behavior Writes the pixels whose center lies in the view, which are those a fill of it draws.
 * An edge is read to 1/256 of a pixel, so float rounding never moves one that two views share.
 * @invariant Views that share an edge share no pixel and leave none between them, for any number of
 * views and any scale. A view that holds no pixel center takes the one pixel it starts in, which a
 * neighbor MAY hold too. The pixels are not cut to a target. Leaves out unchanged on a refusal:
 * MOTECH_ERR_NOT_FOUND for a view too small to touch a pixel, and MOTECH_ERR_INVALID for a place
 * that is not finite, a size that is not finite and positive, pixels beyond int32_t or a null out.
 */
[[nodiscard]] int motech_viewport_cover(MoTechViewportRect view, MoTechViewportPixels *out);

#endif
