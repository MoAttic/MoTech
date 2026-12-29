#include "motech/extract_screen.h"

#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <string.h>

#include "motech/text.h"
#include "motech/wordmark.h"

/* The design surface. All places below are pixels on it, and one scale moves them to a surface. */
constexpr float DESIGN_W = 1280.0f;
constexpr float DESIGN_H = 720.0f;

constexpr float ROW_X = 319.0f;
constexpr float ROW_FIRST_BASELINE = 190.0f;
constexpr float ROW_PITCH = 50.0f;
constexpr float ROW_BAND = 250.0f; /* from the first to the last baseline of a full list */
constexpr float ROW_SIZE = 28.0f;
constexpr float ROW_SIZE_PER_PITCH = 0.75f;

constexpr float MARK_X = 282.0f;
constexpr float MARK_ELBOW_X = 6.0f;
constexpr float MARK_END_X = 18.0f;
constexpr float MARK_LIFT = 9.0f; /* of the start above the baseline, at the row size */
constexpr float MARK_DROP = 6.0f;
constexpr float MARK_RISE = 12.0f;
constexpr float MARK_WIDTH = 3.0f;

constexpr float BAR_X = 320.0f;
constexpr float BAR_Y = 468.0f;
constexpr float BAR_W = 641.0f;
constexpr float BAR_H = 9.0f;
constexpr float STATUS_BASELINE = 513.0f;
constexpr float STATUS_SIZE = 24.0f;
constexpr float PROMPT_X = 640.0f;
constexpr float PROMPT_BASELINE = 589.0f;
constexpr float PROMPT_SIZE = 32.0f;

/* The letters of the wordmark and how far they stand from the bottom right corner. */
constexpr float MARK_INK_W = 231.0f;
constexpr float MARK_MARGIN_RIGHT = 64.0f;
constexpr float MARK_MARGIN_BOTTOM = 49.0f;

constexpr double BYTES_PER_MB = 1000000.0;
/* Split steps of the pause may sum to a little under it. */
constexpr double PAUSE_SLACK = 1e-9;

static const MoTechExtractColor k_black = {0.0f, 0.0f, 0.0f, 1.0f};
static const MoTechExtractColor k_white = {1.0f, 1.0f, 1.0f, 1.0f};
static const MoTechExtractColor k_active = {0.96f, 0.96f, 0.96f, 1.0f};
static const MoTechExtractColor k_done = {0.52f, 0.52f, 0.52f, 1.0f};
static const MoTechExtractColor k_status = {0.66f, 0.66f, 0.66f, 1.0f};
static const MoTechExtractColor k_track = {0.16f, 0.16f, 0.16f, 1.0f};
static const MoTechExtractColor k_wordmark_m = {0.33f, 0.33f, 0.33f, 1.0f};
static const MoTechExtractColor k_wordmark_rest = {1.0f, 1.0f, 1.0f, 0.55f};

static const char k_font_step[] = "Finding font assets...";
static const char k_prompt[] = "Press any button";

static const char *const k_verbs[MOTECH_EXTRACT_ACTIVITY_COUNT] = {
    [MOTECH_EXTRACT_READING] = "Reading",   [MOTECH_EXTRACT_UNPACKING] = "Unpacking",
    [MOTECH_EXTRACT_WRITING] = "Writing",   [MOTECH_EXTRACT_CHECKING] = "Checking",
    [MOTECH_EXTRACT_INDEXING] = "Building index",
};

/** Where the design surface lies on a real one and how far the whoosh has gone. */
typedef struct Place {
    float scale;
    float left, top;
    float slide; /* to the left, in surface units */
    float alpha;
} Place;

/** Tells whether a screen was set up. */
static bool live(const MoTechExtractScreen *screen) {
    return screen != nullptr && screen->phase != MOTECH_EXTRACT_UNSET;
}

