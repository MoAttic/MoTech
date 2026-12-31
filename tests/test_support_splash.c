#include <ctype.h>

#include "check.h"
#include "motech/support_splash.h"

static const MoTechSupportSplashConfig k_config = {
    .game_name = "Test Game",
    .support_url = "example.org/support",
    .link_label = "Support the port",
};

static const MoTechSupportSplashRun k_window = {0};

static bool open_on(const MoTechSupportSplashConfig *config, MoTechSupportSplashRun run,
                    uint32_t boot_count, MoTechSupportSplash *out) {
    bool opened = false;
    CHECK_EQ(motech_support_splash_open(config, run, boot_count, out, &opened), MOTECH_OK);
    return opened;
}

static void opens_on_the_third_boot_alone(void) {
    for (uint32_t count = 1; count <= 8; count++) {
        MoTechSupportSplash splash = {.heading = "old"};
        bool opened = open_on(&k_config, k_window, count, &splash);
        CHECK_EQ(opened, count == 3);
        if (!opened) {
            CHECK_STR(splash.heading, "");
            CHECK(splash.continue_label == nullptr);
        }
    }
}

static void skips_headless_and_testbench_runs(void) {
    const MoTechSupportSplashRun runs[] = {{.headless = true}, {.testbench = true}};
    for (size_t i = 0; i < sizeof runs / sizeof runs[0]; i++) {
        MoTechSupportSplash splash = {0};
        CHECK(!open_on(&k_config, runs[i], 3, &splash));
    }
}

static void writes_the_copy_of_the_game(void) {
    MoTechSupportSplash splash = {0};
    CHECK(open_on(&k_config, k_window, 3, &splash));
    CHECK_STR(splash.heading, "I hope you're enjoying Test Game!");
    CHECK_STR(splash.link_label, "Support the port");
    CHECK_STR(splash.support_url, "example.org/support");
    CHECK(splash.badge_asset == nullptr);
    CHECK_STR(splash.continue_label, "Continue");
    CHECK_STR(splash.footer, "This screen will not show again.");
}

static void passes_the_image_of_the_game(void) {
    MoTechSupportSplashConfig config = k_config;
    config.badge_asset = "ui/badge";
    MoTechSupportSplash splash = {0};
    CHECK(open_on(&config, k_window, 3, &splash));
    CHECK_STR(splash.badge_asset, "ui/badge");
}

static void opens_without_a_donate_button(void) {
    const MoTechSupportSplashConfig config = {.game_name = "Test Game"};
    MoTechSupportSplash splash = {0};
    CHECK(open_on(&config, k_window, 3, &splash));
    CHECK(splash.support_url == nullptr && splash.link_label == nullptr);
    CHECK_STR(splash.continue_label, "Continue");
}

static void check_refused(const MoTechSupportSplashConfig *config) {
    for (uint32_t count = 1; count <= 4; count++) {
        MoTechSupportSplash splash = {.heading = "kept"};
        bool opened = false;
        CHECK_EQ(motech_support_splash_open(config, k_window, count, &splash, &opened),
                 MOTECH_ERR_INVALID);
        CHECK(!opened);
        CHECK_STR(splash.heading, "kept");
    }
}

static void refuses_a_broken_config_on_every_boot(void) {
    const char *const bad[] = {nullptr, "", "two\nlines"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        MoTechSupportSplashConfig name = k_config;
        name.game_name = bad[i];
        check_refused(&name);
        MoTechSupportSplashConfig url = k_config;
        url.support_url = bad[i];
        check_refused(&url);
        MoTechSupportSplashConfig label = k_config;
        label.link_label = bad[i];
        check_refused(&label);
    }
    MoTechSupportSplashConfig badge = k_config;
    badge.badge_asset = "";
    check_refused(&badge);
    const MoTechSupportSplashConfig loose = {.game_name = "g", .badge_asset = "ui/badge"};
    check_refused(&loose);
    check_refused(nullptr);
}

static void refuses_a_boot_that_was_not_counted(void) {
    MoTechSupportSplash splash = {0};
    bool opened = false;
    CHECK_EQ(motech_support_splash_open(&k_config, k_window, 0, &splash, &opened),
             MOTECH_ERR_INVALID);
}

static bool names(const char *text, const char *word) {
    size_t length = strlen(word);
    for (; *text != '\0'; text++) {
        size_t i = 0;
        while (i < length && tolower((unsigned char)text[i]) == word[i]) {
            i++;
        }
        if (i == length) {
            return true;
        }
    }
    return false;
}

static void names_no_vendor_of_its_own(void) {
    const MoTechSupportSplashConfig config = {.game_name = "g", .support_url = "u",
                                              .link_label = "l"};
    MoTechSupportSplash splash = {0};
    CHECK(open_on(&config, k_window, 3, &splash));
    const char *const texts[] = {splash.heading, splash.link_label, splash.support_url,
                                 splash.continue_label, splash.footer};
    const char *const vendors[] = {"ko-fi", "kofi", "coffee", "sponsor", "liberapay", "paypal",
                                   "patreon"};
    for (size_t t = 0; t < sizeof texts / sizeof texts[0]; t++) {
        for (size_t v = 0; v < sizeof vendors / sizeof vendors[0]; v++) {
            CHECK(!names(texts[t], vendors[v]));
        }
    }
}

int main(void) {
    test_begin();
    opens_on_the_third_boot_alone();
    skips_headless_and_testbench_runs();
    writes_the_copy_of_the_game();
    passes_the_image_of_the_game();
    opens_without_a_donate_button();
    refuses_a_broken_config_on_every_boot();
    refuses_a_boot_that_was_not_counted();
    names_no_vendor_of_its_own();
    return test_finish();
}
