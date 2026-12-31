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

/** Tells whether a button is whole or has no part. */
static bool button_ok(const char *label, const char *url) {
    if (label == nullptr && url == nullptr) {
        return true;
    }
    return printable(label) && printable(url);
}

/** Tells whether an image is absent, or not empty and on a support button. */
static bool badge_ok(const MoTechSupportSplashConfig *config) {
    if (config->badge_asset == nullptr) {
        return true;
    }
    return config->badge_asset[0] != '\0' && config->support_url != nullptr;
}

/** Tells whether a config keeps the rules of its type. */
static bool config_ok(const MoTechSupportSplashConfig *config) {
    bool named = printable(config->game_name);
    bool support = button_ok(config->link_label, config->support_url);
    bool more = button_ok(config->more_work_label, config->more_work_url);
    bool buttons = support && more;
    return named && buttons && badge_ok(config);
}

/** Writes the copy of an open screen. */
static void write_copy(const MoTechSupportSplashConfig *config, MoTechSupportSplash *out) {
    *out = (MoTechSupportSplash){
        .link_label = config->link_label,
        .support_url = config->support_url,
        .badge_asset = config->badge_asset,
        .more_work_label = config->more_work_label,
        .more_work_url = config->more_work_url,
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
    if (!config_ok(config)) {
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