/** Tells whether a text is there, not empty and printable ASCII. */
static bool printable(const char *text) {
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
    return printable(p->file) && numbers;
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

int motech_extract_screen_init(MoTechExtractScreen *screen, MoTechExtractSounds sounds) {
    if (screen == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (sounds.whoosh == nullptr) {
        return MOTECH_ERR_CONTRACT;
    }
    *screen = (MoTechExtractScreen){
        .phase = MOTECH_EXTRACT_FONTS,
        .theme = {.font = MOTECH_EXTRACT_BUILTIN_FONT, .accent = k_white},
        .sounds = sounds,
    };
    return MOTECH_OK;
}

int motech_extract_screen_progress(MoTechExtractScreen *screen,
                                   const MoTechExtractProgress *progress) {
    if (!live(screen) || progress == nullptr || !progress_ok(progress)) {
        return MOTECH_ERR_INVALID;
    }
    if (screen->phase != MOTECH_EXTRACT_FONTS && screen->phase != MOTECH_EXTRACT_ROMS) {
        return MOTECH_ERR_INVALID;
    }
    write_status(screen->status, progress);
    screen->fraction = progress->fraction;
    return MOTECH_OK;
}

/** Tells whether every channel of a color is in 0 to 1. */
static bool color_ok(const MoTechExtractColor *c) {
    bool hue = unit_range(c->r) && unit_range(c->g);
    bool rest = unit_range(c->b) && unit_range(c->a);
    return hue && rest;
}

int motech_extract_screen_fonts_ready(MoTechExtractScreen *screen,
                                      const MoTechExtractTheme *theme) {
    if (!live(screen) || screen->phase != MOTECH_EXTRACT_FONTS || theme == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (!color_ok(&theme->accent)) {
        return MOTECH_ERR_INVALID;
    }
    screen->next = *theme;
    screen->phase = MOTECH_EXTRACT_PAUSE;
    return MOTECH_OK;
}

int motech_extract_screen_add_rom(MoTechExtractScreen *screen, const char *name) {
    if (!live(screen) || screen->phase != MOTECH_EXTRACT_ROMS || !printable(name)) {
        return MOTECH_ERR_INVALID;
    }
    if (screen->rom_count >= MOTECH_EXTRACT_MAX_ROMS) {
        return MOTECH_ERR_FULL;
    }
    motech_text_message(screen->roms[screen->rom_count], MOTECH_EXTRACT_TEXT_CAP,
                        "Extracting %s...", name);
    screen->rom_count++;
    return MOTECH_OK;
}

int motech_extract_screen_complete(MoTechExtractScreen *screen,
                                   const MoTechExtractSummary *summary) {
    if (!live(screen) || screen->phase != MOTECH_EXTRACT_ROMS || screen->rom_count == 0) {
        return MOTECH_ERR_INVALID;
    }
    if (summary == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    bool timed = summary->seconds >= 0.0 && summary->seconds <= DBL_MAX;
    if (!timed) {
        return MOTECH_ERR_INVALID;
    }
    motech_text_message(screen->status, MOTECH_EXTRACT_TEXT_CAP,
                        "Complete. %" PRIu32 " assets, %.1f MB, %.1f s", summary->assets,
                        (double)summary->bytes / BYTES_PER_MB, summary->seconds);
    screen->fraction = 1.0f;
    screen->phase = MOTECH_EXTRACT_COMPLETE;
    return MOTECH_OK;
}

bool motech_extract_screen_press(MoTechExtractScreen *screen) {
    if (screen == nullptr || screen->phase != MOTECH_EXTRACT_COMPLETE) {
        return false;
    }
    screen->phase = MOTECH_EXTRACT_DISMISSING;
    motech_ui_transition_start(&screen->dismiss, 0.0f, 1.0f, (float)MOTECH_EXTRACT_DISMISS_SECONDS);
    screen->sounds.whoosh(screen->sounds.user);
    return true;
}

int motech_extract_screen_advance(MoTechExtractScreen *screen, double dt) {
    if (!live(screen) || !(dt >= 0.0)) {
        return MOTECH_ERR_INVALID;
    }
    if (screen->phase == MOTECH_EXTRACT_PAUSE) {
        screen->paused += dt;
        if (screen->paused >= MOTECH_EXTRACT_PAUSE_SECONDS - PAUSE_SLACK) {
            screen->theme = screen->next;
            screen->phase = MOTECH_EXTRACT_ROMS;
        }
    } else if (screen->phase == MOTECH_EXTRACT_DISMISSING) {
        motech_ui_transition_advance(&screen->dismiss, dt);
        if (motech_ui_transition_done(&screen->dismiss)) {
            screen->phase = MOTECH_EXTRACT_DISMISSED;
        }
    }
    return MOTECH_OK;
}

/** Maps a design x to the surface. */
static float at_x(const Place *place, float x) {
    return place->left + x * place->scale - place->slide;
}

/** Maps a design y to the surface. */
static float at_y(const Place *place, float y) {
    return place->top + y * place->scale;
}

/** Fades a color by the whoosh. */
static MoTechExtractColor faded(MoTechExtractColor color, const Place *place) {
    color.a *= place->alpha;
    return color;
}

/** Turns the letters of a line to capitals. */
static void capitalize(char *text) {
    for (char *c = text; *c != '\0'; c++) {
        if (*c >= 'a' && *c <= 'z') {
            *c = (char)(*c - 'a' + 'A');
        }
    }
}

/** A line in design pixels before it is placed. */
typedef struct LineSpec {
    const char *text;
    float x, baseline_y, size;
    bool centered;
    MoTechExtractColor color;
} LineSpec;

/** Places a line and appends it to the frame. */
static void add_line(MoTechExtractFrame *frame, const Place *place, const LineSpec *spec,
                     bool capitals) {
    MoTechExtractLine *line = &frame->lines[frame->line_count++];
    line->x = at_x(place, spec->x);
    line->baseline_y = at_y(place, spec->baseline_y);
    line->size = spec->size * place->scale;
    line->centered = spec->centered;
    line->color = faded(spec->color, place);
    motech_text_message(line->text, sizeof line->text, "%s", spec->text);
    if (capitals) {
        capitalize(line->text);
    }
}

/** Appends the check mark of a finished row, sized with its row. */
static void add_mark(MoTechExtractFrame *frame, const Place *place, float baseline, float shrink) {
    MoTechExtractMark *mark = &frame->marks[frame->mark_count++];
    float y = baseline - MARK_LIFT * shrink;
    mark->x[0] = at_x(place, MARK_X);
    mark->y[0] = at_y(place, y);
    mark->x[1] = at_x(place, MARK_X + MARK_ELBOW_X * shrink);
    mark->y[1] = at_y(place, y + MARK_DROP * shrink);
    mark->x[2] = at_x(place, MARK_X + MARK_END_X * shrink);
    mark->y[2] = at_y(place, y + (MARK_DROP - MARK_RISE) * shrink);
    mark->width = MARK_WIDTH * shrink * place->scale;
    mark->color = faded(k_done, place);
}

/** Tells whether a row of the list is finished. Row 0 is the font step. */
static bool row_done(const MoTechExtractScreen *screen, size_t row) {
    if (row == 0) {
        return screen->phase != MOTECH_EXTRACT_FONTS;
    }
    return row < screen->rom_count || screen->phase >= MOTECH_EXTRACT_COMPLETE;
}

/** Writes the rows of the list, closer and smaller when they would leave their band. */
static void add_rows(const MoTechExtractScreen *screen, const Place *place,
                     MoTechExtractFrame *frame) {
    size_t rows = screen->rom_count + 1;
    float pitch = rows > 1 ? fminf(ROW_PITCH, ROW_BAND / (float)(rows - 1)) : ROW_PITCH;
    float size = fminf(ROW_SIZE, pitch * ROW_SIZE_PER_PITCH);
    for (size_t i = 0; i < rows; i++) {
        float baseline = ROW_FIRST_BASELINE + pitch * (float)i;
        bool done = row_done(screen, i);
        const char *text = k_font_step;
        if (i > 0) {
            text = screen->roms[i - 1];
        }
        LineSpec spec = {
            .text = text,
            .x = ROW_X,
            .baseline_y = baseline,
            .size = size,
            .color = done ? k_done : k_active,
        };
        add_line(frame, place, &spec, screen->theme.capitals_only);
        if (done) {
            add_mark(frame, place, baseline, size / ROW_SIZE);
        }
    }
}

/** Writes the line under the bar and, on a finished screen, the prompt. */
static void add_footer(const MoTechExtractScreen *screen, const Place *place,
                       MoTechExtractFrame *frame) {
    bool finished = screen->phase >= MOTECH_EXTRACT_COMPLETE;
    bool capitals = screen->theme.capitals_only;
    if (screen->status[0] != '\0') {
        LineSpec status = {
            .text = screen->status,
            .x = BAR_X,
            .baseline_y = STATUS_BASELINE,
            .size = STATUS_SIZE,
            .color = finished ? k_active : k_status,
        };
        add_line(frame, place, &status, capitals);
    }
    if (finished) {
        LineSpec prompt = {
            .text = k_prompt,
            .x = PROMPT_X,
            .baseline_y = PROMPT_BASELINE,
            .size = PROMPT_SIZE,
            .centered = true,
            .color = screen->theme.accent,
        };
        add_line(frame, place, &prompt, capitals);
    }
}

/** Writes the slim bar. */
static void add_bar(const MoTechExtractScreen *screen, const Place *place,
                    MoTechExtractFrame *frame) {
    frame->track = (MoTechRect){at_x(place, BAR_X), at_y(place, BAR_Y), BAR_W * place->scale,
                                BAR_H * place->scale};
    frame->fill = frame->track;
    frame->fill.w *= screen->fraction;
    frame->track_color = faded(k_track, place);
    frame->fill_color = faded(screen->theme.accent, place);
}

/** Writes the two parts of the wordmark against the bottom right corner of the surface. */
static void add_wordmark(const Place *place, float width, float height, MoTechExtractFrame *frame) {
    float ink = (float)(MOTECH_WORDMARK_ATLAS_W - 2 * MOTECH_WORDMARK_SPREAD);
    float pixel = MARK_INK_W * place->scale / ink; /* surface units per atlas pixel */
    float pad = (float)MOTECH_WORDMARK_SPREAD * pixel;
    float right = width - MARK_MARGIN_RIGHT * place->scale + pad - place->slide;
    float bottom = height - MARK_MARGIN_BOTTOM * place->scale + pad;
    float left = right - (float)MOTECH_WORDMARK_ATLAS_W * pixel;
    float top = bottom - (float)MOTECH_WORDMARK_ATLAS_H * pixel;
    float split = (float)MOTECH_WORDMARK_SPLIT * pixel;
    float u = (float)MOTECH_WORDMARK_SPLIT / (float)MOTECH_WORDMARK_ATLAS_W;
    frame->wordmark[0] = (MoTechExtractQuad){
        .dst = {left, top, split, bottom - top},
        .u1 = u,
        .v1 = 1.0f,
        .color = faded(k_wordmark_m, place),
    };
    frame->wordmark[1] = (MoTechExtractQuad){
        .dst = {left + split, top, right - left - split, bottom - top},
        .u0 = u,
        .u1 = 1.0f,
        .v1 = 1.0f,
        .color = faded(k_wordmark_rest, place),
    };
}

/** Tells whether a surface side is finite and above 0. */
static bool side_ok(float side) {
    return isfinite(side) && side > 0.0f;
}

int motech_extract_screen_frame(const MoTechExtractScreen *screen, float width, float height,
                                MoTechExtractFrame *out) {
    bool sized = side_ok(width) && side_ok(height);
    if (!live(screen) || out == nullptr || !sized) {
        return MOTECH_ERR_INVALID;
    }
    float gone = screen->phase >= MOTECH_EXTRACT_DISMISSING
                     ? motech_ui_transition_value(&screen->dismiss)
                     : 0.0f;
    float scale = fminf(width / DESIGN_W, height / DESIGN_H);
    Place place = {
        .scale = scale,
        .left = (width - DESIGN_W * scale) / 2.0f,
        .top = (height - DESIGN_H * scale) / 2.0f,
        .slide = gone * width,
        .alpha = 1.0f - gone,
    };
    *out = (MoTechExtractFrame){.background = k_black, .font = screen->theme.font};
    add_rows(screen, &place, out);
    add_footer(screen, &place, out);
    add_bar(screen, &place, out);
    add_wordmark(&place, width, height, out);
    return MOTECH_OK;
}
