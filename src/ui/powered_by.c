#include "powered_by.h"

#include "motech/text.h"
#include "motech/wordmark.h"

/**
 * @module The two top corners of a screen: the badge of MoTech at the right, the wordmark and a
 * small line that says `POWERED BY` at its left, and the release of the game at the left. Every
 * screen MUST take them from here, so they look the same on each.
 */

/* The letters of the wordmark and how far they stand from the corner. */
constexpr float MARK_INK_W = 200.0f;
constexpr float MARK_MARGIN = 40.0f;

/* The line beside the wordmark: its right end, which no font moves, and its baseline from the top.
 */
constexpr float LABEL_GAP = 10.0f; /* to the letters of the wordmark */
constexpr float LABEL_FROM_RIGHT = MARK_MARGIN + MARK_INK_W + LABEL_GAP;
constexpr float LABEL_BASELINE = 81.0f;
constexpr float LABEL_SIZE = 15.0f;

static const MoTechExtractColor k_label = {150.0f / 255.0f, 150.0f / 255.0f, 150.0f / 255.0f, 1.0f};
static const MoTechExtractColor k_wordmark_m = {0.33f, 0.33f, 0.33f, 1.0f};
static const MoTechExtractColor k_wordmark_rest = {1.0f, 1.0f, 1.0f, 0.55f};

/** Places the two parts of the wordmark. */
static void place_wordmark(float corner_x, float corner_y, float scale, MoTechExtractQuad out[2]) {
    float ink = (float)(MOTECH_WORDMARK_ATLAS_W - 2 * MOTECH_WORDMARK_SPREAD);
    float pixel = MARK_INK_W * scale / ink; /* surface units per atlas pixel */
    float pad = (float)MOTECH_WORDMARK_SPREAD * pixel;
    float right = corner_x - MARK_MARGIN * scale + pad;
    float top = corner_y + MARK_MARGIN * scale - pad;
    float left = right - (float)MOTECH_WORDMARK_ATLAS_W * pixel;
    float height = (float)MOTECH_WORDMARK_ATLAS_H * pixel;
    float split = (float)MOTECH_WORDMARK_SPLIT * pixel;
    float u = (float)MOTECH_WORDMARK_SPLIT / (float)MOTECH_WORDMARK_ATLAS_W;
    out[0] = (MoTechExtractQuad){
        .dst = {left, top, split, height},
        .u1 = u,
        .v1 = 1.0f,
        .color = k_wordmark_m,
    };
    out[1] = (MoTechExtractQuad){
        .dst = {left + split, top, right - left - split, height},
        .u0 = u,
        .u1 = 1.0f,
        .v1 = 1.0f,
        .color = k_wordmark_rest,
    };
}

void motech_powered_by_place(float right, float top, float scale, MoTechPoweredBy *out) {
    place_wordmark(right, top, scale, out->wordmark);
    out->label = (MoTechExtractLine){
        .x = right - LABEL_FROM_RIGHT * scale,
        .baseline_y = top + LABEL_BASELINE * scale,
        .size = LABEL_SIZE * scale,
        .align = MOTECH_EXTRACT_ALIGN_RIGHT,
        .color = k_label,
        .text = "POWERED BY",
    };
}

void motech_release_place(float left, float top, float scale, const char *release,
                          MoTechExtractLine *out) {
    *out = (MoTechExtractLine){
        .x = left,
        .baseline_y = top + LABEL_BASELINE * scale,
        .size = LABEL_SIZE * scale,
        .align = MOTECH_EXTRACT_ALIGN_LEFT,
        .color = k_label,
    };
    motech_text_message(out->text, sizeof out->text, "%s", release);
}
