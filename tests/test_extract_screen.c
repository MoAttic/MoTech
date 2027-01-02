#include <math.h>

#include "check.h"
#include "fortified_memchr.h"
#include "motech/extract_packs.h"
#include "motech/extract_screen.h"
#include "motech/wordmark.h"

constexpr float W = 1280.0f;
constexpr float H = 720.0f;

constexpr size_t SLOTS = 3;

static const char k_release[] = "1.4.2";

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
    CHECK_EQ(motech_extract_screen_init(
                 &screen, SLOTS, (MoTechExtractSounds){count_whoosh, &g_whooshes}, k_release),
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
    CHECK_EQ(motech_extract_screen_init(&screen, 1, (MoTechExtractSounds){0}, k_release),
             MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_extract_screen_init(&screen, 0, sounds, k_release), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_init(&screen, MOTECH_EXTRACT_MAX_ROMS + 1, sounds, k_release),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_advance(&screen, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_frame(&screen, W, H, &frame), MOTECH_ERR_INVALID);
    CHECK(!motech_extract_screen_press(&screen));
}

static void refuses_a_missing_release(void) {
    MoTechExtractScreen screen = {0};
    const MoTechExtractSounds sounds = {count_whoosh, &g_whooshes};
    static const char long_release[] = "1.2.3-abcdefghijklmnopqrstuvwxyz";
    const char *const bad[] = {nullptr, "", "1.0\n", long_release};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(!motech_release_valid(bad[i]));
        CHECK_EQ(motech_extract_screen_init(&screen, 1, sounds, bad[i]), MOTECH_ERR_CONTRACT);
    }
    CHECK_EQ(screen.phase, MOTECH_EXTRACT_UNSET);
}

/* The object ends at the NUL, far below the cap, so a read of the whole cap runs past it. */
static void takes_a_release_in_a_buffer_of_its_own_size(void) {
    const MoTechExtractSounds sounds = {count_whoosh, &g_whooshes};
    const char on_stack[6] = "1.1.0";
    char *on_heap = malloc(sizeof on_stack);
    CHECK(on_heap != nullptr);
    if (on_heap == nullptr) {
        return;
    }
    memcpy(on_heap, on_stack, sizeof on_stack);
    const char *const releases[] = {on_stack, on_heap};
    for (size_t i = 0; i < sizeof releases / sizeof releases[0]; i++) {
        MoTechExtractScreen screen = {0};
        test_bound(releases[i], sizeof on_stack);
        CHECK(motech_release_valid(releases[i]));
        CHECK_EQ(motech_extract_screen_init(&screen, 1, sounds, releases[i]), MOTECH_OK);
        CHECK_STR(screen.release, "1.1.0");
        test_unbound();
    }
    free(on_heap);
}

static void shows_the_release_opposite_the_badge(void) {
    MoTechExtractScreen screen = fresh();
    static const float shapes[][2] = {{1280, 720}, {720, 1280}, {2560, 720}};
    for (size_t i = 0; i < sizeof shapes / sizeof shapes[0]; i++) {
        MoTechExtractFrame frame = {0};
        CHECK_EQ(motech_extract_screen_frame(&screen, shapes[i][0], shapes[i][1], &frame),
                 MOTECH_OK);
        CHECK_EQ(frame.line_count, 2u);
        const MoTechExtractLine *badge = &frame.lines[0];
        const MoTechExtractLine *release = &frame.lines[1];
        CHECK_STR(release->text, k_release);
        CHECK_EQ(release->align, MOTECH_EXTRACT_ALIGN_LEFT);
        CHECK_NEAR(release->x, 40.0f, 1e-3);
        CHECK(release->baseline_y == badge->baseline_y && release->size == badge->size);
        CHECK(release->color.r == badge->color.r && release->color.r == release->color.b);
        CHECK(release->x < badge->x);
    }
}

