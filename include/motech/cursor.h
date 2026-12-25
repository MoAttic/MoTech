#ifndef MOTECH_CURSOR_H
#define MOTECH_CURSOR_H

#include <stddef.h>
#include <stdint.h>

#include "motech/pack.h"
#include "motech/render.h"
#include "motech/status.h"

/**
 * @module The custom mouse cursor: two pack images, a hotspot, the draw choice and the quad. A
 * decoder MUST supply both of its callbacks.
 */

/** The pack path of the normal cursor image. */
#define MOTECH_CURSOR_PATH_NORMAL "textures/ui/cursor.png"
/** The pack path of the cursor image shown over a hoverable target. */
#define MOTECH_CURSOR_PATH_HOVER "textures/ui/cursor_hover.png"
/** The largest integer scale that motech_cursor_scale returns. */
#define MOTECH_CURSOR_MAX_SCALE 65536

/**
 * What to draw for the pointer.
 * @behavior Names the cursor choice: nothing, the normal image or the hover image.
 * @invariant MOTECH_CURSOR_HIDDEN is 0.
 */
typedef enum MoTechCursorKind {
    MOTECH_CURSOR_HIDDEN = 0,
    MOTECH_CURSOR_NORMAL,
    MOTECH_CURSOR_HOVER
} MoTechCursorKind;

/**
 * The caller decoder. MoTech holds no PNG decoder, so the host supplies one.
 * @behavior Turns the bytes of one pack file into a MoTechImage through `decode`, and frees the
 * pixels of an image that `decode` made through `release`.
 * @invariant Both callbacks are required. `decode` returns MOTECH_OK or a negative status and
 * `release` is called exactly once for every image that `decode` produced.
 */
typedef struct MoTechCursorDecoder {
    void *user;
    int (*decode)(void *user, const void *data, size_t size, MoTechImage *out);
    void (*release)(void *user, MoTechImage *image);
} MoTechCursorDecoder;

/**
 * The hotspot of the cursor image.
 * @behavior Holds the pointer tip as fractions of the image width and height.
 * @invariant Both fractions are in 0 to 1, where 0, 0 is the top left corner.
 */
typedef struct MoTechCursorHotspot {
    float x, y;
} MoTechCursorHotspot;

/**
 * Where and how big to draw the cursor.
 * @behavior Holds the pointer position in surface units and the integer scale of the image.
 * @invariant The position is finite and the scale is from 1 to MOTECH_CURSOR_MAX_SCALE.
 */
typedef struct MoTechCursorPlace {
    float x, y;
    int scale;
} MoTechCursorPlace;

/**
 * The loaded cursor pair.
 * @behavior Holds the normal and the hover image, the hotspot as fractions of the image size and
 * the pack generation the images came from. It also holds the decoder that owns their pixels.
 * @invariant A zero initialized set is empty. A loaded set holds two valid images and hotspot
 * fractions in 0 to 1.
 */
typedef struct MoTechCursorSet {
    MoTechImage normal;
    MoTechImage hover;
    float hotspot_x; /* fraction of the image width, 0 to 1 */
    float hotspot_y; /* fraction of the image height, 0 to 1 */
    uint64_t generation;
    MoTechCursorDecoder decoder;
    bool loaded;
} MoTechCursorSet;

/**
 * Loads both cursor images.
 * @behavior Reads MOTECH_CURSOR_PATH_NORMAL and MOTECH_CURSOR_PATH_HOVER through the pack, decodes
 * each through the decoder and stores them with the hotspot and the generation. A missing file
 * gives MOTECH_ERR_NOT_FOUND, a missing callback MOTECH_ERR_CONTRACT and an empty file or an
 * empty or oversize image MOTECH_ERR_FORMAT. A null set or a hotspot outside 0 to 1 gives
 * MOTECH_ERR_INVALID. A failed read or decode passes its negative status through, and any other
 * failing result reads as MOTECH_ERR_IO for a read and MOTECH_ERR_FORMAT for a decode.
 * @invariant A refused call leaves the set unchanged. A success replaces and frees the old images.
 */
int motech_cursor_load(MoTechCursorSet *set, const MoTechPackApi *pack,
                       const MoTechCursorDecoder *decoder, uint64_t generation,
                       MoTechCursorHotspot hotspot);
/**
 * Reloads the cursor when the pack changed.
 * @behavior Does nothing when the set is loaded from the same generation and sets `reloaded` to
 * false. Otherwise it loads again with the stored hotspot and sets `reloaded` to true. An empty
 * or null set or a null `reloaded` gives MOTECH_ERR_INVALID.
 * @invariant A refused reload keeps the old images and the old generation.
 */
int motech_cursor_reload_if(MoTechCursorSet *set, const MoTechPackApi *pack,
                            const MoTechCursorDecoder *decoder, uint64_t generation,
                            bool *reloaded);
/**
 * Frees the cursor images.
 * @behavior Releases both images through the stored decoder and empties the set.
 * @invariant Calling it on an empty or null set does nothing.
 */
void motech_cursor_unload(MoTechCursorSet *set);

/**
 * The integer scale of the cursor for a surface.
 * @behavior Returns the larger of 1 and the nearest integer of target_height divided by
 * reference_height, with halves rounded up.
 * @invariant Returns 0 for a height that is not finite and positive, and for a scale above
 * MOTECH_CURSOR_MAX_SCALE, so a valid scale is always at least 1.
 */
int motech_cursor_scale(float target_height, float reference_height);
/**
 * Chooses what to draw.
 * @behavior Returns MOTECH_CURSOR_HIDDEN when the pointer is absent, the custom cursor is off or
 * the pointer is captured. Otherwise it returns MOTECH_CURSOR_HOVER over a hoverable target and
 * MOTECH_CURSOR_NORMAL elsewhere.
 * @invariant The result depends on the four flags only.
 */
MoTechCursorKind motech_cursor_decide(bool pointer_present, bool hovering, bool custom_enabled,
                                      bool captured);
/**
 * Fills the quad of the cursor.
 * @behavior Writes a white textured quad of the chosen image at `scale` times its size, moved so
 * the hotspot sits on the pointer position.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument, an empty set, a hidden or unknown
 * kind, a scale outside 1 to MOTECH_CURSOR_MAX_SCALE or a position that is not finite, and leaves
 * the quad unchanged. The quad borrows the set image.
 */
int motech_cursor_quad(const MoTechCursorSet *set, MoTechCursorKind kind,
                       const MoTechCursorPlace *place, MoTechQuad *out);

#endif
