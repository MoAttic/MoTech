#include <math.h>

#include "check.h"
#include "motech/extract_screen.h"
#include "motech/wordmark.h"

constexpr float W = 1280.0f;
constexpr float H = 720.0f;

constexpr size_t SLOTS = 3;

static int g_whooshes;

static void count_whoosh(void *user) {
    int *count = user;
    (*count)++;
}

static const MoTechExtractTheme k_theme = {
    .font = 7u,
};

static const MoTechExtractSummary k_summary = {
    .assets = 318u,
    .bytes = 48200000u,
    .seconds = 1.9,
};

static MoTechExtractScreen fresh(void) {
    MoTechExtractScreen screen = {0};
    g_whooshes = 0;
    CHECK_EQ(motech_extract_screen_init(&screen, SLOTS,
                                        (MoTechExtractSounds){count_whoosh, &g_whooshes}),
             MOTECH_OK);
    return screen;
}

static void to_roms(MoTechExtractScreen *screen) {
    CHECK_EQ(motech_extract_screen_fonts_ready(screen, &k_theme), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_advance(screen, MOTECH_EXTRACT_PAUSE_SECONDS), MOTECH_OK);
}

static MoTechExtractFrame frame_of(const MoTechExtractScreen *screen) {
    MoTechExtractFrame frame = {0};
    CHECK_EQ(motech_extract_screen_frame(screen, W, H, &frame), MOTECH_OK);
    return frame;
}

static bool shows(const MoTechExtractFrame *frame, const char *text) {
    for (size_t i = 0; i < frame->line_count; i++) {
        if (test_same_text(frame->lines[i].text, text)) {
            return true;
        }
    }
    return false;
}

static bool grey(MoTechExtractColor c) {
    return c.r == c.g && c.g == c.b;
}

static void check_monochrome(const MoTechExtractFrame *frame) {
    CHECK(grey(frame->background) && grey(frame->track_color) && grey(frame->fill_color));
    for (size_t i = 0; i < frame->line_count; i++) {
        CHECK(grey(frame->lines[i].color));
    }
    for (size_t i = 0; i < MOTECH_EXTRACT_WORDMARK_PARTS; i++) {
        CHECK(grey(frame->wordmark[i].color));
    }
}

static void refuses_a_missing_sound_and_an_unset_screen(void) {
    MoTechExtractScreen screen = {0};
    MoTechExtractFrame frame = {0};
    const MoTechExtractSounds sounds = {count_whoosh, &g_whooshes};
    CHECK_EQ(motech_extract_screen_init(&screen, 1, (MoTechExtractSounds){0}),
             MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_extract_screen_init(&screen, 0, sounds), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_init(&screen, MOTECH_EXTRACT_MAX_ROMS + 1, sounds),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_advance(&screen, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_frame(&screen, W, H, &frame), MOTECH_ERR_INVALID);
    CHECK(!motech_extract_screen_press(&screen));
}

static void starts_black_with_a_white_bar_and_no_line(void) {
    MoTechExtractScreen screen = fresh();
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_EQ(frame.background.r + frame.background.g + frame.background.b, 0.0f);
    CHECK_EQ(frame.font, MOTECH_EXTRACT_BUILTIN_FONT);
    CHECK_EQ(frame.fill_color.r + frame.fill_color.g + frame.fill_color.b, 3.0f);
    CHECK_EQ(frame.line_count, 0u);
}

static void swaps_the_font_after_the_pause(void) {
    MoTechExtractScreen screen = fresh();
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "early"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_fonts_ready(&screen, &k_theme), MOTECH_OK);
    for (int i = 0; i < 999; i++) {
        CHECK_EQ(motech_extract_screen_advance(&screen, 0.0005), MOTECH_OK);
    }
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_EQ(screen.phase, MOTECH_EXTRACT_PAUSE);
    CHECK_EQ(frame.font, MOTECH_EXTRACT_BUILTIN_FONT);
    CHECK(shows(&frame, "Extracting early..."));
    CHECK_EQ(motech_extract_screen_advance(&screen, 0.0005), MOTECH_OK);
    frame = frame_of(&screen);
    CHECK_EQ(screen.phase, MOTECH_EXTRACT_ROMS);
    CHECK_EQ(frame.font, 7u);
    CHECK_EQ(frame.fill_color.r + frame.fill_color.g + frame.fill_color.b, 3.0f);
    for (size_t i = 0; i < frame.line_count; i++) {
        CHECK(strstr(frame.lines[i].text, "font") == nullptr);
    }
}

