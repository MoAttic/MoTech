#include "motech/inset_screen.h"

#include <math.h>
#include <string.h>

#include "motech/font.h"
#include "powered_by.h"

/* The design surface and the panel in its middle. Places in the panel count from its top left. */
constexpr float DESIGN_W = 1280.0f;
constexpr float DESIGN_H = 720.0f;
constexpr float PANEL_W = 1060.0f;
constexpr float PANEL_H = 610.0f;
constexpr float OUTLINE = 2.0f;
constexpr float MARGIN = 32.0f;
constexpr float INNER_W = PANEL_W - 2 * MARGIN;
constexpr float DIM_ALPHA = 0.6f;
constexpr float BADGE_SCALE = 0.75f; /* of the badge on the opening screen */

constexpr float TITLE_SIZE = 32.0f;
constexpr float TITLE_BASELINE = 61.0f; /* that of the badge */
constexpr float TITLE_W = 620.0f;       /* ends before the badge */
constexpr float PLACE_SIZE = 16.0f;
constexpr float PLACE_BASELINE = 90.0f;

constexpr float LIST_TOP = 108.0f;
constexpr float ROW_H = 45.0f;
constexpr float ROW_BASELINE = 29.0f;
constexpr float ROW_PAD = 14.0f;
constexpr float LABEL_SIZE = 20.0f;
constexpr float NOTE_SIZE = 16.0f;
constexpr float NOTE_W = 380.0f;
constexpr float ROW_GAP = 16.0f; /* between the label and the note */
constexpr float MARK_BOX = 18.0f;
constexpr float MARK_LINE = 2.0f;
constexpr float MARK_INSET = 5.0f;
constexpr float SCROLL_W = 6.0f;

constexpr float STATUS_SIZE = 16.0f;
constexpr float STATUS_BASELINE = 498.0f;
constexpr float BAR_TOP = 512.0f;
constexpr float BAR_H = 8.0f;
constexpr float BUTTON_TOP = 536.0f;
constexpr float BUTTON_H = 44.0f;
constexpr float BUTTON_W = 240.0f;
constexpr float BUTTON_GAP = 16.0f;
constexpr float BUTTON_BASELINE = 29.0f;
constexpr float BUTTON_SIZE = 20.0f;

/* The longest text that is read, far more than a line shows. */
constexpr size_t SOURCE_CAP = 1024;
constexpr size_t DOTS = 3;
constexpr unsigned char UTF8_TAIL_MASK = 0xc0;
constexpr unsigned char UTF8_TAIL = 0x80;

static const MoTechExtractColor k_black = {0.0f, 0.0f, 0.0f, 1.0f};
static const MoTechExtractColor k_white = {1.0f, 1.0f, 1.0f, 1.0f};
static const MoTechExtractColor k_light = {215.0f / 255.0f, 215.0f / 255.0f, 215.0f / 255.0f, 1.0f};
static const MoTechExtractColor k_grey = {150.0f / 255.0f, 150.0f / 255.0f, 150.0f / 255.0f, 1.0f};
static const MoTechExtractColor k_dark = {58.0f / 255.0f, 58.0f / 255.0f, 58.0f / 255.0f, 1.0f};

/** Tells whether the texts and the rows of a view are there. */
static bool view_told(const MoTechInsetView *view) {
    bool titled = view->title != nullptr && view->place != nullptr;
    bool listed = view->row_count == 0 || view->row != nullptr;
    return titled && listed && view->status != nullptr;
}

/** Tells whether a view holds the rules of its type. */
static bool view_sound(const MoTechInsetView *view) {
    if (view == nullptr || !view_told(view)) {
        return false;
    }
    if (view->button_count == 0 || view->button_count > MOTECH_INSET_MAX_BUTTONS) {
        return false;
    }
    for (size_t i = 0; i < view->button_count; i++) {
        if (view->buttons[i] == nullptr) {
            return false;
        }
    }
    return view->fraction <= 1.0f; /* which no NaN is */
}

/** Returns the last first row that leaves no gap under the list. */
static size_t last_first(const MoTechInsetView *view) {
    return view->row_count > MOTECH_INSET_MAX_ROWS ? view->row_count - MOTECH_INSET_MAX_ROWS : 0;
}

/** Scrolls until the focused row is in sight. */
static void show_focus(MoTechInset *inset, const MoTechInsetView *view) {
    if (inset->focus.part == MOTECH_INSET_ROW) {
        size_t row = inset->focus.index;
        if (row < inset->first) {
            inset->first = row;
        } else if (row - inset->first >= MOTECH_INSET_MAX_ROWS) {
            inset->first = row - MOTECH_INSET_MAX_ROWS + 1;
        }
    }
    size_t last = last_first(view);
    inset->first = inset->first < last ? inset->first : last;
}