static void starts_black_with_a_white_bar_and_no_line(void) {
    MoTechExtractScreen screen = fresh();
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_EQ(frame.background.r + frame.background.g + frame.background.b, 0.0f);
    CHECK_EQ(frame.font, MOTECH_EXTRACT_BUILTIN_FONT);
    CHECK_EQ(frame.fill_color.r + frame.fill_color.g + frame.fill_color.b, 3.0f);
    CHECK_EQ(frame.line_count, 2u);
    CHECK_STR(frame.lines[0].text, "POWERED BY");
    CHECK_STR(frame.lines[1].text, k_release);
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

static void check_same_box(MoTechRect a, MoTechRect b) {
    CHECK_EQ(a.x, b.x);
    CHECK_EQ(a.y, b.y);
    CHECK_EQ(a.w, b.w);
    CHECK_EQ(a.h, b.h);
}

static void check_same_color(MoTechExtractColor a, MoTechExtractColor b) {
    CHECK_EQ(a.r, b.r);
    CHECK_EQ(a.g, b.g);
    CHECK_EQ(a.b, b.b);
    CHECK_EQ(a.a, b.a);
}

/* Everything of two frames but their font and the letters of their lines. */
static void check_same_geometry(const MoTechExtractFrame *a, const MoTechExtractFrame *b) {
    check_same_box(a->track, b->track);
    check_same_box(a->fill, b->fill);
    check_same_color(a->track_color, b->track_color);
    check_same_color(a->fill_color, b->fill_color);
    for (size_t i = 0; i < MOTECH_EXTRACT_WORDMARK_PARTS; i++) {
        check_same_box(a->wordmark[i].dst, b->wordmark[i].dst);
        CHECK_EQ(a->wordmark[i].u0, b->wordmark[i].u0);
        CHECK_EQ(a->wordmark[i].v0, b->wordmark[i].v0);
        CHECK_EQ(a->wordmark[i].u1, b->wordmark[i].u1);
        CHECK_EQ(a->wordmark[i].v1, b->wordmark[i].v1);
        check_same_color(a->wordmark[i].color, b->wordmark[i].color);
    }
    CHECK_EQ(a->line_count, b->line_count);
    for (size_t i = 0; i < a->line_count && i < b->line_count; i++) {
        CHECK_EQ(a->lines[i].x, b->lines[i].x);
        CHECK_EQ(a->lines[i].baseline_y, b->lines[i].baseline_y);
        CHECK_EQ(a->lines[i].size, b->lines[i].size);
        CHECK_EQ(a->lines[i].align, b->lines[i].align);
        CHECK_EQ(a->lines[i].checked, b->lines[i].checked);
        check_same_color(a->lines[i].color, b->lines[i].color);
    }
}

static void swaps_the_font_in_place(void) {
    const MoTechExtractTheme themes[] = {k_theme, {.font = 7u, .capitals_only = true}};
    for (size_t t = 0; t < sizeof themes / sizeof themes[0]; t++) {
        MoTechExtractScreen screen = fresh();
        CHECK_EQ(motech_extract_screen_add_rom(&screen, "early"), MOTECH_OK);
        MoTechExtractProgress p = {MOTECH_EXTRACT_READING, "fonts/sans.sdf", 2, 6, 0.0, 0.25f};
        CHECK_EQ(motech_extract_screen_progress(&screen, &p), MOTECH_OK);
        CHECK_EQ(screen.phase, MOTECH_EXTRACT_FONTS);
        const MoTechExtractFrame fonts = frame_of(&screen);
        CHECK_EQ(fonts.line_count, 4u);

        CHECK_EQ(motech_extract_screen_fonts_ready(&screen, &themes[t]), MOTECH_OK);
        CHECK_EQ(screen.phase, MOTECH_EXTRACT_PAUSE);
        const MoTechExtractFrame pause = frame_of(&screen);
        CHECK_EQ(pause.font, MOTECH_EXTRACT_BUILTIN_FONT);
        check_same_geometry(&fonts, &pause);

        CHECK_EQ(motech_extract_screen_advance(&screen, MOTECH_EXTRACT_PAUSE_SECONDS), MOTECH_OK);
        CHECK_EQ(screen.phase, MOTECH_EXTRACT_ROMS);
        const MoTechExtractFrame roms = frame_of(&screen);
        CHECK_EQ(roms.font, 7u);
        check_same_geometry(&fonts, &roms);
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
    const MoTechExtractProgress *const bad[] = {
        &(const MoTechExtractProgress){MOTECH_EXTRACT_READING, nullptr, 1, 2, 0.0, 0.0f},
        &(const MoTechExtractProgress){MOTECH_EXTRACT_READING, "a", 3, 2, 0.0, 0.0f},
        &(const MoTechExtractProgress){MOTECH_EXTRACT_READING, "a", 1, 2, 5.0, 0.0f},
        &(const MoTechExtractProgress){MOTECH_EXTRACT_WRITING, "a", 1, 2, 5.0, 0.0f},
        &(const MoTechExtractProgress){MOTECH_EXTRACT_INDEXING, "a", 1, 2, 0.0, 0.0f},
        &(const MoTechExtractProgress){MOTECH_EXTRACT_READING, "a", 1, 2, 0.0, NAN},
        &(const MoTechExtractProgress){MOTECH_EXTRACT_ACTIVITY_COUNT, "a", 1, 2, 0.0, 0.0f},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_extract_screen_progress(&screen, bad[i]), MOTECH_ERR_INVALID);
    }
    CHECK_STR(screen.status, "");
}

static void centers_each_rom_in_the_slot_it_keeps(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "USA"), MOTECH_OK);
    MoTechExtractFrame one = frame_of(&screen);
    CHECK_EQ(one.line_count, 3u);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "EUR"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "NOE"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "over"), MOTECH_ERR_FULL);
    MoTechExtractFrame all = frame_of(&screen);
    CHECK_STR(one.lines[0].text, "Extracting USA...");
    CHECK(!one.lines[0].checked);
    CHECK_STR(all.lines[0].text, "Extracting USA");
    CHECK_STR(all.lines[1].text, "Extracting EUR");
    CHECK_STR(all.lines[2].text, "Extracting NOE...");
    CHECK(all.lines[0].checked && all.lines[1].checked);
    CHECK(!all.lines[2].checked);
    CHECK_EQ(all.lines[0].baseline_y, one.lines[0].baseline_y);
    CHECK_EQ(all.lines[0].baseline_y, 184.0f);
    CHECK_EQ(all.lines[2].baseline_y, 300.0f);
    for (size_t i = 0; i < screen.rom_count; i++) {
        CHECK_EQ(all.lines[i].align, MOTECH_EXTRACT_ALIGN_CENTER);
        CHECK_EQ(all.lines[i].x, W / 2.0f);
    }
    CHECK_NEAR(all.lines[1].color.r, 150.0f / 255.0f, 1e-6);
    CHECK_EQ(all.lines[2].color.r, 1.0f);
}