static void writes_plain_lines_under_the_bar(void) {
    MoTechExtractScreen screen = fresh();
    MoTechExtractProgress p = {MOTECH_EXTRACT_READING, "fonts/sans.sdf", 2, 6, 0.0, 0.25f};
    CHECK_EQ(motech_extract_screen_progress(&screen, &p), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK(shows(&frame, "Reading fonts/sans.sdf  (2 / 6)"));
    CHECK_NEAR(frame.fill.w, frame.track.w * 0.25f, 1e-3);
    p = (MoTechExtractProgress){MOTECH_EXTRACT_UNPACKING, "a.bin", 184, 412, 0.0, 0.4f};
    CHECK_EQ(motech_extract_screen_progress(&screen, &p), MOTECH_OK);
    frame = frame_of(&screen);
    CHECK(shows(&frame, "Unpacking a.bin  (184 / 412)"));
    p = (MoTechExtractProgress){MOTECH_EXTRACT_WRITING, "sfx.pak", 0, 0, 24.6, 0.5f};
    CHECK_EQ(motech_extract_screen_progress(&screen, &p), MOTECH_OK);
    frame = frame_of(&screen);
    CHECK(shows(&frame, "Writing sfx.pak  24.6 MB/s"));
    p = (MoTechExtractProgress){MOTECH_EXTRACT_CHECKING, "p.mdl", 96, 140, 0.0, 0.6f};
    CHECK_EQ(motech_extract_screen_progress(&screen, &p), MOTECH_OK);
    frame = frame_of(&screen);
    CHECK(shows(&frame, "Checking p.mdl  (96 / 140)"));
    p = (MoTechExtractProgress){MOTECH_EXTRACT_INDEXING, nullptr, 3, 4, 0.0, 0.9f};
    CHECK_EQ(motech_extract_screen_progress(&screen, &p), MOTECH_OK);
    frame = frame_of(&screen);
    CHECK(shows(&frame, "Building index  (3 / 4)"));
}

static void refuses_a_report_with_wrong_fields(void) {
    MoTechExtractScreen screen = fresh();
    const MoTechExtractProgress bad[] = {
        {MOTECH_EXTRACT_READING, nullptr, 1, 2, 0.0, 0.0f},
        {MOTECH_EXTRACT_READING, "a", 3, 2, 0.0, 0.0f},
        {MOTECH_EXTRACT_READING, "a", 1, 2, 5.0, 0.0f},
        {MOTECH_EXTRACT_WRITING, "a", 1, 2, 5.0, 0.0f},
        {MOTECH_EXTRACT_INDEXING, "a", 1, 2, 0.0, 0.0f},
        {MOTECH_EXTRACT_READING, "a", 1, 2, 0.0, NAN},
        {MOTECH_EXTRACT_ACTIVITY_COUNT, "a", 1, 2, 0.0, 0.0f},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_extract_screen_progress(&screen, &bad[i]), MOTECH_ERR_INVALID);
    }
    CHECK_STR(screen.status, "");
}

static void centers_each_rom_in_the_slot_it_keeps(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "USA"), MOTECH_OK);
    MoTechExtractFrame one = frame_of(&screen);
    CHECK_EQ(one.line_count, 1u);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "EUR"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "NOE"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "over"), MOTECH_ERR_FULL);
    MoTechExtractFrame all = frame_of(&screen);
    CHECK_STR(all.lines[0].text, "Extracting USA...");
    CHECK_STR(all.lines[2].text, "Extracting NOE...");
    CHECK_EQ(all.lines[0].baseline_y, one.lines[0].baseline_y);
    CHECK_EQ(all.lines[0].baseline_y, 184.0f);
    CHECK_EQ(all.lines[2].baseline_y, 300.0f);
    for (size_t i = 0; i < all.line_count; i++) {
        CHECK(all.lines[i].centered);
        CHECK_EQ(all.lines[i].x, W / 2.0f);
    }
    CHECK_NEAR(all.lines[1].color.r, 150.0f / 255.0f, 1e-6);
    CHECK_EQ(all.lines[2].color.r, 1.0f);
}

static void keeps_a_full_list_between_the_wordmark_and_the_bar(void) {
    MoTechExtractScreen screen = {0};
    CHECK_EQ(motech_extract_screen_init(&screen, MOTECH_EXTRACT_MAX_ROMS,
                                        (MoTechExtractSounds){count_whoosh, &g_whooshes}),
             MOTECH_OK);
    to_roms(&screen);
    while (screen.rom_count < MOTECH_EXTRACT_MAX_ROMS) {
        CHECK_EQ(motech_extract_screen_add_rom(&screen, "more"), MOTECH_OK);
    }
    MoTechExtractFrame full = frame_of(&screen);
    CHECK_EQ(full.line_count, (size_t)MOTECH_EXTRACT_MAX_ROMS);
    CHECK(full.lines[0].baseline_y - full.lines[0].size >
          full.wordmark[1].dst.y + full.wordmark[1].dst.h);
    CHECK(full.lines[MOTECH_EXTRACT_MAX_ROMS - 1].baseline_y < full.track.y);
}

