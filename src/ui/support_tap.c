#include "motech/support_tap.h"

#include <math.h>

/** Tells whether a rectangle is finite and has no negative size. */
static bool rect_ok(MoTechRect rect) {
    bool placed = isfinite(rect.x) && isfinite(rect.y);
    bool sized = isfinite(rect.w) && isfinite(rect.h);
    bool positive = rect.w >= 0.0f && rect.h >= 0.0f;
    return placed && sized && positive;
}

/** Tells whether a touch and the rows it falls on keep the rules of their types. */
static bool input_ok(const MoTechSupportRows *rows, const MoTechSupportTouch *touch) {
    bool shaped = rect_ok(rows->link) && rect_ok(rows->more_work) && rect_ok(rows->continue_row);
    bool started = touch->phase >= MOTECH_SUPPORT_TOUCH_DOWN;
    bool known = started && touch->phase <= MOTECH_SUPPORT_TOUCH_CANCEL;
    bool pointed = isfinite(touch->x) && isfinite(touch->y);
    return shaped && known && pointed;
}

/** Tells whether a point lies in a rectangle. */
static bool holds(MoTechRect rect, float x, float y) {
    bool across = x >= rect.x && x < rect.x + rect.w;
    bool down = y >= rect.y && y < rect.y + rect.h;
    return across && down;
}

/** The address a row opens, null for a row that opens none. */
static const char *row_url(const MoTechSupportSplash *splash, MoTechSupportRow row) {
    if (row == MOTECH_SUPPORT_ROW_LINK) {
        return splash->support_url;
    }
    if (row == MOTECH_SUPPORT_ROW_MORE_WORK) {
        return splash->more_work_url;
    }
    return nullptr;
}

/** The row under a point that the screen has, else MOTECH_SUPPORT_ROW_NONE. */
static MoTechSupportRow row_at(const MoTechSupportSplash *splash, const MoTechSupportRows *rows,
                               float x, float y) {
    if (splash->continue_label == nullptr) {
        return MOTECH_SUPPORT_ROW_NONE;
    }
    if (splash->support_url != nullptr && holds(rows->link, x, y)) {
        return MOTECH_SUPPORT_ROW_LINK;
    }
    if (splash->more_work_url != nullptr && holds(rows->more_work, x, y)) {
        return MOTECH_SUPPORT_ROW_MORE_WORK;
    }
    return holds(rows->continue_row, x, y) ? MOTECH_SUPPORT_ROW_CONTINUE : MOTECH_SUPPORT_ROW_NONE;
}

/** Runs a checked touch against the tap in progress. */
static void run_tap(MoTechSupportTap *tap, const MoTechSupportSplash *splash,
                    const MoTechSupportRows *rows, const MoTechSupportTouch *touch,
                    MoTechSupportTapped *out) {
    bool busy = tap->pressed != MOTECH_SUPPORT_ROW_NONE;
    if (busy && tap->finger != touch->finger) {
        return;
    }
    if (touch->phase == MOTECH_SUPPORT_TOUCH_DOWN) {
        *tap = (MoTechSupportTap){.finger = touch->finger,
                                  .pressed = row_at(splash, rows, touch->x, touch->y)};
        return;
    }
    MoTechSupportRow pressed = tap->pressed;
    *tap = (MoTechSupportTap){0};
    bool lifted = busy && touch->phase == MOTECH_SUPPORT_TOUCH_UP;
    if (lifted && row_at(splash, rows, touch->x, touch->y) == pressed) {
        *out = (MoTechSupportTapped){.row = pressed, .url = row_url(splash, pressed)};
    }
}

int motech_support_tap_step(MoTechSupportTap *tap, const MoTechSupportSplash *splash,
                            const MoTechSupportRows *rows, const MoTechSupportTouch *touch,
                            MoTechSupportTapped *out) {
    bool screen = tap != nullptr && splash != nullptr && rows != nullptr;
    bool io = touch != nullptr && out != nullptr;
    if (!screen || !io) {
        return MOTECH_ERR_INVALID;
    }
    if (!input_ok(rows, touch)) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechSupportTapped){0};
    run_tap(tap, splash, rows, touch, out);
    return MOTECH_OK;
}
