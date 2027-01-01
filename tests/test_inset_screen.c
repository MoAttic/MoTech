#include "check.h"
#include "motech/inset_screen.h"

constexpr float W = 1280.0f;
constexpr float H = 720.0f;

static const char *g_label = "row";

static void fill_row(void *self, size_t index, MoTechInsetRow *out) {
    (void)self;
    *out = (MoTechInsetRow){.mark = index % 2 == 0 ? MOTECH_INSET_MARK_ON : MOTECH_INSET_MARK_OFF,
                            .quiet = index == 1};
    test_format(out->label, sizeof out->label, "%s %zu", g_label, index);
    test_format(out->note, sizeof out->note, "note %zu", index);
}

static MoTechInsetView view_of(size_t rows) {
    return (MoTechInsetView){
        .title = "Title",
        .place = "user/files",
        .status = "Status",
        .buttons = {"One", "Two", "Three"},
        .button_count = 3,
        .row_count = rows,
        .row = fill_row,
        .fraction = 0.5f,
        .release = "1.4.2",
    };
}

static MoTechInsetFrame frame_of(const MoTechInset *inset, const MoTechInsetView *view) {
    static MoTechInsetFrame frame;
    CHECK_EQ(motech_inset_frame(inset, view, W, H, &frame), MOTECH_OK);
    return frame;
}

static const MoTechExtractLine *line_of(const MoTechInsetFrame *frame, const char *text) {
    for (size_t i = 0; i < frame->line_count; i++) {
        if (test_same_text(frame->lines[i].text, text)) {
            return &frame->lines[i];
        }
    }
    return nullptr;
}

static void check_target(MoTechInsetTarget target, MoTechInsetPart part, size_t index) {
    CHECK_EQ(target.part, part);
    CHECK_EQ(target.index, index);
}

static void press(MoTechInset *inset, const MoTechInsetView *view, MoTechInsetInput input,
                  int times) {
    for (int i = 0; i < times; i++) {
        CHECK_EQ(motech_inset_move(inset, view, input), MOTECH_OK);
    }
}

static bool inside(MoTechRect outer, MoTechRect r) {
    bool across = r.x >= outer.x - 0.01f && r.x + r.w <= outer.x + outer.w + 0.01f;
    bool down = r.y >= outer.y - 0.01f && r.y + r.h <= outer.y + outer.h + 0.01f;
    return across && down;
}

static bool grey(MoTechExtractColor c) {
    return c.r == c.g && c.g == c.b;
}

/* Where a line starts and ends on the surface. */
static MoTechRect box_of(const MoTechExtractLine *line) {
    float width = 0.0f;
    MoTechExtractPlacement place = {0};
    CHECK_EQ(motech_font_measure(line->text, line->size, &width), MOTECH_OK);
    CHECK_EQ(motech_extract_line_place(line, width, &place), MOTECH_OK);
    return (MoTechRect){place.pen_x, line->baseline_y - line->size, width, line->size};
}

/* No line stands on another one, also when every text is cut. */
static void check_lines_apart(const MoTechInsetFrame *frame) {
    for (size_t i = 0; i < frame->line_count; i++) {
        MoTechRect a = box_of(&frame->lines[i]);
        for (size_t k = 0; k < i; k++) {
            MoTechRect b = box_of(&frame->lines[k]);
            bool beside = a.x + a.w <= b.x || b.x + b.w <= a.x;
            bool above = a.y + a.h <= b.y || b.y + b.h <= a.y;
            CHECK(beside || above);
        }
    }
}

static void fill_wide_row(void *self, size_t index, MoTechInsetRow *out) {
    fill_row(self, index, out);
    memset(out->label, 'W', sizeof out->label - 1);
    memset(out->note, 'M', sizeof out->note - 1);
}

static void keeps_wide_texts_apart(void) {
    const MoTechInset inset = {0};
    MoTechInsetView view = view_of(9);
    static const char wide[] =
        "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW";
    view.title = wide;
    view.status = wide;
    view.buttons[0] = wide;
    view.buttons[1] = wide;
    view.row = fill_wide_row;
    const MoTechInsetFrame frame = frame_of(&inset, &view);
    CHECK_EQ(frame.line_count, (size_t)MOTECH_INSET_MAX_LINES);
    check_lines_apart(&frame);
    static MoTechInsetFrame tall;
    CHECK_EQ(motech_inset_frame(&inset, &view, H, W, &tall), MOTECH_OK);
    CHECK_EQ(tall.line_count, (size_t)MOTECH_INSET_MAX_LINES);
    check_lines_apart(&tall);
}