static void completes_then_dismisses_with_one_whoosh(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_complete(&screen, &k_summary), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "USA"), MOTECH_OK);
    CHECK(!motech_extract_screen_press(&screen));
    CHECK_EQ(g_whooshes, 0);
    CHECK_EQ(motech_extract_screen_complete(&screen, &k_summary), MOTECH_OK);
    MoTechExtractFrame done = frame_of(&screen);
    CHECK(shows(&done, "Complete. 318 assets, 48.2 MB, 1.9 s"));
    CHECK(shows(&done, "Press any button"));
    CHECK_EQ(done.fill.w, done.track.w);
    check_monochrome(&done);
    CHECK(motech_extract_screen_press(&screen));
    CHECK_EQ(screen.phase, MOTECH_EXTRACT_DISMISSED);
    CHECK(!motech_extract_screen_press(&screen));
    CHECK_EQ(g_whooshes, 1);
    MoTechExtractFrame gone = frame_of(&screen);
    CHECK_EQ(gone.line_count, 0u);
    CHECK_EQ(gone.track.w + gone.fill.w, 0.0f);
    CHECK_EQ(gone.wordmark[0].color.a + gone.wordmark[1].color.a, 0.0f);
}

static void draws_a_large_bar_and_large_text(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "USA"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_complete(&screen, &k_summary), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_EQ(frame.track.w, 960.0f);
    CHECK_EQ(frame.track.h, 36.0f);
    CHECK_EQ(frame.line_count, 3u);
    CHECK_EQ(frame.lines[0].size, 40.0f);
    CHECK_EQ(frame.lines[1].size, 38.0f);
    CHECK_EQ(frame.lines[2].size, 54.0f);
    CHECK(frame.lines[1].centered && frame.lines[2].centered);
}

static void shows_capitals_for_a_capitals_only_font(void) {
    MoTechExtractScreen screen = fresh();
    MoTechExtractTheme theme = k_theme;
    theme.capitals_only = true;
    CHECK_EQ(motech_extract_screen_fonts_ready(&screen, &theme), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_advance(&screen, 1.0), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "usa"), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_STR(frame.lines[0].text, "EXTRACTING USA...");
}

static void keeps_the_wordmark_top_right_of_any_shape(void) {
    MoTechExtractScreen screen = fresh();
    const float shapes[][2] = {{1280, 720}, {2560, 720}, {720, 1280}, {640, 480}};
    for (size_t i = 0; i < sizeof shapes / sizeof shapes[0]; i++) {
        MoTechExtractFrame frame = {0};
        CHECK_EQ(motech_extract_screen_frame(&screen, shapes[i][0], shapes[i][1], &frame),
                 MOTECH_OK);
        MoTechRect m = frame.wordmark[0].dst;
        MoTechRect rest = frame.wordmark[1].dst;
        CHECK(rest.x + rest.w < shapes[i][0] && rest.y > 0.0f);
        CHECK(rest.y + rest.h < shapes[i][1] / 4.0f);
        CHECK(m.x > shapes[i][0] / 2.0f);
        CHECK_NEAR(m.x + m.w, rest.x, 1e-3);
        CHECK_NEAR((m.w + rest.w) / m.h,
                   (float)MOTECH_WORDMARK_ATLAS_W / (float)MOTECH_WORDMARK_ATLAS_H, 1e-3);
        CHECK(frame.wordmark[0].color.r < frame.wordmark[1].color.r);
        CHECK(frame.wordmark[1].color.a < 1.0f);
    }
    CHECK(motech_wordmark_atlas()[0] < 128);
}

int main(void) {
    test_begin();
    refuses_a_missing_sound_and_an_unset_screen();
    starts_black_with_a_white_bar_and_no_line();
    swaps_the_font_after_the_pause();
    writes_plain_lines_under_the_bar();
    refuses_a_report_with_wrong_fields();
    centers_each_rom_in_the_slot_it_keeps();
    keeps_a_full_list_between_the_wordmark_and_the_bar();
    completes_then_dismisses_with_one_whoosh();
    draws_a_large_bar_and_large_text();
    shows_capitals_for_a_capitals_only_font();
    keeps_the_wordmark_top_right_of_any_shape();
    return test_finish();
}
