#include "motech/extract_screen.h"

#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <string.h>

#include "extract_internal.h"
#include "motech/text.h"
#include "motech/wordmark.h"

/* The design surface. All places below are pixels on it, and one scale moves them to a surface. */
constexpr float DESIGN_W = 1280.0f;
constexpr float DESIGN_H = 720.0f;

constexpr float ROW_LAST_BASELINE = 300.0f; /* of the lowest slot, above the bar */
constexpr float ROW_PITCH = 58.0f;
constexpr float ROW_BAND = 174.0f; /* from the first to the last baseline of a full list */
constexpr float ROW_SIZE = 40.0f;
constexpr float ROW_SIZE_PER_PITCH = 0.75f;

constexpr float CENTER_X = 640.0f;
constexpr float PROMPT_BASELINE = 372.0f; /* puts the capitals in the middle */
constexpr float PROMPT_SIZE = 48.0f;

/* The bar and the line under it, measured from the bottom and the sides of the surface. */
constexpr float BAR_MARGIN_X = 40.0f;
constexpr float BAR_TOP_FROM_BOTTOM = 84.0f;
constexpr float BAR_H = 14.0f;
constexpr float STATUS_FROM_BOTTOM = 38.0f; /* to the baseline */
constexpr float STATUS_SIZE = 18.0f;

/* The letters of the wordmark and how far they stand from the top right corner. */
constexpr float MARK_INK_W = 200.0f;
constexpr float MARK_MARGIN_RIGHT = 40.0f;
constexpr float MARK_MARGIN_TOP = 40.0f;

/* The label beside the wordmark: its right end, which no font moves, and its baseline from the top.
 */
constexpr float LABEL_GAP = 10.0f; /* to the letters of the wordmark */
constexpr float LABEL_FROM_RIGHT = MARK_MARGIN_RIGHT + MARK_INK_W + LABEL_GAP;
constexpr float LABEL_BASELINE = 81.0f;
constexpr float LABEL_SIZE = 15.0f;

/* From a text to its check mark, in parts of the font size. With the check mark it is as wide as
 * three dots of the built in font, so a row stays in place when it finishes. */
constexpr float CHECK_GAP = 0.223f;
constexpr float CHECK_WIDTH = (float)MOTECH_FONT_CHECK_ADVANCE / (float)MOTECH_FONT_UNITS_PER_EM;

constexpr double BYTES_PER_MB = 1000000.0;
/* Split steps of the pause may sum to a little under it. */
constexpr double PAUSE_SLACK = 1e-9;

static const MoTechExtractColor k_black = {0.0f, 0.0f, 0.0f, 1.0f};
static const MoTechExtractColor k_white = {1.0f, 1.0f, 1.0f, 1.0f};
static const MoTechExtractColor k_done = {150.0f / 255.0f, 150.0f / 255.0f, 150.0f / 255.0f, 1.0f};
static const MoTechExtractColor k_status = {215.0f / 255.0f, 215.0f / 255.0f, 215.0f / 255.0f,
                                            1.0f};
static const MoTechExtractColor k_track = {58.0f / 255.0f, 58.0f / 255.0f, 58.0f / 255.0f, 1.0f};
static const MoTechExtractColor k_wordmark_m = {0.33f, 0.33f, 0.33f, 1.0f};
static const MoTechExtractColor k_wordmark_rest = {1.0f, 1.0f, 1.0f, 0.55f};

static const char k_extracting[] = "Extracting ";
static const char k_prompt[] = "Press any button";
static const char k_prompt_continue[] = "Press any button to continue";
static const char k_prompt_exit[] = "Press any button to exit";
static const char k_dots[] = "...";
static const char k_label[] = "POWERED BY";

static const char *const k_verbs[MOTECH_EXTRACT_ACTIVITY_COUNT] = {
    [MOTECH_EXTRACT_READING] = "Reading",         [MOTECH_EXTRACT_UNPACKING] = "Unpacking",
    [MOTECH_EXTRACT_WRITING] = "Writing",         [MOTECH_EXTRACT_CHECKING] = "Checking",
    [MOTECH_EXTRACT_INDEXING] = "Building index",
};

/** Where the design surface lies on a real one, and the size of the real one. */
typedef struct Place {
    float scale;
    float left, top;
    float width, height;
} Place;

/** Tells whether a screen was set up. */
bool motech_extract_live(const MoTechExtractScreen *screen) {
    return screen != nullptr && screen->phase != MOTECH_EXTRACT_UNSET;
}