int motech_inset_focus(MoTechInset *inset, const MoTechInsetView *view, MoTechInsetTarget target) {
    if (inset == nullptr || !view_sound(view)) {
        return MOTECH_ERR_INVALID;
    }
    bool row = target.part == MOTECH_INSET_ROW && target.index < view->row_count;
    bool button = target.part == MOTECH_INSET_BUTTON && target.index < view->button_count;
    if (!row && !button) {
        return MOTECH_ERR_INVALID;
    }
    inset->focus = target;
    show_focus(inset, view);
    return MOTECH_OK;
}

int motech_inset_settle(MoTechInset *inset, const MoTechInsetView *view) {
    if (inset == nullptr || !view_sound(view)) {
        return MOTECH_ERR_INVALID;
    }
    bool button = inset->focus.part == MOTECH_INSET_BUTTON;
    if (!button && view->row_count == 0) {
        inset->focus = (MoTechInsetTarget){MOTECH_INSET_BUTTON, 0};
        button = true;
    }
    size_t count = button ? view->button_count : view->row_count;
    inset->focus.part = button ? MOTECH_INSET_BUTTON : MOTECH_INSET_ROW;
    inset->focus.index = inset->focus.index < count ? inset->focus.index : count - 1;
    show_focus(inset, view);
    return MOTECH_OK;
}

/** Moves the focus up or down by a number of rows. */
static void move_rows(MoTechInset *inset, const MoTechInsetView *view, bool down, size_t step) {
    MoTechInsetTarget *focus = &inset->focus;
    size_t last = view->row_count - 1;
    if (focus->part == MOTECH_INSET_BUTTON) {
        if (!down && view->row_count > 0) {
            *focus = (MoTechInsetTarget){MOTECH_INSET_ROW, last};
        }
        return;
    }
    if (!down) {
        focus->index -= step < focus->index ? step : focus->index;
    } else if (focus->index == last) {
        *focus = (MoTechInsetTarget){MOTECH_INSET_BUTTON, 0};
    } else {
        focus->index += step < last - focus->index ? step : last - focus->index;
    }
}

/** Moves the focus along the buttons. */
static void move_buttons(MoTechInset *inset, const MoTechInsetView *view, bool right) {
    MoTechInsetTarget *focus = &inset->focus;
    if (focus->part != MOTECH_INSET_BUTTON) {
        return;
    }
    if (right) {
        focus->index += focus->index + 1 < view->button_count ? 1 : 0;
    } else {
        focus->index -= focus->index > 0 ? 1 : 0;
    }
}

int motech_inset_move(MoTechInset *inset, const MoTechInsetView *view, MoTechInsetInput input) {
    int status = motech_inset_settle(inset, view);
    if (status != MOTECH_OK) {
        return status;
    }
    switch (input) {
    case MOTECH_INSET_UP:
    case MOTECH_INSET_DOWN:
        move_rows(inset, view, input == MOTECH_INSET_DOWN, 1);
        break;
    case MOTECH_INSET_PAGE_UP:
    case MOTECH_INSET_PAGE_DOWN:
        move_rows(inset, view, input == MOTECH_INSET_PAGE_DOWN, MOTECH_INSET_MAX_ROWS);
        break;
    case MOTECH_INSET_LEFT:
    case MOTECH_INSET_RIGHT:
        move_buttons(inset, view, input == MOTECH_INSET_RIGHT);
        break;
    case MOTECH_INSET_ACCEPT:
    case MOTECH_INSET_BACK:
        break;
    default:
        return MOTECH_ERR_INVALID;
    }
    show_focus(inset, view);
    return MOTECH_OK;
}

int motech_inset_scroll(MoTechInset *inset, const MoTechInsetView *view, int rows) {
    int status = motech_inset_settle(inset, view);
    if (status != MOTECH_OK) {
        return status;
    }
    size_t last = last_first(view);
    size_t step = rows < 0 ? (size_t)0 - (size_t)rows : (size_t)rows;
    size_t room = rows < 0 ? inset->first : last - inset->first;
    step = step < room ? step : room;
    inset->first = rows < 0 ? inset->first - step : inset->first + step;
    if (inset->focus.part == MOTECH_INSET_ROW) {
        size_t low = inset->first;
        size_t high = low + MOTECH_INSET_MAX_ROWS - 1;
        size_t at = inset->focus.index > low ? inset->focus.index : low;
        at = at < high ? at : high;
        inset->focus.index = at < view->row_count ? at : view->row_count - 1;
    }
    return MOTECH_OK;
}

