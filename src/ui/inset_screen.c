#include "motech/inset_screen.h"

#include <math.h>
#include <string.h>

#include "motech/font.h"
#include "powered_by.h"

constexpr float OUTLINE = 2.0f;
constexpr float DIM_ALPHA = 0.6f;
constexpr float BADGE_SCALE = 0.75f; /* of the badge on the opening screen */

constexpr float TITLE_SIZE = 32.0f;
constexpr float PLACE_SIZE = 16.0f;
constexpr float ROW_PAD = 14.0f;
constexpr float LABEL_SIZE = 20.0f;
constexpr float NOTE_SIZE = 16.0f;
constexpr float ROW_GAP = 16.0f; /* between the label and a note beside it */
constexpr float MARK_BOX = 18.0f;
constexpr float MARK_LINE = 2.0f;
constexpr float MARK_INSET = 5.0f;
constexpr float SCROLL_W = 6.0f;
constexpr float STATUS_SIZE = 16.0f;
constexpr float BAR_H = 8.0f;
constexpr float BUTTON_SIZE = 20.0f;
constexpr float BUTTON_PAD = 20.0f;      /* beside the label, part of the place a pointer hits */
constexpr float BUTTON_RULE_H = 2.0f;    /* of the line under the focused label */
constexpr float BUTTON_RULE_DROP = 8.0f; /* from its baseline */

/**
 * A design surface and the places of the panel in its middle, counted from the top left of the
 * panel. Both shapes share every text size and scale as the opening screen does, so a turned phone
 * keeps its sizes. A stacked panel has each note under its label and its buttons in the middle.
 */
typedef struct Layout {
    float design_w, design_h;
    float panel_w, panel_h, margin;
    float title_baseline, place_baseline;
    float list_top, row_h, label_baseline, note_baseline, note_w;
    float status_baseline, bar_top;
    float button_top, button_h, button_gap, button_baseline;
    bool stacked;
} Layout;

static const Layout k_wide = {
    .design_w = 1280.0f,
    .design_h = 720.0f,
    .panel_w = 1060.0f,
    .panel_h = 630.0f,
    .margin = 32.0f,
    .title_baseline = 99.0f, /* under the release and the badge */
    .place_baseline = 124.0f,
    .list_top = 138.0f,
    .row_h = 45.0f,
    .label_baseline = 29.0f,
    .note_baseline = 29.0f,
    .note_w = 380.0f,
    .status_baseline = 528.0f,
    .bar_top = 542.0f,
    .button_top = 562.0f,
    .button_h = 44.0f,
    .button_gap = 8.0f,
    .button_baseline = 29.0f,
};

static const Layout k_tall = {
    .design_w = 720.0f,
    .design_h = 1280.0f,
    .panel_w = 696.0f,
    .panel_h = 1024.0f,
    .margin = 20.0f,
    .title_baseline = 128.0f, /* under the release and the badge */
    .place_baseline = 160.0f,
    .list_top = 184.0f,
    .row_h = 84.0f,
    .label_baseline = 36.0f,
    .note_baseline = 66.0f,
    .status_baseline = 894.0f,
    .bar_top = 910.0f,
    .button_top = 936.0f,
    .button_h = 64.0f,
    .button_gap = 13.0f,
    .button_baseline = 39.0f,
    .stacked = true,
};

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
    return motech_release_valid(view->release) && view->fraction <= 1.0f; /* which no NaN is */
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