static void keeps_everything_in_the_panel_on_every_surface(void) {
    static const float shapes[][2] = {{1280.0f, 720.0f},
                                      {3840.0f, 1600.0f},
                                      {1024.0f, 768.0f},
                                      {720.0f, 1280.0f},
                                      {64.0f, 48.0f}};
    const MoTechInset inset = {0};
    const MoTechInsetView view = view_of(20);
    for (size_t i = 0; i < sizeof shapes / sizeof shapes[0]; i++) {
        static MoTechInsetFrame frame;
        float width = shapes[i][0];
        float height = shapes[i][1];
        CHECK_EQ(motech_inset_frame(&inset, &view, width, height, &frame), MOTECH_OK);
        CHECK(inside((MoTechRect){0.0f, 0.0f, width, height}, frame.panel));
        CHECK_NEAR(frame.panel.x * 2 + frame.panel.w, width, 0.01);
        CHECK_NEAR(frame.panel.y * 2 + frame.panel.h, height, 0.01);
        CHECK(frame.fills[0].rect.w == width && frame.fills[0].rect.h == height);
        CHECK(frame.fills[0].color.a > 0.0f && frame.fills[0].color.a < 1.0f);
        for (size_t k = 1; k < frame.fill_count; k++) {
            CHECK(inside(frame.panel, frame.fills[k].rect));
            CHECK(grey(frame.fills[k].color) && frame.fills[k].color.a == 1.0f);
        }
        for (size_t k = 0; k < frame.line_count; k++) {
            CHECK(inside(frame.panel, box_of(&frame.lines[k])));
            CHECK(grey(frame.lines[k].color));
        }
        for (size_t k = 0; k < MOTECH_EXTRACT_WORDMARK_PARTS; k++) {
            CHECK(inside(frame.panel, frame.wordmark[k].dst));
        }
        check_lines_apart(&frame);
    }
}

static void shows_the_badge_at_the_top_right(void) {
    const MoTechInset inset = {0};
    const MoTechInsetView view = view_of(3);
    const MoTechInsetFrame frame = frame_of(&inset, &view);
    const MoTechExtractLine *label = line_of(&frame, "POWERED BY");
    const MoTechExtractLine *title = line_of(&frame, "Title");
    CHECK(label != nullptr && title != nullptr);
    if (label == nullptr || title == nullptr) {
        return;
    }
    MoTechRect box = box_of(label);
    MoTechRect mark = frame.wordmark[1].dst;
    CHECK(mark.x + mark.w > frame.panel.x + frame.panel.w * 0.95f);
    CHECK(mark.y < frame.panel.y + frame.panel.h * 0.1f);
    CHECK(box.x + box.w < mark.x);
    CHECK(box_of(title).x + box_of(title).w < box.x);
}

static void shows_the_release_at_the_top_left(void) {
    const MoTechInset inset = {0};
    const MoTechInsetView view = view_of(3);
    static const float shapes[][2] = {{1280.0f, 720.0f}, {720.0f, 1280.0f}};
    for (size_t i = 0; i < sizeof shapes / sizeof shapes[0]; i++) {
        static MoTechInsetFrame frame;
        CHECK_EQ(motech_inset_frame(&inset, &view, shapes[i][0], shapes[i][1], &frame), MOTECH_OK);
        const MoTechExtractLine *release = line_of(&frame, "1.4.2");
        const MoTechExtractLine *badge = line_of(&frame, "POWERED BY");
        const MoTechExtractLine *title = line_of(&frame, "Title");
        CHECK(release != nullptr && badge != nullptr && title != nullptr);
        if (release == nullptr || badge == nullptr || title == nullptr) {
            return;
        }
        CHECK_EQ(release->align, MOTECH_EXTRACT_ALIGN_LEFT);
        CHECK_NEAR(release->x, title->x, 1e-3);
        CHECK_NEAR(release->baseline_y, badge->baseline_y, 1e-3);
        CHECK_NEAR(release->size, badge->size, 1e-3);
        CHECK(release->baseline_y < title->baseline_y - title->size);
    }
}

/* The fill under a hit that is as wide as a label, or a count of zero. */
static size_t fills_in(const MoTechInsetFrame *frame, MoTechRect outer) {
    size_t found = 0;
    for (size_t i = 1; i < frame->fill_count; i++) {
        found += inside(outer, frame->fills[i].rect) ? 1 : 0;
    }
    return found;
}