/** Where the panel lies on a surface, and the frame that is filled. */
typedef struct Canvas {
    float scale, left, top;
    MoTechInsetFrame *frame;
} Canvas;

/** Moves a rectangle of the panel to the surface. */
static MoTechRect on_surface(const Canvas *canvas, MoTechRect r) {
    float s = canvas->scale;
    return (MoTechRect){canvas->left + r.x * s, canvas->top + r.y * s, r.w * s, r.h * s};
}

/** Appends a flat rectangle of the panel. */
static void add_fill(const Canvas *canvas, MoTechRect rect, MoTechExtractColor color) {
    MoTechInsetFrame *frame = canvas->frame;
    frame->fills[frame->fill_count++] = (MoTechInsetFill){on_surface(canvas, rect), color};
}

/** Appends a place that a pointer can hit. */
static void add_hit(const Canvas *canvas, MoTechRect rect, MoTechInsetTarget target) {
    MoTechInsetFrame *frame = canvas->frame;
    frame->hits[frame->hit_count++] = (MoTechInsetHit){on_surface(canvas, rect), target};
}

/** Returns a rectangle that is smaller by an edge on each side. */
static MoTechRect shrink(MoTechRect r, float edge) {
    return (MoTechRect){r.x + edge, r.y + edge, r.w - 2 * edge, r.h - 2 * edge};
}

/** Copies a text in the letters of the built in font. Returns its length. */
static size_t to_ascii(const char *text, char out[SOURCE_CAP]) {
    size_t n = 0;
    for (const char *c = text; *c != '\0' && n + 1 < SOURCE_CAP; c++) {
        unsigned char byte = (unsigned char)*c;
        if ((byte & UTF8_TAIL_MASK) == UTF8_TAIL) {
            continue; /* one question mark for a whole character */
        }
        out[n++] = byte >= ' ' && byte <= '~' ? *c : '?';
    }
    out[n] = '\0';
    return n;
}

/** A line of the panel: its text, the most it may take and how it stands. */
typedef struct LineSpec {
    const char *text;
    float x, baseline_y, size, width;
    MoTechExtractAlign align;
    MoTechExtractColor color;
    bool keep_end; /* of a text that is too wide, such as a path */
} LineSpec;

/** Writes the first or the last count characters of a text, with three dots for the rest. */
static void cut_text(const char *text, size_t length, size_t count, bool keep_end,
                     char out[MOTECH_EXTRACT_TEXT_CAP]) {
    if (count == length) {
        memcpy(out, text, length + 1);
        return;
    }
    size_t dots = count;
    size_t kept = 0;
    if (keep_end) {
        dots = 0;
        kept = DOTS;
        text += length - count;
    }
    memcpy(out + dots, "...", DOTS);
    memcpy(out + kept, text, count);
    out[count + DOTS] = '\0';
}

/** Tells whether a text is no wider than a line may be. */
static bool fits(const char *text, const LineSpec *spec) {
    float width = 0.0f;
    return motech_font_measure(text, spec->size, &width) == MOTECH_OK && width <= spec->width;
}

/** Writes as much of the text of a line as fits. */
static void fit_text(const LineSpec *spec, char out[MOTECH_EXTRACT_TEXT_CAP]) {
    char source[SOURCE_CAP];
    size_t length = to_ascii(spec->text, source);
    if (length < MOTECH_EXTRACT_TEXT_CAP) {
        cut_text(source, length, length, spec->keep_end, out);
        if (fits(out, spec)) {
            return;
        }
    }
    size_t low = 0;
    size_t high = MOTECH_EXTRACT_TEXT_CAP - 1 - DOTS;
    high = high < length ? high : length - 1;
    while (low < high) {
        size_t middle = low + (high - low + 1) / 2;
        cut_text(source, length, middle, spec->keep_end, out);
        if (fits(out, spec)) {
            low = middle;
        } else {
            high = middle - 1;
        }
    }
    cut_text(source, length, low, spec->keep_end, out);
}