static void keeps_a_full_list_between_the_wordmark_and_the_bar(void) {
    MoTechExtractScreen screen = {0};
    CHECK_EQ(motech_extract_screen_init(&screen, MOTECH_EXTRACT_MAX_ROMS,
                                        (MoTechExtractSounds){count_whoosh, &g_whooshes},
                                        k_release),
             MOTECH_OK);
    to_roms(&screen);
    while (screen.rom_count < MOTECH_EXTRACT_MAX_ROMS) {
        CHECK_EQ(motech_extract_screen_add_rom(&screen, "more"), MOTECH_OK);
    }
    MoTechExtractFrame full = frame_of(&screen);
    CHECK_EQ(full.line_count, (size_t)MOTECH_EXTRACT_MAX_ROMS + 2);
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
    CHECK_STR(done.lines[0].text, "Extracting USA");
    CHECK(done.lines[0].checked);
    for (size_t i = 1; i < done.line_count; i++) {
        CHECK(!done.lines[i].checked);
    }
    CHECK(shows(&done, "Complete. 318 assets, 48.2 MB, 1.9 s"));
    CHECK(shows(&done, "Press any button"));
    CHECK_EQ(done.fill.w, done.track.w);
    check_monochrome(&done);
    CHECK_EQ(motech_extract_screen_press(&screen), MOTECH_EXTRACT_PRESS_CONTINUE);
    CHECK_EQ(screen.phase, MOTECH_EXTRACT_DISMISSED);
    CHECK(!motech_extract_screen_press(&screen));
    CHECK_EQ(g_whooshes, 1);
    MoTechExtractFrame gone = frame_of(&screen);
    CHECK_EQ(gone.line_count, 0u);
    CHECK_EQ(gone.track.w + gone.fill.w, 0.0f);
    CHECK_EQ(gone.wordmark[0].color.a + gone.wordmark[1].color.a, 0.0f);
}

static MoTechExtractScreen finished(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "USA"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_complete(&screen, &k_summary), MOTECH_OK);
    return screen;
}

static void lays_out_the_design_surface(void) {
    MoTechExtractScreen screen = finished();
    MoTechExtractFrame frame = frame_of(&screen);
    check_same_box(frame.track, (MoTechRect){40.0f, 636.0f, 1200.0f, 14.0f});
    CHECK_EQ(frame.line_count, 5u);
    CHECK_STR(frame.lines[4].text, k_release);
    CHECK_EQ(frame.lines[0].size, 40.0f);
    CHECK_STR(frame.lines[1].text, "Complete. 318 assets, 48.2 MB, 1.9 s");
    CHECK_EQ(frame.lines[1].size, 18.0f);
    CHECK_EQ(frame.lines[1].baseline_y, 682.0f);
    CHECK_STR(frame.lines[2].text, "Press any button");
    CHECK_EQ(frame.lines[2].size, 48.0f);
    CHECK_EQ(frame.lines[2].x, W / 2.0f);
    CHECK_EQ(frame.lines[2].baseline_y, 372.0f);
    CHECK_STR(frame.lines[3].text, "POWERED BY");
    CHECK_EQ(frame.lines[3].size, 15.0f);
    CHECK(frame.lines[3].x < frame.wordmark[0].dst.x);
    CHECK_NEAR(frame.lines[3].baseline_y, 81.0f, 1e-3);
}