static void draws_buttons_as_plain_text_with_a_line_under_the_focus(void) {
    const MoTechInset inset = {.focus = {MOTECH_INSET_BUTTON, 1}};
    const MoTechInsetView view = view_of(3);
    const MoTechInsetFrame frame = frame_of(&inset, &view);
    size_t buttons = 0;
    for (size_t i = 0; i < frame.hit_count; i++) {
        const MoTechInsetHit *hit = &frame.hits[i];
        if (hit->target.part != MOTECH_INSET_BUTTON) {
            continue;
        }
        buttons++;
        const MoTechExtractLine *label = line_of(&frame, view.buttons[hit->target.index]);
        CHECK(label != nullptr);
        if (label == nullptr) {
            return;
        }
        bool focused = hit->target.index == 1;
        /* no box and no outline: the focused label has one thin line, the others nothing */
        CHECK_EQ(fills_in(&frame, hit->rect), focused ? 1u : 0u);
        CHECK(focused ? label->color.r == 1.0f : label->color.r < 1.0f);
        CHECK(inside(hit->rect, box_of(label)));
        CHECK(hit->rect.w < box_of(label).w + 41.0f);
    }
    CHECK_EQ(buttons, view.button_count);
}

static void walks_the_rows_and_the_buttons(void) {
    MoTechInset inset = {0};
    const MoTechInsetView view = view_of(20);
    press(&inset, &view, MOTECH_INSET_UP, 1);
    check_target(inset.focus, MOTECH_INSET_NOTHING + 1, 0);
    press(&inset, &view, MOTECH_INSET_DOWN, 9);
    check_target(inset.focus, MOTECH_INSET_ROW, 9);
    CHECK_EQ(inset.first, 2u);
    press(&inset, &view, MOTECH_INSET_UP, 1);
    CHECK_EQ(inset.first, 2u);
    press(&inset, &view, MOTECH_INSET_LEFT, 1);
    check_target(inset.focus, MOTECH_INSET_ROW, 8);
    press(&inset, &view, MOTECH_INSET_PAGE_DOWN, 2);
    check_target(inset.focus, MOTECH_INSET_ROW, 19);
    CHECK_EQ(inset.first, 12u);
    press(&inset, &view, MOTECH_INSET_DOWN, 2);
    check_target(inset.focus, MOTECH_INSET_BUTTON, 0);
    press(&inset, &view, MOTECH_INSET_RIGHT, 5);
    check_target(inset.focus, MOTECH_INSET_BUTTON, 2);
    press(&inset, &view, MOTECH_INSET_LEFT, 1);
    check_target(inset.focus, MOTECH_INSET_BUTTON, 1);
    press(&inset, &view, MOTECH_INSET_UP, 1);
    check_target(inset.focus, MOTECH_INSET_ROW, 19);
    press(&inset, &view, MOTECH_INSET_PAGE_UP, 5);
    check_target(inset.focus, MOTECH_INSET_ROW, 0);
    CHECK_EQ(inset.first, 0u);
    press(&inset, &view, MOTECH_INSET_ACCEPT, 1);
    press(&inset, &view, MOTECH_INSET_BACK, 1);
    check_target(inset.focus, MOTECH_INSET_ROW, 0);
}

static void stands_on_a_button_when_the_list_is_empty(void) {
    MoTechInset inset = {0};
    const MoTechInsetView view = view_of(0);
    press(&inset, &view, MOTECH_INSET_UP, 2);
    check_target(inset.focus, MOTECH_INSET_BUTTON, 0);
    const MoTechInsetFrame frame = frame_of(&inset, &view);
    CHECK_EQ(frame.hit_count, 3u);
}

static void follows_a_list_that_grows_shorter(void) {
    MoTechInset inset = {.focus = {MOTECH_INSET_ROW, 19}, .first = 12};
    const MoTechInsetView view = view_of(4);
    const MoTechInsetFrame frame = frame_of(&inset, &view);
    CHECK_EQ(frame.hit_count, 7u);
    CHECK_EQ(inset.first, 12u);
    CHECK_EQ(motech_inset_settle(&inset, &view), MOTECH_OK);
    check_target(inset.focus, MOTECH_INSET_ROW, 3);
    CHECK_EQ(inset.first, 0u);
}

static void scrolls_with_a_wheel(void) {
    MoTechInset inset = {0};
    const MoTechInsetView view = view_of(20);
    CHECK_EQ(motech_inset_scroll(&inset, &view, 3), MOTECH_OK);
    CHECK_EQ(inset.first, 3u);
    check_target(inset.focus, MOTECH_INSET_ROW, 3);
    CHECK_EQ(motech_inset_scroll(&inset, &view, 1000), MOTECH_OK);
    CHECK_EQ(inset.first, 12u);
    CHECK_EQ(motech_inset_scroll(&inset, &view, -5), MOTECH_OK);
    CHECK_EQ(inset.first, 7u);
    check_target(inset.focus, MOTECH_INSET_ROW, 12);
    CHECK_EQ(motech_inset_scroll(&inset, &view, INT32_MIN), MOTECH_OK);
    CHECK_EQ(inset.first, 0u);
    const MoTechInsetView few = view_of(2);
    CHECK_EQ(motech_inset_scroll(&inset, &few, 4), MOTECH_OK);
    CHECK_EQ(inset.first, 0u);
}

