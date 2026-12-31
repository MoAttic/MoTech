#ifndef MOTECH_SUPPORT_SPLASH_H
#define MOTECH_SUPPORT_SPLASH_H

#include <stdint.h>

#include "motech/status.h"

/**
 * @module The one time support screen: it opens on the third boot of a game and on no other. It
 * holds the trigger and the plain copy. It draws nothing, reads and writes no file, makes no
 * network call and has no timer: a host draws the rows in the menu of its game and closes them on
 * a press. A game gives its name and the link and label of each of its two optional buttons, the
 * support button and the button to the other work of its author. A caller MUST check the status of
 * a call before it reads an output.
 */

/** The boot on which the screen opens. */
#define MOTECH_SUPPORT_SPLASH_BOOT 3u
/** Bytes of the heading including the NUL. */
#define MOTECH_SUPPORT_SPLASH_HEADING_CAP 96

/**
 * What a game shows on the screen.
 * @behavior Holds the name of the port, for the support button the address of the link, the label
 * of the button and the image a host shows on it, and for the other work button its label and
 * address.
 * @invariant game_name is printable ASCII and not empty. support_url and link_label are both null
 * for no support button, else both printable ASCII and not empty. So are more_work_url and
 * more_work_label for the other work button. badge_asset is null for no image, else not empty and
 * only with a support button. MoTech has no default for any of them. The texts outlive every splash
 * made from them.
 */
typedef struct MoTechSupportSplashConfig {
    const char *game_name;
    const char *support_url;
    const char *link_label;
    const char *badge_asset;
    const char *more_work_label;
    const char *more_work_url;
} MoTechSupportSplashConfig;

/**
 * How the game runs.
 * @behavior Tells whether the run has no window and whether TestBench drives it.
 * @invariant Either one keeps the screen closed.
 */
typedef struct MoTechSupportSplashRun {
    bool headless;
    bool testbench;
} MoTechSupportSplashRun;

/**
 * The copy of an open screen: the heading, the support button, the other work button, the button
 * that closes it and the small last line.
 * @behavior Holds the texts from the top of the screen to its bottom.
 * @invariant The label and the address of a button the game does not have are null. badge_asset is
 * null without an image.
 */
typedef struct MoTechSupportSplash {
    char heading[MOTECH_SUPPORT_SPLASH_HEADING_CAP];
    const char *link_label;
    const char *support_url;
    const char *badge_asset;
    const char *more_work_label;
    const char *more_work_url;
    const char *continue_label;
    const char *footer;
} MoTechSupportSplash;

/**
 * Decides at boot whether the screen opens and writes its copy.
 * @behavior Opens when boot_count is MOTECH_SUPPORT_SPLASH_BOOT, unless the run is headless or a
 * TestBench run. It then fills out and sets opened. Otherwise opened is false and out is empty.
 * boot_count is 1 on the first boot. A host MUST add this boot to it and have it on disk before
 * the call, so that a crash on the screen counts and the next boot is past it.
 * @invariant Leaves out and opened unchanged on failure: MOTECH_ERR_INVALID for a null argument,
 * a boot_count of 0 or a config that breaks its rules. The config is checked on every boot.
 */
[[nodiscard]] int motech_support_splash_open(const MoTechSupportSplashConfig *config,
                                             MoTechSupportSplashRun run, uint32_t boot_count,
                                             MoTechSupportSplash *out, bool *opened);

#endif