/** Tells whether a text is there, not empty and printable ASCII. */
bool motech_extract_printable(const char *text) {
    if (text == nullptr || text[0] == '\0') {
        return false;
    }
    for (const char *c = text; *c != '\0'; c++) {
        if (*c < ' ' || *c > '~') {
            return false;
        }
    }
    return true;
}

/** Tells whether a value is in 0 to 1, which no NaN is. */
static bool unit_range(float value) {
    return value >= 0.0f && value <= 1.0f;
}

/** Tells whether a count is whole: a total above 0 that done does not pass, and no rate. */
static bool counted(const MoTechExtractProgress *p) {
    return p->total > 0 && p->done <= p->total && p->rate == 0.0;
}

/** Tells whether a report has a rate and no count. */
static bool rated(const MoTechExtractProgress *p) {
    bool uncounted = p->total == 0 && p->done == 0;
    bool measured = p->rate >= 0.0 && p->rate <= DBL_MAX;
    return uncounted && measured;
}

/** Tells whether a report holds the fields of its activity and no other. */
static bool progress_ok(const MoTechExtractProgress *p) {
    int activity = (int)p->activity;
    if (activity < 0 || activity >= (int)MOTECH_EXTRACT_ACTIVITY_COUNT) {
        return false;
    }
    if (!unit_range(p->fraction)) {
        return false;
    }
    if (p->activity == MOTECH_EXTRACT_INDEXING) {
        return p->file == nullptr && counted(p);
    }
    bool numbers = p->activity == MOTECH_EXTRACT_WRITING ? rated(p) : counted(p);
    return motech_extract_printable(p->file) && numbers;
}

/** Writes the line of a checked report. */
static void write_status(char *out, const MoTechExtractProgress *p) {
    const char *verb = k_verbs[p->activity];
    if (p->activity == MOTECH_EXTRACT_INDEXING) {
        motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "%s  (%" PRIu32 " / %" PRIu32 ")", verb,
                            p->done, p->total);
    } else if (p->activity == MOTECH_EXTRACT_WRITING) {
        motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "%s %s  %.1f MB/s", verb, p->file,
                            p->rate);
    } else {
        motech_text_message(out, MOTECH_EXTRACT_TEXT_CAP, "%s %s  (%" PRIu32 " / %" PRIu32 ")",
                            verb, p->file, p->done, p->total);
    }
}

int motech_extract_screen_init(MoTechExtractScreen *screen, size_t rom_slots,
                               MoTechExtractSounds sounds) {
    if (screen == nullptr || rom_slots == 0 || rom_slots > MOTECH_EXTRACT_MAX_ROMS) {
        return MOTECH_ERR_INVALID;
    }
    if (sounds.whoosh == nullptr) {
        return MOTECH_ERR_CONTRACT;
    }
    *screen = (MoTechExtractScreen){
        .phase = MOTECH_EXTRACT_FONTS,
        .theme = {.font = MOTECH_EXTRACT_BUILTIN_FONT},
        .sounds = sounds,
        .rom_slots = rom_slots,
    };
    return MOTECH_OK;
}

int motech_extract_screen_progress(MoTechExtractScreen *screen,
                                   const MoTechExtractProgress *progress) {
    if (!motech_extract_live(screen) || progress == nullptr || !progress_ok(progress)) {
        return MOTECH_ERR_INVALID;
    }
    if (screen->phase != MOTECH_EXTRACT_FONTS && screen->phase != MOTECH_EXTRACT_ROMS) {
        return MOTECH_ERR_INVALID;
    }
    write_status(screen->status, progress);
    screen->settled = false;
    screen->fraction = progress->fraction;
    return MOTECH_OK;
}