static void spans_the_bottom_and_centers_the_prompt_on_any_shape(void) {
    MoTechExtractScreen screen = finished();
    const float shapes[][2] = {{1280, 720}, {2560, 720}, {720, 1280}, {640, 480}};
    for (size_t i = 0; i < sizeof shapes / sizeof shapes[0]; i++) {
        float width = shapes[i][0];
        float height = shapes[i][1];
        bool tall = height > width;
        float scale = fminf(width / (tall ? H : W), height / (tall ? W : H));
        MoTechExtractFrame frame = {0};
        CHECK_EQ(motech_extract_screen_frame(&screen, width, height, &frame), MOTECH_OK);
        CHECK_NEAR(frame.track.x, 40.0f * scale, 1e-3);
        CHECK_NEAR(frame.track.x + frame.track.w, width - 40.0f * scale, 1e-3);
        CHECK_NEAR(frame.track.y, height - 84.0f * scale, 1e-3);
        CHECK_EQ(frame.lines[1].x, width / 2.0f);
        CHECK(frame.lines[1].baseline_y - frame.lines[1].size > frame.track.y + frame.track.h);
        CHECK(frame.lines[1].baseline_y < height);
        CHECK_EQ(frame.lines[2].x, width / 2.0f);
        CHECK(frame.lines[2].baseline_y > height / 2.0f);
        CHECK(frame.lines[2].baseline_y - frame.lines[2].size < height / 2.0f);
        CHECK_EQ(frame.lines[3].align, MOTECH_EXTRACT_ALIGN_RIGHT);
        CHECK_NEAR(frame.lines[3].x, width - 250.0f * scale, 1e-3);
        check_monochrome(&frame);
    }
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

/* The left side of the first wordmark column with ink, on the surface. */
static float wordmark_ink_left(const MoTechExtractFrame *frame) {
    const uint8_t *atlas = motech_wordmark_atlas();
    const MoTechRect m = frame->wordmark[0].dst;
    for (size_t x = 0; x < MOTECH_WORDMARK_SPLIT; x++) {
        for (size_t y = 0; y < MOTECH_WORDMARK_ATLAS_H; y++) {
            if (atlas[y * MOTECH_WORDMARK_ATLAS_W + x] >= 128) {
                return m.x + m.w * (float)x / (float)MOTECH_WORDMARK_SPLIT;
            }
        }
    }
    return -1.0f;
}

static MoTechExtractPlacement placed(const MoTechExtractLine *line, float width) {
    MoTechExtractPlacement place = {0};
    CHECK_EQ(motech_extract_line_place(line, width, &place), MOTECH_OK);
    return place;
}

static float built_in_width(const MoTechExtractLine *line) {
    float width = 0.0f;
    CHECK_EQ(motech_font_measure(line->text, line->size, &width), MOTECH_OK);
    return width;
}

static void holds_powered_by_against_the_wordmark_in_every_font(void) {
    MoTechExtractScreen screen = fresh();
    MoTechExtractFrame frame = frame_of(&screen);
    const MoTechExtractLine *label = &frame.lines[0];
    float ink = wordmark_ink_left(&frame);
    CHECK_NEAR(ink, W - 240.0f, 1.0);
    const float widths[] = {built_in_width(label), 60.0f, 84.5f, 140.0f};
    for (size_t i = 0; i < sizeof widths / sizeof widths[0]; i++) {
        MoTechExtractPlacement place = placed(label, widths[i]);
        float gap = ink - (place.pen_x + widths[i]);
        CHECK(gap >= 10.0f && gap <= 12.0f);
        CHECK_EQ(place.check.x1 - place.check.x0, 0.0f);
    }
}

static void checks_a_finished_row_without_moving_it(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "USA"), MOTECH_OK);
    MoTechExtractFrame active = frame_of(&screen);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "EUR"), MOTECH_OK);
    MoTechExtractFrame next = frame_of(&screen);
    const MoTechExtractLine *row = &next.lines[0];
    float width = built_in_width(row);
    MoTechExtractPlacement before = placed(&active.lines[0], built_in_width(&active.lines[0]));
    MoTechExtractPlacement after = placed(row, width);
    CHECK_NEAR(after.pen_x, before.pen_x, 0.5);
    CHECK_EQ(before.check.x1 - before.check.x0, 0.0f);

    /* the same check in every font: after the text, on the baseline, centered with the text */
    const float widths[] = {width, 97.0f, 400.0f};
    for (size_t i = 0; i < sizeof widths / sizeof widths[0]; i++) {
        MoTechExtractPlacement place = placed(row, widths[i]);
        float pad = motech_font_sdf_range(row->size);
        float left = place.check.x0 + pad;
        float right = left + row->size * (float)MOTECH_FONT_CHECK_ADVANCE / 1000.0f;
        CHECK_NEAR(left - (place.pen_x + widths[i]), 0.223f * row->size, 1e-2);
        CHECK_NEAR((place.pen_x + right) / 2.0f, row->x, 1e-2);
        CHECK_NEAR(place.check.y1 - pad, row->baseline_y, 1e-2);
        CHECK_EQ(place.check.u0, after.check.u0);
        CHECK_EQ(place.check.v1, after.check.v1);
    }
}

static void never_checks_a_failed_row(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "USA"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_fail_rom(&screen, nullptr), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_STR(frame.lines[0].text, "Failed USA");
    CHECK(!frame.lines[0].checked);
    CHECK_EQ(frame.lines[0].color.r, 1.0f);

    /* neither the next ROM nor the end of the work checks it */
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "Mod"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_fail_rom(&screen, "wrong base ROM"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "EUR"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_complete(&screen, &k_summary), MOTECH_OK);
    frame = frame_of(&screen);
    CHECK_STR(frame.lines[0].text, "Failed USA");
    CHECK_STR(frame.lines[1].text, "Failed Mod: wrong base ROM");
    CHECK_STR(frame.lines[2].text, "Extracting EUR");
    CHECK(!frame.lines[0].checked && !frame.lines[1].checked);
    CHECK(frame.lines[2].checked);
    MoTechExtractPlacement place = placed(&frame.lines[1], built_in_width(&frame.lines[1]));
    CHECK_EQ(place.check.x1 - place.check.x0, 0.0f);
    check_monochrome(&frame);
}