static void finds_what_lies_under_a_pointer(void) {
    const MoTechInset inset = {.focus = {MOTECH_INSET_ROW, 12}, .first = 5};
    const MoTechInsetView view = view_of(20);
    const MoTechInsetFrame frame = frame_of(&inset, &view);
    CHECK_EQ(frame.hit_count, (size_t)MOTECH_INSET_MAX_HITS);
    for (size_t i = 0; i < frame.hit_count; i++) {
        MoTechRect r = frame.hits[i].rect;
        MoTechInsetTarget target = motech_inset_hit(&frame, r.x + r.w / 2, r.y + r.h / 2);
        bool row = i < MOTECH_INSET_MAX_ROWS;
        check_target(target, row ? MOTECH_INSET_ROW : MOTECH_INSET_BUTTON,
                     row ? i + 5 : i - MOTECH_INSET_MAX_ROWS);
    }
    check_target(motech_inset_hit(&frame, 1.0f, 1.0f), MOTECH_INSET_NOTHING, 0);
    check_target(motech_inset_hit(&frame, NAN, NAN), MOTECH_INSET_NOTHING, 0);
    check_target(motech_inset_hit(nullptr, 1.0f, 1.0f), MOTECH_INSET_NOTHING, 0);
}

static void cuts_a_text_that_is_too_wide(void) {
    static char path[2048];
    memset(path, 'w', sizeof path - 1);
    memcpy(path + sizeof path - 5, "/end", 5);
    const MoTechInset inset = {0};
    MoTechInsetView view = view_of(1);
    view.place = path;
    view.status = path;
    view.title = "na\xc3\xafve\n";
    const MoTechInsetFrame frame = frame_of(&inset, &view);
    CHECK(line_of(&frame, "na?ve?") != nullptr);
    size_t starts = 0;
    size_t ends = 0;
    for (size_t i = 0; i < frame.line_count; i++) {
        const char *text = frame.lines[i].text;
        size_t length = strlen(text);
        starts += strncmp(text, "...w", 4) == 0 ? 1 : 0;
        ends += length > 4 && strcmp(text + length - 4, "w...") == 0 ? 1 : 0;
        CHECK(inside(frame.panel, box_of(&frame.lines[i])));
    }
    CHECK(starts == 1 && ends == 1); /* a path keeps its end */
}

static void refuses_a_broken_view(void) {
    static MoTechInsetFrame frame;
    MoTechInset inset = {0};
    const MoTechInsetView sound = view_of(3);
    MoTechInsetView bad[8] = {sound, sound, sound, sound, sound, sound, sound, sound};
    bad[6].release = nullptr;
    bad[7].release = "";
    bad[0].title = nullptr;
    bad[1].row = nullptr;
    bad[2].button_count = 0;
    bad[3].button_count = MOTECH_INSET_MAX_BUTTONS + 1;
    bad[4].buttons[1] = nullptr;
    bad[5].fraction = NAN;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_inset_frame(&inset, &bad[i], W, H, &frame), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_inset_move(&inset, &bad[i], MOTECH_INSET_DOWN), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_inset_scroll(&inset, &bad[i], 1), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_inset_frame(&inset, &sound, 0.0f, H, &frame), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_inset_frame(&inset, &sound, W, INFINITY, &frame), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_inset_frame(nullptr, &sound, W, H, &frame), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_inset_frame(&inset, nullptr, W, H, &frame), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_inset_frame(&inset, &sound, W, H, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_inset_focus(&inset, &sound, (MoTechInsetTarget){MOTECH_INSET_ROW, 3}),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_inset_focus(&inset, &sound, (MoTechInsetTarget){0}), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_inset_focus(&inset, &sound, (MoTechInsetTarget){MOTECH_INSET_BUTTON, 2}),
             MOTECH_OK);
    check_target(inset.focus, MOTECH_INSET_BUTTON, 2);
}

int main(void) {
    test_begin();
    keeps_everything_in_the_panel_on_every_surface();
    keeps_wide_texts_apart();
    shows_the_badge_at_the_top_right();
    shows_the_release_at_the_top_left();
    draws_buttons_as_plain_text_with_a_line_under_the_focus();
    walks_the_rows_and_the_buttons();
    stands_on_a_button_when_the_list_is_empty();
    follows_a_list_that_grows_shorter();
    scrolls_with_a_wheel();
    finds_what_lies_under_a_pointer();
    cuts_a_text_that_is_too_wide();
    refuses_a_broken_view();
    return test_finish();
}