/** Where the panel lies on a surface, its layout and the frame that is filled. */
typedef struct Canvas {
    const Layout *layout;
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

/** Returns the width between the margins of the panel. */
static float inner_w(const Layout *layout) {
    return layout->panel_w - 2 * layout->margin;
}

/** Draws the panel, its title and the place under it. */
static void add_head(const Canvas *canvas, const MoTechInsetView *view) {
    const Layout *layout = canvas->layout;
    const MoTechRect panel = {0.0f, 0.0f, layout->panel_w, layout->panel_h};
    add_fill(canvas, panel, k_dark);
    add_fill(canvas, shrink(panel, OUTLINE), k_black);
    add_line(canvas, &(LineSpec){
                         .text = view->title,
                         .x = layout->margin,
                         .baseline_y = layout->title_baseline,
                         .size = TITLE_SIZE,
                         .width = inner_w(layout),
                         .align = MOTECH_EXTRACT_ALIGN_LEFT,
                         .color = k_white,
                     });
    add_line(canvas, &(LineSpec){
                         .text = view->place,
                         .x = layout->margin,
                         .baseline_y = layout->place_baseline,
                         .size = PLACE_SIZE,
                         .width = inner_w(layout),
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

/** Draws the label and the note of a row, side by side or one under the other. */
static void add_texts(const Canvas *canvas, const MoTechInsetRow *row, MoTechRect rect,
                      float indent) {
    const Layout *layout = canvas->layout;
    bool stacked = layout->stacked;
    float beside = !stacked && row->note[0] != '\0' ? layout->note_w + ROW_GAP : 0.0f;
    add_line(canvas, &(LineSpec){
                         .text = row->label,
                         .x = rect.x + indent,
                         .baseline_y = rect.y + layout->label_baseline,
                         .size = LABEL_SIZE,
                         .width = rect.w - indent - beside - ROW_PAD,
                         .align = MOTECH_EXTRACT_ALIGN_LEFT,
                         .color = row->quiet ? k_grey : k_white,
                     });
    LineSpec note = {
        .text = row->note,
        .x = rect.x + rect.w - ROW_PAD,
        .baseline_y = rect.y + layout->note_baseline,
        .size = NOTE_SIZE,
        .width = layout->note_w,
        .align = MOTECH_EXTRACT_ALIGN_RIGHT,
        .color = row->quiet ? k_grey : k_light,
    };
    if (stacked) {
        note.x = rect.x + indent;
        note.width = rect.w - indent - ROW_PAD;
        note.align = MOTECH_EXTRACT_ALIGN_LEFT;
    }
    add_line(canvas, &note);
}

/** Draws one row at a place of the list. */
static void add_row(const Canvas *canvas, const MoTechInsetView *view, size_t index, size_t slot,
                    bool focused) {
    const Layout *layout = canvas->layout;
    const MoTechRect rect = {layout->margin, layout->list_top + layout->row_h * (float)slot,
                             inner_w(layout) - SCROLL_W - ROW_PAD, layout->row_h};
    MoTechInsetRow row = {0};
    view->row(view->self, index, &row);
    if (focused) {
        add_fill(canvas, rect, k_dark);
    }
    add_texts(canvas, &row, rect, ROW_PAD + add_mark(canvas, rect, row.mark));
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
    const Layout *layout = canvas->layout;
    float list_h = layout->row_h * (float)MOTECH_INSET_MAX_ROWS;
    float per_row = list_h / (float)view->row_count;
    MoTechRect track = {layout->margin + inner_w(layout) - SCROLL_W, layout->list_top, SCROLL_W,
                        list_h};
    add_fill(canvas, track, k_dark);
    track.y += per_row * (float)inset->first;
    track.h = per_row * (float)MOTECH_INSET_MAX_ROWS;
    add_fill(canvas, track, k_grey);
}

/** The buttons of a view as they are drawn: the label of each, its width and that of its place. */
typedef struct Buttons {
    char labels[MOTECH_INSET_MAX_BUTTONS][MOTECH_EXTRACT_TEXT_CAP];
    float text_w[MOTECH_INSET_MAX_BUTTONS];
    float w[MOTECH_INSET_MAX_BUTTONS];
} Buttons;

/** Cuts each label to a widest place and measures it. Returns the width of all places. */
static float cut_buttons(const Layout *layout, const MoTechInsetView *view, float widest,
                         Buttons *out) {
    float taken = layout->button_gap * (float)(view->button_count - 1);
    for (size_t i = 0; i < view->button_count; i++) {
        const LineSpec spec = {
            .text = view->buttons[i],
            .size = BUTTON_SIZE,
            .width = widest - 2 * BUTTON_PAD,
        };
        fit_text(&spec, out->labels[i]);
        float width = 0.0f;
        if (motech_font_measure(out->labels[i], BUTTON_SIZE, &width) != MOTECH_OK) {
            width = spec.width;
        }
        out->text_w[i] = width;
        out->w[i] = width + 2 * BUTTON_PAD;
        taken += out->w[i];
    }
    return taken;
}

/** Sizes the buttons to their labels, and to equal shares when they do not fit in the panel. */
static float size_buttons(const Layout *layout, const MoTechInsetView *view, Buttons *out) {
    float taken = cut_buttons(layout, view, inner_w(layout), out);
    if (taken <= inner_w(layout)) {
        return taken;
    }
    float gaps = layout->button_gap * (float)(view->button_count - 1);
    float share = (inner_w(layout) - gaps) / (float)view->button_count;
    return cut_buttons(layout, view, share, out);
}

/** Draws one button: its label alone, and a line under it when it has the focus. */
static void add_button(const Canvas *canvas, const Buttons *buttons, size_t index, float x,
                       bool focused) {
    const Layout *layout = canvas->layout;
    const MoTechRect rect = {x, layout->button_top, buttons->w[index], layout->button_h};
    float baseline = layout->button_top + layout->button_baseline;
    if (focused) {
        const MoTechRect rule = {x + BUTTON_PAD, baseline + BUTTON_RULE_DROP,
                                 buttons->text_w[index], BUTTON_RULE_H};
        add_fill(canvas, rule, k_white);
    }
    add_line(canvas, &(LineSpec){
                         .text = buttons->labels[index],
                         .x = x + rect.w / 2,
                         .baseline_y = baseline,
                         .size = BUTTON_SIZE,
                         .width = rect.w - BUTTON_PAD,
                         .color = focused ? k_white : k_grey,
                     });
    add_hit(canvas, rect, (MoTechInsetTarget){MOTECH_INSET_BUTTON, index});
}

/** Draws the buttons side by side. The first label of a wide panel stands on its margin, and the
 * buttons of a stacked one in its middle. */
static void add_buttons(const Canvas *canvas, const MoTechInset *inset,
                        const MoTechInsetView *view) {
    const Layout *layout = canvas->layout;
    Buttons buttons = {0};
    float taken = size_buttons(layout, view, &buttons);
    float x = layout->stacked ? (layout->panel_w - taken) / 2 : layout->margin - BUTTON_PAD;
    for (size_t i = 0; i < view->button_count; i++) {
        bool focused = inset->focus.part == MOTECH_INSET_BUTTON && inset->focus.index == i;
        add_button(canvas, &buttons, i, x, focused);
        x += buttons.w[i] + layout->button_gap;
    }
}

/** Draws the line over the buttons, the bar and the buttons. */
static void add_foot(const Canvas *canvas, const MoTechInset *inset, const MoTechInsetView *view) {
    const Layout *layout = canvas->layout;
    add_line(canvas, &(LineSpec){
                         .text = view->status,
                         .x = layout->margin,
                         .baseline_y = layout->status_baseline,
                         .size = STATUS_SIZE,
                         .width = inner_w(layout),
                         .align = MOTECH_EXTRACT_ALIGN_LEFT,
                         .color = k_light,
                     });
    if (view->fraction >= 0.0f) {
        MoTechRect bar = {layout->margin, layout->bar_top, inner_w(layout), BAR_H};
        add_fill(canvas, bar, k_dark);
        bar.w *= view->fraction;
        add_fill(canvas, bar, k_white);
    }
    add_buttons(canvas, inset, view);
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
    const Layout *layout = height > width ? &k_tall : &k_wide;
    float scale = fminf(width / layout->design_w, height / layout->design_h);
    const Canvas canvas = {
        .layout = layout,
        .scale = scale,
        .left = (width - layout->panel_w * scale) / 2,
        .top = (height - layout->panel_h * scale) / 2,
        .frame = out,
    };
    MoTechExtractColor dim = k_black;
    dim.a = DIM_ALPHA;
    out->fills[out->fill_count++] = (MoTechInsetFill){{0.0f, 0.0f, width, height}, dim};
    out->panel = on_surface(&canvas, (MoTechRect){0.0f, 0.0f, layout->panel_w, layout->panel_h});
    add_head(&canvas, view);
    add_list(&canvas, &shown, view);
    add_foot(&canvas, &shown, view);
    MoTechPoweredBy badge;
    motech_powered_by_place(out->panel.x + out->panel.w, out->panel.y, scale * BADGE_SCALE, &badge);
    memcpy(out->wordmark, badge.wordmark, sizeof out->wordmark);
    out->lines[out->line_count++] = badge.label;
    motech_release_place(out->panel.x + layout->margin * scale, out->panel.y, scale * BADGE_SCALE,
                         view->release, &out->lines[out->line_count++]);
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
