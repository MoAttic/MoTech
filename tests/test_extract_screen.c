#include <math.h>

#include "check.h"
#include "motech/extract_screen.h"
#include "motech/wordmark.h"

constexpr float W = 1280.0f;
constexpr float H = 720.0f;

static int g_whooshes;

static void count_whoosh(void *user) {
    int *count = user;
    (*count)++;
}

static const MoTechExtractTheme k_theme = {
    .font = 7u,
    .accent = {1.0f, 0.7f, 0.25f, 1.0f},
};

static const MoTechExtractSummary k_summary = {
    .assets = 318u,
    .bytes = 48200000u,
    .seconds = 1.9,
};

static MoTechExtractScreen fresh(void) {
    MoTechExtractScreen screen = {0};
    g_whooshes = 0;
    CHECK_EQ(motech_extract_screen_init(&screen,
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

static void refuses_a_missing_sound_and_an_unset_screen(void) {
    MoTechExtractScreen screen = {0};
    MoTechExtractFrame frame = {0};
    CHECK_EQ(motech_extract_screen_init(&screen, (MoTechExtractSounds){0}), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_extract_screen_advance(&screen, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_frame(&screen, W, H, &frame), MOTECH_ERR_INVALID);
    CHECK(!motech_extract_screen_press(&screen));
}

static void starts_black_with_a_white_bar_and_the_font_step(void) {
    MoTechExtractScreen screen = fresh();
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_EQ(frame.background.r + frame.background.g + frame.background.b, 0.0f);
    CHECK_EQ(frame.font, MOTECH_EXTRACT_BUILTIN_FONT);
    CHECK_EQ(frame.fill_color.r + frame.fill_color.g + frame.fill_color.b, 3.0f);
    CHECK_EQ(frame.line_count, 1u);
    CHECK_STR(frame.lines[0].text, "Finding font assets...");
    CHECK_EQ(frame.mark_count, 0u);
}

static void swaps_font_and_bar_together_after_the_pause(void) {
    MoTechExtractScreen screen = fresh();
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "early"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_fonts_ready(&screen, &k_theme), MOTECH_OK);
    for (int i = 0; i < 999; i++) {
        CHECK_EQ(motech_extract_screen_advance(&screen, 0.0005), MOTECH_OK);
    }
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_EQ(screen.phase, MOTECH_EXTRACT_PAUSE);
    CHECK_EQ(frame.font, MOTECH_EXTRACT_BUILTIN_FONT);
    CHECK_EQ(frame.fill_color.b, 1.0f);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "early"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_advance(&screen, 0.0005), MOTECH_OK);
    frame = frame_of(&screen);
    CHECK_EQ(screen.phase, MOTECH_EXTRACT_ROMS);
    CHECK_EQ(frame.font, 7u);
    CHECK_EQ(frame.fill_color.b, 0.25f);
    for (size_t i = 0; i < frame.line_count; i++) {
        CHECK(strstr(frame.lines[i].text, "found") == nullptr);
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

static void appends_roms_and_keeps_every_row(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "USA"), MOTECH_OK);
    MoTechExtractFrame one = frame_of(&screen);
    CHECK_EQ(one.line_count, 2u);
    CHECK_EQ(one.mark_count, 1u);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "EUR"), MOTECH_OK);
    MoTechExtractFrame two = frame_of(&screen);
    CHECK_EQ(two.mark_count, 2u);
    CHECK_STR(two.lines[1].text, "Extracting USA...");
    CHECK_STR(two.lines[2].text, "Extracting EUR...");
    CHECK_EQ(two.lines[1].baseline_y, one.lines[1].baseline_y);
    CHECK(two.lines[2].color.r > two.lines[1].color.r);
    while (screen.rom_count < MOTECH_EXTRACT_MAX_ROMS) {
        CHECK_EQ(motech_extract_screen_add_rom(&screen, "more"), MOTECH_OK);
    }
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "over"), MOTECH_ERR_FULL);
    MoTechExtractFrame full = frame_of(&screen);
    CHECK_EQ(full.line_count, (size_t)MOTECH_EXTRACT_MAX_ROMS + 1);
    CHECK_STR(full.lines[1].text, "Extracting USA...");
    CHECK(full.lines[MOTECH_EXTRACT_MAX_ROMS].baseline_y < full.track.y);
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
    CHECK_EQ(done.mark_count, 2u);
    CHECK_EQ(done.fill.w, done.track.w);
    CHECK(motech_extract_screen_press(&screen));
    CHECK(!motech_extract_screen_press(&screen));
    CHECK_EQ(g_whooshes, 1);
    CHECK_EQ(motech_extract_screen_advance(&screen, MOTECH_EXTRACT_DISMISS_SECONDS / 2.0),
             MOTECH_OK);
    MoTechExtractFrame half = frame_of(&screen);
    CHECK_EQ(screen.phase, MOTECH_EXTRACT_DISMISSING);
    CHECK(half.track.x < done.track.x);
    CHECK_NEAR(half.fill_color.a, 0.5f, 1e-3);
    CHECK_EQ(motech_extract_screen_advance(&screen, MOTECH_EXTRACT_DISMISS_SECONDS), MOTECH_OK);
    MoTechExtractFrame gone = frame_of(&screen);
    CHECK_EQ(screen.phase, MOTECH_EXTRACT_DISMISSED);
    CHECK_EQ(gone.fill_color.a, 0.0f);
    CHECK_EQ(gone.wordmark[1].color.a, 0.0f);
}

static void shows_capitals_for_a_capitals_only_font(void) {
    MoTechExtractScreen screen = fresh();
    MoTechExtractTheme theme = k_theme;
    theme.capitals_only = true;
    CHECK_EQ(motech_extract_screen_fonts_ready(&screen, &theme), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_advance(&screen, 1.0), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_STR(frame.lines[0].text, "FINDING FONT ASSETS...");
}

static void keeps_the_wordmark_in_the_corner_of_any_shape(void) {
    MoTechExtractScreen screen = fresh();
    const float shapes[][2] = {{1280, 720}, {2560, 720}, {720, 1280}, {640, 480}};
    for (size_t i = 0; i < sizeof shapes / sizeof shapes[0]; i++) {
        MoTechExtractFrame frame = {0};
        CHECK_EQ(motech_extract_screen_frame(&screen, shapes[i][0], shapes[i][1], &frame),
                 MOTECH_OK);
        MoTechRect m = frame.wordmark[0].dst;
        MoTechRect rest = frame.wordmark[1].dst;
        CHECK(rest.x + rest.w < shapes[i][0] && rest.y + rest.h < shapes[i][1]);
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
    starts_black_with_a_white_bar_and_the_font_step();
    swaps_font_and_bar_together_after_the_pause();
    writes_plain_lines_under_the_bar();
    refuses_a_report_with_wrong_fields();
    appends_roms_and_keeps_every_row();
    completes_then_dismisses_with_one_whoosh();
    shows_capitals_for_a_capitals_only_font();
    keeps_the_wordmark_in_the_corner_of_any_shape();
    return test_finish();
}