/** Appends a line unless it is empty. */
static void add_line(const Canvas *canvas, const LineSpec *spec) {
    if (spec->text[0] == '\0') {
        return;
    }
    MoTechInsetFrame *frame = canvas->frame;
    MoTechExtractLine *line = &frame->lines[frame->line_count++];
    *line = (MoTechExtractLine){
        .x = canvas->left + spec->x * canvas->scale,
        .baseline_y = canvas->top + spec->baseline_y * canvas->scale,
        .size = spec->size * canvas->scale,
        .align = spec->align,
        .color = spec->color,
    };
    fit_text(spec, line->text);
}

/** Draws the panel, its title and the place under it. */
static void add_head(const Canvas *canvas, const MoTechInsetView *view) {
    const MoTechRect panel = {0.0f, 0.0f, PANEL_W, PANEL_H};
    add_fill(canvas, panel, k_dark);
    add_fill(canvas, shrink(panel, OUTLINE), k_black);
    add_line(canvas, &(LineSpec){
                         .text = view->title,
                         .x = MARGIN,
                         .baseline_y = TITLE_BASELINE,
                         .size = TITLE_SIZE,
                         .width = TITLE_W,
                         .align = MOTECH_EXTRACT_ALIGN_LEFT,
                         .color = k_white,
                     });
    add_line(canvas, &(LineSpec){
                         .text = view->place,
                         .x = MARGIN,
                         .baseline_y = PLACE_BASELINE,
                         .size = PLACE_SIZE,
                         .width = INNER_W,
                         .align = MOTECH_EXTRACT_ALIGN_LEFT,
                         .color = k_grey,
                         .keep_end = true,
                     });
}

/** Draws the box of a row and returns the room it takes. */
static float add_mark(const Canvas *canvas, MoTechRect row, MoTechInsetMark mark) {
    if (mark == MOTECH_INSET_NO_MARK) {
        return 0.0f;
    }
    const MoTechRect box = {row.x + ROW_PAD, row.y + (row.h - MARK_BOX) / 2, MARK_BOX, MARK_BOX};
    add_fill(canvas, box, k_grey);
    add_fill(canvas, shrink(box, MARK_LINE), k_black);
    if (mark == MOTECH_INSET_MARK_ON) {
        add_fill(canvas, shrink(box, MARK_INSET), k_white);
    }
    return MARK_BOX + ROW_PAD;
}

/** Draws one row at a place of the list. */
static void add_row(const Canvas *canvas, const MoTechInsetView *view, size_t index, size_t slot,
                    bool focused) {
    const MoTechRect rect = {MARGIN, LIST_TOP + ROW_H * (float)slot, INNER_W - SCROLL_W - ROW_PAD,
                             ROW_H};
    MoTechInsetRow row = {0};
    view->row(view->self, index, &row);
    if (focused) {
        add_fill(canvas, rect, k_dark);
    }
    float indent = ROW_PAD + add_mark(canvas, rect, row.mark);
    float note = row.note[0] != '\0' ? NOTE_W + ROW_GAP : 0.0f;
    add_line(canvas, &(LineSpec){
                         .text = row.label,
                         .x = rect.x + indent,
                         .baseline_y = rect.y + ROW_BASELINE,
                         .size = LABEL_SIZE,
                         .width = rect.w - indent - note - ROW_PAD,
                         .align = MOTECH_EXTRACT_ALIGN_LEFT,
                         .color = row.quiet ? k_grey : k_white,
                     });
    add_line(canvas, &(LineSpec){
                         .text = row.note,
                         .x = rect.x + rect.w - ROW_PAD,
                         .baseline_y = rect.y + ROW_BASELINE,
                         .size = NOTE_SIZE,
                         .width = NOTE_W,
                         .align = MOTECH_EXTRACT_ALIGN_RIGHT,
                         .color = row.quiet ? k_grey : k_light,
                     });
    add_hit(canvas, rect, (MoTechInsetTarget){MOTECH_INSET_ROW, index});
}

/** Draws the rows in sight and, for a longer list, where they lie in it. */
static void add_list(const Canvas *canvas, const MoTechInset *inset, const MoTechInsetView *view) {
    for (size_t slot = 0; slot < MOTECH_INSET_MAX_ROWS; slot++) {
        size_t index = inset->first + slot;
        if (index >= view->row_count) {
            break;
        }
        bool focused = inset->focus.part == MOTECH_INSET_ROW && inset->focus.index == index;
        add_row(canvas, view, index, slot, focused);
    }
    if (view->row_count <= MOTECH_INSET_MAX_ROWS) {
        return;
    }
    float list_h = ROW_H * (float)MOTECH_INSET_MAX_ROWS;
    float per_row = list_h / (float)view->row_count;
    MoTechRect track = {MARGIN + INNER_W - SCROLL_W, LIST_TOP, SCROLL_W, list_h};
    add_fill(canvas, track, k_dark);
    track.y += per_row * (float)inset->first;
    track.h = per_row * (float)MOTECH_INSET_MAX_ROWS;
    add_fill(canvas, track, k_grey);
}