int motech_extract_screen_fonts_ready(MoTechExtractScreen *screen,
                                      const MoTechExtractTheme *theme) {
    if (!motech_extract_live(screen) || screen->phase != MOTECH_EXTRACT_FONTS || theme == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    screen->next = *theme;
    screen->phase = MOTECH_EXTRACT_PAUSE;
    return MOTECH_OK;
}

/** Tells whether the last row is there and still at work. */
static bool row_active(const MoTechExtractScreen *screen) {
    return screen->rom_count > 0 &&
           screen->rows[screen->rom_count - 1] == MOTECH_EXTRACT_ROW_ACTIVE;
}

/** Ends an active last row as done. A failed row stays failed. */
void motech_extract_finish_row(MoTechExtractScreen *screen) {
    if (row_active(screen)) {
        screen->rows[screen->rom_count - 1] = MOTECH_EXTRACT_ROW_OK;
    }
}

int motech_extract_screen_add_rom(MoTechExtractScreen *screen, const char *name) {
    if (!motech_extract_live(screen) || screen->phase >= MOTECH_EXTRACT_COMPLETE ||
        !motech_extract_printable(name)) {
        return MOTECH_ERR_INVALID;
    }
    if (screen->rom_count >= screen->rom_slots) {
        return MOTECH_ERR_FULL;
    }
    motech_extract_finish_row(screen);
    motech_text_message(screen->roms[screen->rom_count], MOTECH_EXTRACT_TEXT_CAP, "%s%s",
                        k_extracting, name);
    screen->rom_count++;
    return MOTECH_OK;
}

int motech_extract_screen_fail_rom(MoTechExtractScreen *screen, const char *reason) {
    if (!motech_extract_live(screen) || screen->phase >= MOTECH_EXTRACT_COMPLETE ||
        !row_active(screen)) {
        return MOTECH_ERR_INVALID;
    }
    if (reason != nullptr && !motech_extract_printable(reason)) {
        return MOTECH_ERR_INVALID;
    }
    size_t last = screen->rom_count - 1;
    const char *name = screen->roms[last] + sizeof k_extracting - 1;
    char row[MOTECH_EXTRACT_TEXT_CAP];
    if (reason == nullptr) {
        motech_text_message(row, sizeof row, "Failed %s", name);
    } else {
        motech_text_message(row, sizeof row, "Failed %s: %s", name, reason);
    }
    memcpy(screen->roms[last], row, sizeof row);
    screen->rows[last] = MOTECH_EXTRACT_ROW_FAILED;
    return MOTECH_OK;
}

int motech_extract_screen_complete(MoTechExtractScreen *screen,
                                   const MoTechExtractSummary *summary) {
    if (!motech_extract_live(screen) || screen->phase != MOTECH_EXTRACT_ROMS ||
        screen->rom_count == 0) {
        return MOTECH_ERR_INVALID;
    }
    if (summary == nullptr || screen->failures > 0) {
        return MOTECH_ERR_INVALID;
    }
    bool timed = summary->seconds >= 0.0 && summary->seconds <= DBL_MAX;
    if (!timed) {
        return MOTECH_ERR_INVALID;
    }
    motech_text_message(screen->status, MOTECH_EXTRACT_TEXT_CAP,
                        "Complete. %" PRIu32 " assets, %.1f MB, %.1f s", summary->assets,
                        (double)summary->bytes / BYTES_PER_MB, summary->seconds);
    motech_extract_finish_row(screen);
    screen->fraction = 1.0f;
    screen->phase = MOTECH_EXTRACT_COMPLETE;
    return MOTECH_OK;
}

MoTechExtractPress motech_extract_screen_press(MoTechExtractScreen *screen) {
    if (screen == nullptr || screen->phase != MOTECH_EXTRACT_COMPLETE) {
        return MOTECH_EXTRACT_PRESS_NONE;
    }
    screen->phase = MOTECH_EXTRACT_DISMISSED;
    if (screen->required[0] != '\0') {
        return MOTECH_EXTRACT_PRESS_EXIT;
    }
    screen->sounds.whoosh(screen->sounds.user);
    return MOTECH_EXTRACT_PRESS_CONTINUE;
}

int motech_extract_screen_advance(MoTechExtractScreen *screen, double dt) {
    if (!motech_extract_live(screen) || !(dt >= 0.0)) {
        return MOTECH_ERR_INVALID;
    }
    if (screen->phase == MOTECH_EXTRACT_PAUSE) {
        screen->paused += dt;
        if (screen->paused >= MOTECH_EXTRACT_PAUSE_SECONDS - PAUSE_SLACK) {
            screen->theme = screen->next;
            screen->phase = MOTECH_EXTRACT_ROMS;
        }
    }
    return MOTECH_OK;
}

/** Maps a design x to the surface. */
static float at_x(const Place *place, float x) {
    return place->left + x * place->scale;
}

/** Maps a design y to the surface. */
static float at_y(const Place *place, float y) {
    return place->top + y * place->scale;
}

/** Turns the letters of a line to capitals. */
static void capitalize(char *text) {
    for (char *c = text; *c != '\0'; c++) {
        if (*c >= 'a' && *c <= 'z') {
            *c = (char)(*c - 'a' + 'A');
        }
    }
}

/** A line: its place on the surface and its size in design pixels. */
typedef struct LineSpec {
    const char *text;
    const char *ending; /* after the text, or null */
    float x, baseline_y, size;
    MoTechExtractAlign align;
    bool checked;
    MoTechExtractColor color;
} LineSpec;

/** Places a line and appends it to the frame. */
static void add_line(MoTechExtractFrame *frame, const Place *place, const LineSpec *spec,
                     bool capitals) {
    MoTechExtractLine *line = &frame->lines[frame->line_count++];
    line->x = spec->x;
    line->baseline_y = spec->baseline_y;
    line->size = spec->size * place->scale;
    line->align = spec->align;
    line->checked = spec->checked;
    line->color = spec->color;
    const char *ending = spec->ending != nullptr ? spec->ending : "";
    motech_text_message(line->text, sizeof line->text, "%s%s", spec->text, ending);
    if (capitals) {
        capitalize(line->text);
    }
}

/** Returns the color of a row. */
static MoTechExtractColor row_color(MoTechExtractRow row) {
    if (row == MOTECH_EXTRACT_ROW_OK || row == MOTECH_EXTRACT_ROW_REPAIR) {
        return k_done;
    }
    return row == MOTECH_EXTRACT_ROW_DETAIL ? k_status : k_white;
}

/** Writes the rows of the list, each in the slot it keeps from the first picture to the last. */
static void add_rows(const MoTechExtractScreen *screen, const Place *place,
                     MoTechExtractFrame *frame) {
    size_t below = screen->rom_slots - 1;
    float pitch = below > 0 ? fminf(ROW_PITCH, ROW_BAND / (float)below) : ROW_PITCH;
    float size = fminf(ROW_SIZE, pitch * ROW_SIZE_PER_PITCH);
    for (size_t i = 0; i < screen->rom_count; i++) {
        const char *ending = screen->rows[i] == MOTECH_EXTRACT_ROW_ACTIVE ? k_dots : "";
        LineSpec spec = {
            .text = screen->roms[i],
            .ending = ending,
            .x = at_x(place, CENTER_X),
            .baseline_y = at_y(place, ROW_LAST_BASELINE - pitch * (float)(below - i)),
            .size = size,
            .checked = screen->rows[i] == MOTECH_EXTRACT_ROW_OK,
            .color = row_color(screen->rows[i]),
        };
        add_line(frame, place, &spec, screen->theme.capitals_only);
    }
}

/** Returns the prompt that tells what a press does. */
static const char *prompt_of(const MoTechExtractScreen *screen) {
    if (screen->required[0] != '\0') {
        return k_prompt_exit;
    }
    return screen->failures > 0 ? k_prompt_continue : k_prompt;
}

/** Writes the line under the bar and, on a finished screen, the prompt. */
static void add_footer(const MoTechExtractScreen *screen, const Place *place,
                       MoTechExtractFrame *frame) {
    bool finished = screen->phase >= MOTECH_EXTRACT_COMPLETE;
    bool capitals = screen->theme.capitals_only;
    if (screen->status[0] != '\0') {
        LineSpec status = {
            .text = screen->status,
            .x = at_x(place, CENTER_X),
            .baseline_y = place->height - STATUS_FROM_BOTTOM * place->scale,
            .size = STATUS_SIZE,
            .color = finished || screen->settled ? k_white : k_status,
        };
        add_line(frame, place, &status, capitals);
    }
    if (finished) {
        LineSpec prompt = {
            .text = prompt_of(screen),
            .x = at_x(place, CENTER_X),
            .baseline_y = at_y(place, PROMPT_BASELINE),
            .size = PROMPT_SIZE,
            .color = k_white,
        };
        add_line(frame, place, &prompt, capitals);
    }
}

/** Writes the bar. */
static void add_bar(const MoTechExtractScreen *screen, const Place *place,
                    MoTechExtractFrame *frame) {
    float margin = BAR_MARGIN_X * place->scale;
    frame->track = (MoTechRect){margin, place->height - BAR_TOP_FROM_BOTTOM * place->scale,
                                place->width - 2.0f * margin, BAR_H * place->scale};
    frame->fill = frame->track;
    frame->fill.w *= screen->fraction;
    frame->track_color = k_track;
    frame->fill_color = k_white;
}

/** Writes the label against the left side of the wordmark. */
static void add_label(const MoTechExtractScreen *screen, const Place *place,
                      MoTechExtractFrame *frame) {
    LineSpec label = {
        .text = k_label,
        .x = place->width - LABEL_FROM_RIGHT * place->scale,
        .baseline_y = LABEL_BASELINE * place->scale,
        .size = LABEL_SIZE,
        .align = MOTECH_EXTRACT_ALIGN_RIGHT,
        .color = k_done,
    };
    add_line(frame, place, &label, screen->theme.capitals_only);
}

/** Writes the two parts of the wordmark against the top right corner of the surface. */
static void add_wordmark(const Place *place, MoTechExtractFrame *frame) {
    float ink = (float)(MOTECH_WORDMARK_ATLAS_W - 2 * MOTECH_WORDMARK_SPREAD);
    float pixel = MARK_INK_W * place->scale / ink; /* surface units per atlas pixel */
    float pad = (float)MOTECH_WORDMARK_SPREAD * pixel;
    float right = place->width - MARK_MARGIN_RIGHT * place->scale + pad;
    float top = MARK_MARGIN_TOP * place->scale - pad;
    float left = right - (float)MOTECH_WORDMARK_ATLAS_W * pixel;
    float bottom = top + (float)MOTECH_WORDMARK_ATLAS_H * pixel;
    float split = (float)MOTECH_WORDMARK_SPLIT * pixel;
    float u = (float)MOTECH_WORDMARK_SPLIT / (float)MOTECH_WORDMARK_ATLAS_W;
    frame->wordmark[0] = (MoTechExtractQuad){
        .dst = {left, top, split, bottom - top},
        .u1 = u,
        .v1 = 1.0f,
        .color = k_wordmark_m,
    };
    frame->wordmark[1] = (MoTechExtractQuad){
        .dst = {left + split, top, right - left - split, bottom - top},
        .u0 = u,
        .u1 = 1.0f,
        .v1 = 1.0f,
        .color = k_wordmark_rest,
    };
}

/** Tells whether a surface side is finite and above 0. */
static bool side_ok(float side) {
    return isfinite(side) && side > 0.0f;
}

int motech_extract_screen_frame(const MoTechExtractScreen *screen, float width, float height,
                                MoTechExtractFrame *out) {
    bool sized = side_ok(width) && side_ok(height);
    if (!motech_extract_live(screen) || out == nullptr || !sized) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechExtractFrame){.background = k_black, .font = screen->theme.font};
    if (screen->phase == MOTECH_EXTRACT_DISMISSED) {
        return MOTECH_OK;
    }
    float scale = fminf(width / DESIGN_W, height / DESIGN_H);
    Place place = {
        .scale = scale,
        .left = (width - DESIGN_W * scale) / 2.0f,
        .top = (height - DESIGN_H * scale) / 2.0f,
        .width = width,
        .height = height,
    };
    add_rows(screen, &place, out);
    add_footer(screen, &place, out);
    add_bar(screen, &place, out);
    add_label(screen, &place, out);
    add_wordmark(&place, out);
    return MOTECH_OK;
}

int motech_extract_line_place(const MoTechExtractLine *line, float text_width,
                              MoTechExtractPlacement *out) {
    bool measured = isfinite(text_width) && text_width >= 0.0f;
    if (line == nullptr || out == nullptr || !measured) {
        return MOTECH_ERR_INVALID;
    }
    bool right = line->align == MOTECH_EXTRACT_ALIGN_RIGHT;
    if (!right && line->align != MOTECH_EXTRACT_ALIGN_CENTER) {
        return MOTECH_ERR_INVALID;
    }
    float gap = CHECK_GAP * line->size;
    float width = text_width;
    if (line->checked) {
        width += gap + CHECK_WIDTH * line->size;
    }
    float before = right ? width : width / 2.0f; /* the part of the line left of x */
    MoTechExtractPlacement placed = {.pen_x = line->x - before};
    if (!isfinite(placed.pen_x)) {
        return MOTECH_ERR_INVALID;
    }
    if (line->checked) {
        MoTechFontPen pen = {line->size, placed.pen_x + text_width + gap, line->baseline_y};
        int rc = motech_font_check(pen, &placed.check);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    *out = placed;
    return MOTECH_OK;
}