static void completes_with_a_failed_last_row(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "Mod"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_fail_rom(&screen, "refused"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_complete(&screen, &k_summary), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_STR(frame.lines[0].text, "Failed Mod: refused");
    CHECK(!frame.lines[0].checked);
}

static void refuses_to_fail_what_is_not_active(void) {
    MoTechExtractScreen unset = {0};
    CHECK_EQ(motech_extract_screen_fail_rom(nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_fail_rom(&unset, nullptr), MOTECH_ERR_INVALID);
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_fail_rom(&screen, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "USA"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_fail_rom(&screen, ""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_fail_rom(&screen, "\xc3\xa9"), MOTECH_ERR_INVALID);
    CHECK_STR(screen.roms[0], "Extracting USA");
    CHECK_EQ(screen.rows[0], MOTECH_EXTRACT_ROW_ACTIVE);
    CHECK_EQ(motech_extract_screen_fail_rom(&screen, "first"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_fail_rom(&screen, "again"), MOTECH_ERR_INVALID);
    CHECK_STR(screen.roms[0], "Failed USA: first");
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "EUR"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_complete(&screen, &k_summary), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_fail_rom(&screen, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(screen.rows[1], MOTECH_EXTRACT_ROW_OK);
}

static void places_a_line_from_its_left_end(void) {
    const MoTechExtractLine line = {
        .x = 64.0f, .baseline_y = 30.0f, .size = 20.0f, .align = MOTECH_EXTRACT_ALIGN_LEFT};
    CHECK_EQ(placed(&line, 10.0f).pen_x, 64.0f);
    CHECK_EQ(placed(&line, 500.0f).pen_x, 64.0f);
}

static void refuses_a_line_it_cannot_place(void) {
    const MoTechExtractLine line = {.x = 640.0f, .baseline_y = 300.0f, .size = 40.0f};
    MoTechExtractPlacement out = {.pen_x = 7.0f};
    CHECK_EQ(motech_extract_line_place(nullptr, 1.0f, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_line_place(&line, 1.0f, nullptr), MOTECH_ERR_INVALID);
    const float widths[] = {-1.0f, NAN, INFINITY};
    for (size_t i = 0; i < sizeof widths / sizeof widths[0]; i++) {
        CHECK_EQ(motech_extract_line_place(&line, widths[i], &out), MOTECH_ERR_INVALID);
    }
    MoTechExtractLine lost = line;
    lost.x = NAN;
    CHECK_EQ(motech_extract_line_place(&lost, 1.0f, &out), MOTECH_ERR_INVALID);
    lost = line;
    lost.checked = true;
    lost.size = 0.0f;
    CHECK_EQ(motech_extract_line_place(&lost, 1.0f, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(out.pen_x, 7.0f);
}

static const char *const k_paths[] = {"levels/a.glb", "levels/b.glb", "levels/c.glb"};

static MoTechExtractFailure lacking(bool essential, const char *pack, const char *rom) {
    return (MoTechExtractFailure){.essential = essential,
                                  .pack = pack,
                                  .missing = 1,
                                  .items = k_paths,
                                  .item_count = 1,
                                  .rom = rom};
}

static void fail_pack(MoTechExtractScreen *screen, MoTechExtractFailure failure) {
    CHECK_EQ(motech_extract_screen_add_failure(screen, &failure), MOTECH_OK);
}

/* The rows of the design: the pack in white, its path and the ROM in light grey. */
static void stops_on_an_essential_pack(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    const MoTechExtractProgress p = {MOTECH_EXTRACT_CHECKING, "a", 1, 2, 0.0, 0.7f};
    CHECK_EQ(motech_extract_screen_progress(&screen, &p), MOTECH_OK);
    fail_pack(&screen, lacking(true, "Base", "ABC-USA"));
    CHECK_EQ(motech_extract_screen_press(&screen), MOTECH_EXTRACT_PRESS_NONE);
    CHECK_EQ(motech_extract_screen_complete(&screen, &k_summary), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_stop(&screen), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    const char *const lines[] = {"Failed Base: 1 file missing",
                                 "levels/a.glb",
                                 "No ROM found: ABC-USA",
                                 "Stopped. Base is required to play",
                                 "Press any button to exit",
                                 "POWERED BY",
                                 k_release};
    CHECK_EQ(frame.line_count, sizeof lines / sizeof lines[0]);
    for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) {
        CHECK_STR(frame.lines[i].text, lines[i]);
        CHECK(!frame.lines[i].checked);
    }
    CHECK_EQ(frame.lines[0].baseline_y, 184.0f);
    CHECK_EQ(frame.lines[2].baseline_y, 300.0f);
    CHECK_EQ(frame.lines[0].color.r, 1.0f);
    CHECK_NEAR(frame.lines[1].color.r, 215.0f / 255.0f, 1e-6);
    CHECK_NEAR(frame.lines[2].color.r, 215.0f / 255.0f, 1e-6);
    CHECK_EQ(frame.lines[3].color.r, 1.0f);
    CHECK_EQ(frame.lines[4].size, 48.0f);
    CHECK_NEAR(frame.fill.w, frame.track.w * 0.7f, 1e-3);
    check_monochrome(&frame);
    CHECK_EQ(motech_extract_screen_press(&screen), MOTECH_EXTRACT_PRESS_EXIT);
    CHECK_EQ(screen.phase, MOTECH_EXTRACT_DISMISSED);
    CHECK_EQ(g_whooshes, 0);
    CHECK_EQ(motech_extract_screen_press(&screen), MOTECH_EXTRACT_PRESS_NONE);
}

static void keeps_the_built_in_font_without_the_pack_that_has_one(void) {
    MoTechExtractScreen screen = fresh();
    const char *const pack[] = {"games/base.pack"};
    fail_pack(&screen, (MoTechExtractFailure){.essential = true,
                                              .pack = "Base",
                                              .fault = MOTECH_EXTRACT_FAULT_PACK_MISSING,
                                              .items = pack,
                                              .item_count = 1});
    CHECK_EQ(motech_extract_screen_stop(&screen), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_EQ(frame.font, MOTECH_EXTRACT_BUILTIN_FONT);
    CHECK_STR(frame.lines[0].text, "Failed Base: pack missing");
    CHECK_STR(frame.lines[1].text, "games/base.pack");
    CHECK_EQ(screen.rom_count, 2u); /* no ROM was named */
}

static void continues_without_optional_packs(void) {
    MoTechExtractScreen screen = {0};
    g_whooshes = 0;
    CHECK_EQ(motech_extract_screen_init(
                 &screen, 7, (MoTechExtractSounds){count_whoosh, &g_whooshes}, k_release),
             MOTECH_OK);
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_add_checked(&screen, "Base"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_checked(&screen, "override mod: 14 files replaced"),
             MOTECH_OK);
    fail_pack(&screen, lacking(false, "Third", "AAA"));
    MoTechExtractFailure corrupt = {
        .pack = "Fourth", .fault = MOTECH_EXTRACT_FAULT_PACK_CORRUPT, .rom = "BBB"};
    fail_pack(&screen, corrupt);
    CHECK_EQ(motech_extract_screen_stop(&screen), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_STR(frame.lines[0].text, "Checked Base");
    CHECK(frame.lines[0].checked && frame.lines[1].checked && !frame.lines[2].checked);
    CHECK_STR(frame.lines[1].text, "Checked override mod: 14 files replaced");
    CHECK_STR(frame.lines[2].text, "Failed Third: 1 file missing");
    CHECK_STR(frame.lines[4].text, "Failed Fourth: pack corrupt");
    CHECK_STR(frame.lines[5].text, "No ROM found: AAA, BBB");
    CHECK(shows(&frame, "Starts without Third and Fourth"));
    CHECK(shows(&frame, "Press any button to continue"));
    CHECK_EQ(frame.fill.w, frame.track.w);
    CHECK_EQ(motech_extract_screen_press(&screen), MOTECH_EXTRACT_PRESS_CONTINUE);
    CHECK_EQ(g_whooshes, 1);
}

static void shows_why_a_pack_was_refused(void) {
    MoTechExtractScreen screen = fresh();
    fail_pack(&screen, (MoTechExtractFailure){.pack = "Mod",
                                              .fault = MOTECH_EXTRACT_FAULT_PACK_CORRUPT,
                                              .reason = "is a.pack/2 and the game reads a.pack/1"});
    CHECK_STR(screen.roms[0], "Failed Mod: is a.pack/2 and the game reads a.pack/1");
    MoTechExtractFailure files = lacking(false, "Mod", nullptr);
    files.reason = "old";
    CHECK_EQ(motech_extract_screen_add_failure(&screen, &files), MOTECH_ERR_INVALID);
    const MoTechExtractFailure unseen = {
        .pack = "Mod", .fault = MOTECH_EXTRACT_FAULT_PACK_CORRUPT, .reason = "a\n"};
    CHECK_EQ(motech_extract_screen_add_failure(&screen, &unseen), MOTECH_ERR_INVALID);
}

static void exits_when_both_kinds_failed(void) {
    MoTechExtractScreen screen = fresh();
    fail_pack(&screen, lacking(false, "Mod", nullptr));
    fail_pack(&screen, lacking(true, "Base", nullptr));
    fail_pack(&screen, lacking(false, "More", nullptr));
    CHECK_EQ(motech_extract_screen_stop(&screen), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK(shows(&frame, "Stopped. Base is required to play"));
    CHECK(shows(&frame, "Press any button to exit"));
    CHECK_EQ(screen.rom_slots, 6u); /* the list took the slots it needed */
    CHECK_EQ(motech_extract_screen_press(&screen), MOTECH_EXTRACT_PRESS_EXIT);
}

static void passes_with_no_prompt(void) {
    MoTechExtractScreen screen = fresh();
    to_roms(&screen);
    CHECK_EQ(motech_extract_screen_add_checked(&screen, "Base"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_pass(&screen), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_EQ(frame.line_count, 4u);
    CHECK_STR(frame.lines[1].text, "All files found. No ROM needed");
    CHECK_EQ(frame.lines[1].color.r, 1.0f);
    CHECK_EQ(frame.fill.w, frame.track.w);
    CHECK_EQ(motech_extract_screen_press(&screen), MOTECH_EXTRACT_PRESS_NONE);
    fail_pack(&screen, lacking(false, "Mod", nullptr));
    CHECK_EQ(motech_extract_screen_pass(&screen), MOTECH_ERR_INVALID);
}

static void shows_a_repair_from_the_rom(void) {
    MoTechExtractScreen screen = {0};
    CHECK_EQ(motech_extract_screen_init(
                 &screen, 4, (MoTechExtractSounds){count_whoosh, &g_whooshes}, k_release),
             MOTECH_OK);
    to_roms(&screen);
    const MoTechExtractFailure lost = lacking(true, "Base", nullptr);
    CHECK_EQ(motech_extract_screen_add_repair(&screen, &lost), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_rom(&screen, "ABC-USA"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_checked(&screen, "Base"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_kept(&screen, "base.rom"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_repair(&screen, &lost), MOTECH_ERR_FULL);
    CHECK_EQ(motech_extract_screen_add_kept(&screen, "base.rom"), MOTECH_ERR_FULL);
    CHECK_EQ(motech_extract_screen_complete(&screen, &k_summary), MOTECH_OK);
    MoTechExtractFrame frame = frame_of(&screen);
    const char *const rows[] = {"Base: 1 file missing", "Extracting ABC-USA", "Checked Base",
                                "Kept base.rom"};
    for (size_t i = 0; i < 4; i++) {
        CHECK_STR(frame.lines[i].text, rows[i]);
        CHECK_EQ(frame.lines[i].checked, i > 0);
        CHECK_NEAR(frame.lines[i].color.r, 150.0f / 255.0f, 1e-6);
    }
    CHECK(shows(&frame, "Press any button"));
    CHECK_EQ(motech_extract_screen_press(&screen), MOTECH_EXTRACT_PRESS_CONTINUE);
}

static void counts_what_does_not_fit(void) {
    MoTechExtractScreen screen = fresh();
    MoTechExtractFailure many = {
        .pack = "Mod", .missing = 2, .corrupt = 3, .items = k_paths, .item_count = 3};
    fail_pack(&screen, many);
    CHECK_STR(screen.roms[0], "Failed Mod: 2 files missing, 3 corrupt");
    CHECK_STR(screen.roms[2], "levels/b.glb");
    CHECK_STR(screen.roms[3], "and 3 more");
    CHECK_EQ(screen.rom_count, 4u);
    many = (MoTechExtractFailure){
        .pack = "Mod", .corrupt = 3, .items = k_paths, .item_count = 3, .rom = "AAA"};
    fail_pack(&screen, many);
    CHECK_STR(screen.roms[7], "levels/c.glb");
    fail_pack(&screen, many); /* two paths fit no more, and one row stays for the ROM */
    CHECK_EQ(screen.rom_count, (size_t)MOTECH_EXTRACT_MAX_ROMS - 1);
    CHECK_STR(screen.roms[9], "levels/a.glb");
    CHECK_STR(screen.roms[10], "and 2 more");
    fail_pack(&screen, lacking(true, "Base", "BBB")); /* no row is left, and it counts */
    CHECK_EQ(screen.rom_count, (size_t)MOTECH_EXTRACT_MAX_ROMS - 1);
    CHECK_EQ(motech_extract_screen_stop(&screen), MOTECH_OK);
    CHECK_STR(screen.roms[MOTECH_EXTRACT_MAX_ROMS - 1], "No ROM found: AAA, AAA, BBB");
    MoTechExtractFrame frame = frame_of(&screen);
    CHECK_EQ(frame.line_count, (size_t)MOTECH_EXTRACT_MAX_LINES);
    CHECK(shows(&frame, "Stopped. Base is required to play"));
}

static void shortens_a_long_path_to_its_end(void) {
    MoTechExtractScreen screen = fresh();
    const char *const paths[] = {"levels/a_rather_long_folder_name/another_long_folder/level.json",
                                 "data/a_name_with_no_folder_in_the_part_that_is_kept_at_all.json"};
    fail_pack(&screen,
              (MoTechExtractFailure){.pack = "Mod", .missing = 2, .items = paths, .item_count = 2});
    CHECK_STR(screen.roms[1], ".../another_long_folder/level.json");
    CHECK_EQ(strlen(screen.roms[2]), (size_t)MOTECH_EXTRACT_PATH_CHARS);
    CHECK(strncmp(screen.roms[2], "...", 3) == 0);
}

static void refuses_a_failure_it_cannot_show(void) {
    MoTechExtractScreen screen = fresh();
    const char *const bad_path[] = {"a\n"};
    MoTechExtractFailure bad[11];
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        bad[i] = lacking(true, "Base", "AAA");
    }
    bad[0].pack = nullptr;
    bad[1].pack = "\xc3\xa9";
    bad[2].rom = "";
    bad[3].items = nullptr;
    bad[4].items = bad_path;
    bad[5].item_count = 0;
    bad[6].item_count = 2; /* more paths than files */
    bad[7].missing = 0;
    bad[8].fault = MOTECH_EXTRACT_FAULT_PACK_CORRUPT; /* a whole pack counts no file */
    bad[9].fault = (MoTechExtractFault)3;
    bad[10].pack = "";
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_extract_screen_add_failure(&screen, &bad[i]), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_extract_screen_add_repair(&screen, &bad[i]), MOTECH_ERR_INVALID);
    }
    MoTechExtractScreen unset = {0};
    const MoTechExtractFailure good = lacking(false, "Mod", nullptr);
    CHECK_EQ(motech_extract_screen_add_failure(nullptr, &good), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_add_failure(&unset, &good), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_add_failure(&screen, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_add_checked(&screen, ""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_stop(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_stop(&screen), MOTECH_ERR_INVALID); /* nothing failed */
    CHECK_EQ(motech_extract_screen_pass(&unset), MOTECH_ERR_INVALID);
    CHECK_EQ(screen.rom_count, 0u);
    fail_pack(&screen, good);
    CHECK_EQ(motech_extract_screen_stop(&screen), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_stop(&screen), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_extract_screen_add_failure(&screen, &good), MOTECH_ERR_INVALID);
}

/* Tells whether a rectangle lies on a surface. */
static bool on_surface(MoTechRect r, float width, float height) {
    return r.x >= 0.0f && r.y >= 0.0f && r.x + r.w <= width && r.y + r.h <= height;
}

/* Checks that nothing of a frame leaves the surface, with each line as wide as the built in font.
 */
static void check_unclipped(const MoTechExtractFrame *frame, float width, float height) {
    for (size_t i = 0; i < frame->line_count; i++) {
        const MoTechExtractLine *line = &frame->lines[i];
        float text = 0.0f;
        MoTechExtractPlacement placed = {0};
        CHECK_EQ(motech_font_measure(line->text, line->size, &text), MOTECH_OK);
        CHECK_EQ(motech_extract_line_place(line, text, &placed), MOTECH_OK);
        CHECK(placed.pen_x >= 0.0f && placed.pen_x + text <= width);
        CHECK(line->baseline_y - line->size >= 0.0f && line->baseline_y <= height);
    }
    CHECK(on_surface(frame->track, width, height) && on_surface(frame->fill, width, height));
    for (size_t i = 0; i < MOTECH_EXTRACT_WORDMARK_PARTS; i++) {
        CHECK(on_surface(frame->wordmark[i].dst, width, height));
    }
}

static void check_same_picture(const MoTechExtractFrame *a, const MoTechExtractFrame *b) {
    CHECK_EQ(a->line_count, b->line_count);
    for (size_t i = 0; i < a->line_count; i++) {
        CHECK_STR(a->lines[i].text, b->lines[i].text);
        CHECK(a->lines[i].x == b->lines[i].x && a->lines[i].size == b->lines[i].size);
        CHECK(a->lines[i].baseline_y == b->lines[i].baseline_y);
    }
    check_same_box(a->track, b->track);
    check_same_box(a->fill, b->fill);
    for (size_t i = 0; i < MOTECH_EXTRACT_WORDMARK_PARTS; i++) {
        check_same_box(a->wordmark[i].dst, b->wordmark[i].dst);
    }
}

/* A phone turned from portrait to landscape, to reverse landscape, to reverse portrait and back.
 * A half turn keeps the size of the surface. */
static const float k_turns[][2] = {{1080, 2400}, {2400, 1080}, {2400, 1080},
                                   {1080, 2400}, {2400, 1080}, {1080, 2400}};

static void turns_in_the_middle_of_an_extraction(void) {
    MoTechExtractScreen turned = fresh();
    MoTechExtractScreen still = fresh();
    to_roms(&turned);
    to_roms(&still);
    CHECK_EQ(motech_extract_screen_add_rom(&turned, "USA"), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_rom(&still, "USA"), MOTECH_OK);
    /* wider than a portrait screen at the size of its row */
    const char *wide = "Europe, the limited edition with every extra disc, revision two";
    CHECK_EQ(motech_extract_screen_add_rom(&turned, wide), MOTECH_OK);
    CHECK_EQ(motech_extract_screen_add_rom(&still, wide), MOTECH_OK);
    for (size_t i = 0; i < sizeof k_turns / sizeof k_turns[0]; i++) {
        float width = k_turns[i][0];
        float height = k_turns[i][1];
        const MoTechExtractProgress step = {.activity = MOTECH_EXTRACT_UNPACKING,
                                            .file = "data/levels.bin",
                                            .done = (uint32_t)i + 1,
                                            .total = 6,
                                            .fraction = (float)(i + 1) / 6.0f};
        CHECK_EQ(motech_extract_screen_progress(&turned, &step), MOTECH_OK);
        CHECK_EQ(motech_extract_screen_progress(&still, &step), MOTECH_OK);
        MoTechExtractFrame after = {0};
        MoTechExtractFrame only = {0};
        CHECK_EQ(motech_extract_screen_frame(&turned, width, height, &after), MOTECH_OK);
        /* the other screen is drawn at this size alone, so no earlier size can be left over */
        CHECK_EQ(motech_extract_screen_frame(&still, width, height, &only), MOTECH_OK);
        check_same_picture(&after, &only);
        check_unclipped(&after, width, height);
        /* 1.5 either way up: the row, the line under the bar and its height do not change */
        CHECK_EQ(after.lines[0].size, 60.0f);
        CHECK(after.lines[1].size < 60.0f || width > height);
        CHECK_EQ(after.track.h, 21.0f);
        CHECK_NEAR(after.fill.w, after.track.w * step.fraction, 1e-3);
    }
    CHECK_EQ(motech_extract_screen_complete(&turned, &k_summary), MOTECH_OK);
    for (size_t i = 0; i < sizeof k_turns / sizeof k_turns[0]; i++) {
        MoTechExtractFrame done = {0};
        CHECK_EQ(motech_extract_screen_frame(&turned, k_turns[i][0], k_turns[i][1], &done),
                 MOTECH_OK);
        check_unclipped(&done, k_turns[i][0], k_turns[i][1]);
        CHECK(shows(&done, "Press any button"));
    }
}

int main(void) {
    test_begin();
    turns_in_the_middle_of_an_extraction();
    refuses_a_missing_sound_and_an_unset_screen();
    refuses_a_missing_release();
    takes_a_release_in_a_buffer_of_its_own_size();
    shows_the_release_opposite_the_badge();
    starts_black_with_a_white_bar_and_no_line();
    swaps_the_font_after_the_pause();
    swaps_the_font_in_place();
    writes_plain_lines_under_the_bar();
    refuses_a_report_with_wrong_fields();
    centers_each_rom_in_the_slot_it_keeps();
    keeps_a_full_list_between_the_wordmark_and_the_bar();
    completes_then_dismisses_with_one_whoosh();
    lays_out_the_design_surface();
    spans_the_bottom_and_centers_the_prompt_on_any_shape();
    shows_capitals_for_a_capitals_only_font();
    keeps_the_wordmark_top_right_of_any_shape();
    holds_powered_by_against_the_wordmark_in_every_font();
    checks_a_finished_row_without_moving_it();
    never_checks_a_failed_row();
    completes_with_a_failed_last_row();
    refuses_to_fail_what_is_not_active();
    places_a_line_from_its_left_end();
    refuses_a_line_it_cannot_place();
    stops_on_an_essential_pack();
    keeps_the_built_in_font_without_the_pack_that_has_one();
    continues_without_optional_packs();
    shows_why_a_pack_was_refused();
    exits_when_both_kinds_failed();
    passes_with_no_prompt();
    shows_a_repair_from_the_rom();
    counts_what_does_not_fit();
    shortens_a_long_path_to_its_end();
    refuses_a_failure_it_cannot_show();
    return test_finish();
}
