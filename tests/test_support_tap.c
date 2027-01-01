#include <math.h>

#include "check.h"
#include "motech/support_tap.h"

static const MoTechSupportSplashConfig k_config = {
    .game_name = "Test Game",
    .support_url = "https://itsmo.me/support",
    .link_label = "Support",
    .more_work_label = "Check out my other work",
    .more_work_url = "https://itsmo.me/attic",
};

static const MoTechSupportRows k_rows = {
    .link = {10.0f, 10.0f, 100.0f, 20.0f},
    .more_work = {10.0f, 40.0f, 100.0f, 20.0f},
    .continue_row = {10.0f, 70.0f, 100.0f, 20.0f},
};

/* A screen with a tap in progress and the last address a fake opener got. */
typedef struct Screen {
    MoTechSupportSplash splash;
    MoTechSupportTap tap;
    const char *opened;
    int opens;
    bool dismissed;
} Screen;

static Screen open_screen(const MoTechSupportSplashConfig *config) {
    Screen screen = {0};
    bool opened = false;
    const MoTechSupportSplashRun window = {0};
    CHECK_EQ(motech_support_splash_open(config, window, 3, &screen.splash, &opened), MOTECH_OK);
    CHECK(opened);
    return screen;
}

/* Feeds one touch as a host does: a link row goes to the opener, Continue closes the screen. */
static void feed(Screen *screen, uint64_t finger, MoTechSupportTouchPhase phase, float x, float y) {
    const MoTechSupportTouch touch = {.finger = finger, .phase = phase, .x = x, .y = y};
    MoTechSupportTapped tapped = {0};
    CHECK_EQ(motech_support_tap_step(&screen->tap, &screen->splash, &k_rows, &touch, &tapped),
             MOTECH_OK);
    if (tapped.url != nullptr) {
        screen->opened = tapped.url;
        screen->opens++;
    }
    screen->dismissed = screen->dismissed || tapped.row == MOTECH_SUPPORT_ROW_CONTINUE;
}

static void tap_at(Screen *screen, float x, float y) {
    feed(screen, 7, MOTECH_SUPPORT_TOUCH_DOWN, x, y);
    feed(screen, 7, MOTECH_SUPPORT_TOUCH_UP, x, y);
}

static void a_tap_on_a_link_opens_its_address(void) {
    Screen screen = open_screen(&k_config);
    tap_at(&screen, 50.0f, 20.0f);
    CHECK_EQ(screen.opens, 1);
    CHECK_STR(screen.opened, "https://itsmo.me/support");
    tap_at(&screen, 10.0f, 40.0f);
    CHECK_EQ(screen.opens, 2);
    CHECK_STR(screen.opened, "https://itsmo.me/attic");
    CHECK(!screen.dismissed);
}

static void a_tap_on_continue_dismisses(void) {
    Screen screen = open_screen(&k_config);
    tap_at(&screen, 50.0f, 80.0f);
    CHECK(screen.dismissed);
    CHECK_EQ(screen.opens, 0);
}

static void a_drag_off_cancels(void) {
    Screen screen = open_screen(&k_config);
    const float ups[][2] = {{50.0f, 5.0f}, {50.0f, 50.0f}, {50.0f, 80.0f}, {110.0f, 20.0f}};
    for (size_t i = 0; i < sizeof ups / sizeof ups[0]; i++) {
        feed(&screen, 1, MOTECH_SUPPORT_TOUCH_DOWN, 50.0f, 20.0f);
        feed(&screen, 1, MOTECH_SUPPORT_TOUCH_UP, ups[i][0], ups[i][1]);
    }
    feed(&screen, 1, MOTECH_SUPPORT_TOUCH_DOWN, 0.0f, 0.0f);
    feed(&screen, 1, MOTECH_SUPPORT_TOUCH_UP, 50.0f, 20.0f);
    feed(&screen, 1, MOTECH_SUPPORT_TOUCH_DOWN, 50.0f, 20.0f);
    feed(&screen, 1, MOTECH_SUPPORT_TOUCH_CANCEL, 50.0f, 20.0f);
    feed(&screen, 1, MOTECH_SUPPORT_TOUCH_UP, 50.0f, 20.0f);
    CHECK_EQ(screen.opens, 0);
    CHECK(!screen.dismissed);
}