/** Draws one button. */
static void add_button(const Canvas *canvas, const char *label, size_t index, bool focused) {
    float x = MARGIN + (BUTTON_W + BUTTON_GAP) * (float)index;
    const MoTechRect rect = {x, BUTTON_TOP, BUTTON_W, BUTTON_H};
    add_fill(canvas, rect, focused ? k_white : k_dark);
    if (!focused) {
        add_fill(canvas, shrink(rect, OUTLINE), k_black);
    }
    add_line(canvas, &(LineSpec){
                         .text = label,
                         .x = x + BUTTON_W / 2,
                         .baseline_y = BUTTON_TOP + BUTTON_BASELINE,
                         .size = BUTTON_SIZE,
                         .width = BUTTON_W - 2 * ROW_PAD,
                         .color = focused ? k_black : k_white,
                     });
    add_hit(canvas, rect, (MoTechInsetTarget){MOTECH_INSET_BUTTON, index});
}

/** Draws the line over the buttons, the bar and the buttons. */
static void add_foot(const Canvas *canvas, const MoTechInset *inset, const MoTechInsetView *view) {
    add_line(canvas, &(LineSpec){
                         .text = view->status,
                         .x = MARGIN,
                         .baseline_y = STATUS_BASELINE,
                         .size = STATUS_SIZE,
                         .width = INNER_W,
                         .align = MOTECH_EXTRACT_ALIGN_LEFT,
                         .color = k_light,
                     });
    if (view->fraction >= 0.0f) {
        MoTechRect bar = {MARGIN, BAR_TOP, INNER_W, BAR_H};
        add_fill(canvas, bar, k_dark);
        bar.w *= view->fraction;
        add_fill(canvas, bar, k_white);
    }
    for (size_t i = 0; i < view->button_count; i++) {
        bool focused = inset->focus.part == MOTECH_INSET_BUTTON && inset->focus.index == i;
        add_button(canvas, view->buttons[i], i, focused);
    }
}

/** Tells whether a side of a surface is finite and above 0. */
static bool side_sound(float side) {
    return isfinite(side) && side > 0.0f;
}

int motech_inset_frame(const MoTechInset *inset, const MoTechInsetView *view, float width,
                       float height, MoTechInsetFrame *out) {
    bool sized = side_sound(width) && side_sound(height);
    if (inset == nullptr || out == nullptr || !sized) {
        return MOTECH_ERR_INVALID;
    }
    MoTechInset shown = *inset; /* a view that grew shorter moves no focus here */
    int status = motech_inset_settle(&shown, view);
    if (status != MOTECH_OK) {
        return status;
    }
    *out = (MoTechInsetFrame){0};
    float scale = fminf(width / DESIGN_W, height / DESIGN_H);
    const Canvas canvas = {
        .scale = scale,
        .left = (width - PANEL_W * scale) / 2,
        .top = (height - PANEL_H * scale) / 2,
        .frame = out,
    };
    MoTechExtractColor dim = k_black;
    dim.a = DIM_ALPHA;
    out->fills[out->fill_count++] = (MoTechInsetFill){{0.0f, 0.0f, width, height}, dim};
    out->panel = on_surface(&canvas, (MoTechRect){0.0f, 0.0f, PANEL_W, PANEL_H});
    add_head(&canvas, view);
    add_list(&canvas, &shown, view);
    add_foot(&canvas, &shown, view);
    MoTechPoweredBy badge;
    motech_powered_by_place(out->panel.x + out->panel.w, out->panel.y, scale * BADGE_SCALE, &badge);
    memcpy(out->wordmark, badge.wordmark, sizeof out->wordmark);
    out->lines[out->line_count++] = badge.label;
    return MOTECH_OK;
}

MoTechInsetTarget motech_inset_hit(const MoTechInsetFrame *frame, float x, float y) {
    for (size_t i = 0; frame != nullptr && i < frame->hit_count; i++) {
        MoTechRect r = frame->hits[i].rect;
        bool across = x >= r.x && x < r.x + r.w;
        bool down = y >= r.y && y < r.y + r.h;
        if (across && down) {
            return frame->hits[i].target;
        }
    }
    return (MoTechInsetTarget){0};
}
