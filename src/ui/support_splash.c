#include "motech/support_splash.h"

#include "motech/text.h"

static const char k_continue[] = "Continue";
static const char k_footer[] = "This screen will not show again.";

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

/** Tells whether a config has a whole donate button or no part of one. */
static bool button_ok(const MoTechSupportSplashConfig *config) {
    if (config->support_url == nullptr && config->link_label == nullptr) {
        return config->badge_asset == nullptr;
    }
    bool badge = config->badge_asset == nullptr || config->badge_asset[0] != '\0';
    return badge && printable(config->support_url) && printable(config->link_label);
}

/** Writes the copy of an open screen. */
static void write_copy(const MoTechSupportSplashConfig *config, MoTechSupportSplash *out) {
    *out = (MoTechSupportSplash){
        .link_label = config->link_label,
        .support_url = config->support_url,
        .badge_asset = config->badge_asset,
        .continue_label = k_continue,
        .footer = k_footer,
    };
    motech_text_message(out->heading, sizeof out->heading, "I hope you're enjoying %s!",
                        config->game_name);
}

int motech_support_splash_open(const MoTechSupportSplashConfig *config, MoTechSupportSplashRun run,
                               uint32_t boot_count, MoTechSupportSplash *out, bool *opened) {
    bool given = config != nullptr && out != nullptr && opened != nullptr;
    if (!given || boot_count == 0) {
        return MOTECH_ERR_INVALID;
    }
    bool named = printable(config->game_name);
    if (!named || !button_ok(config)) {
        return MOTECH_ERR_INVALID;
    }
    bool unseen = run.headless || run.testbench;
    if (boot_count != MOTECH_SUPPORT_SPLASH_BOOT || unseen) {
        *out = (MoTechSupportSplash){0};
        *opened = false;
        return MOTECH_OK;
    }
    write_copy(config, out);
    *opened = true;
    return MOTECH_OK;
}