static void a_second_finger_does_nothing(void) {
    Screen screen = open_screen(&k_config);
    feed(&screen, 1, MOTECH_SUPPORT_TOUCH_DOWN, 50.0f, 20.0f);
    tap_at(&screen, 50.0f, 80.0f);
    feed(&screen, 7, MOTECH_SUPPORT_TOUCH_CANCEL, 0.0f, 0.0f);
    CHECK(!screen.dismissed);
    feed(&screen, 1, MOTECH_SUPPORT_TOUCH_UP, 50.0f, 20.0f);
    CHECK_EQ(screen.opens, 1);
}

static void a_row_the_game_lacks_takes_no_tap(void) {
    const MoTechSupportSplashConfig bare = {.game_name = "g"};
    Screen screen = open_screen(&bare);
    tap_at(&screen, 50.0f, 20.0f);
    tap_at(&screen, 50.0f, 50.0f);
    CHECK_EQ(screen.opens, 0);
    CHECK(!screen.dismissed);
    tap_at(&screen, 50.0f, 80.0f);
    CHECK(screen.dismissed);
}

static void a_screen_that_never_opened_ignores_touch(void) {
    Screen screen = {0};
    tap_at(&screen, 50.0f, 20.0f);
    tap_at(&screen, 50.0f, 50.0f);
    tap_at(&screen, 50.0f, 80.0f);
    CHECK_EQ(screen.opens, 0);
    CHECK(!screen.dismissed);
}

static void check_refused(const MoTechSupportRows *rows, MoTechSupportTouch touch) {
    Screen screen = open_screen(&k_config);
    screen.tap = (MoTechSupportTap){.finger = 9, .pressed = MOTECH_SUPPORT_ROW_LINK};
    MoTechSupportTapped tapped = {.url = "kept"};
    CHECK_EQ(motech_support_tap_step(&screen.tap, &screen.splash, rows, &touch, &tapped),
             MOTECH_ERR_INVALID);
    CHECK_STR(tapped.url, "kept");
    CHECK(screen.tap.finger == 9 && screen.tap.pressed == MOTECH_SUPPORT_ROW_LINK);
}

static void refuses_bad_input_and_changes_nothing(void) {
    const MoTechSupportTouch up = {.finger = 9, .phase = MOTECH_SUPPORT_TOUCH_UP};
    MoTechSupportTouch touch = up;
    touch.phase = (MoTechSupportTouchPhase)0;
    check_refused(&k_rows, touch);
    touch.phase = (MoTechSupportTouchPhase)4;
    check_refused(&k_rows, touch);
    touch = up;
    touch.x = NAN;
    check_refused(&k_rows, touch);
    touch = up;
    touch.y = INFINITY;
    check_refused(&k_rows, touch);
    MoTechSupportRows rows = k_rows;
    rows.link.w = -1.0f;
    check_refused(&rows, up);
    rows = k_rows;
    rows.more_work.x = NAN;
    check_refused(&rows, up);
    rows = k_rows;
    rows.continue_row.h = INFINITY;
    check_refused(&rows, up);
    MoTechSupportSplash splash = {0};
    MoTechSupportTap tap = {0};
    MoTechSupportTapped tapped = {0};
    CHECK_EQ(motech_support_tap_step(nullptr, &splash, &k_rows, &up, &tapped), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_support_tap_step(&tap, nullptr, &k_rows, &up, &tapped), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_support_tap_step(&tap, &splash, nullptr, &up, &tapped), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_support_tap_step(&tap, &splash, &k_rows, nullptr, &tapped), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_support_tap_step(&tap, &splash, &k_rows, &up, nullptr), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    a_tap_on_a_link_opens_its_address();
    a_tap_on_continue_dismisses();
    a_drag_off_cancels();
    a_second_finger_does_nothing();
    a_row_the_game_lacks_takes_no_tap();
    a_screen_that_never_opened_ignores_touch();
    refuses_bad_input_and_changes_nothing();
    return test_finish();
}
