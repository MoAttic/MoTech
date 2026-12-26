#include "motech/ui_screen.h"

#include <float.h>
#include <math.h>

/** True for a finite value in 0 to most. */
static bool within(double v, double most) {
    return v >= 0.0 && v <= most && v <= DBL_MAX;
}

/** True for insets that are all finite and in 0 to most. */
static bool insets_within(MoTechInsets in, float most) {
    bool sides = within((double)in.left, (double)most) && within((double)in.right, (double)most);
    bool ends = within((double)in.top, (double)most) && within((double)in.bottom, (double)most);
    return sides && ends;
}

/** True when the safe percent and the aspect limit are the ones the framing takes. */
static bool framing_valid(const MoTechUiScreenType *type) {
    bool percent = within((double)type->safe_percent, (double)MOTECH_UI_MAX_SAFE_PERCENT);
    bool no_limit = type->max_aspect == 0.0f;
    switch (type->framing) {
    case MOTECH_UI_FRAMING_SURFACE:
        return type->safe_percent == 0.0f && no_limit;
    case MOTECH_UI_FRAMING_SAFE:
        return percent && no_limit;
    case MOTECH_UI_FRAMING_COLUMN:
        return percent && isfinite(type->max_aspect) && type->max_aspect > 0.0f;
    }
    return false;
}

/** True for a slot with a known region, a shape keeping policy and a usable size. */
static bool slot_valid(const MoTechUiScreenSlot *slot) {
    int region = (int)slot->region;
    int policy = (int)slot->content.policy;
    bool placed = region >= 0 && region < MOTECH_UI_REGION_COUNT;
    bool known = policy >= MOTECH_UI_REGION_FIXED && policy < MOTECH_UI_REGION_STRETCH;
    bool wide = isfinite(slot->content.w) && slot->content.w > 0.0f;
    bool tall = isfinite(slot->content.h) && slot->content.h > 0.0f;
    bool sized = wide && tall;
    bool shaped = placed && known && sized;
    return shaped && insets_within(slot->pad, MOTECH_UI_SCREEN_MAX_BORDER);
}

/** Finds the first slot of an id, or returns null. */
static const MoTechUiScreenSlot *find_slot(const MoTechUiScreenType *type, uint32_t id) {
    for (size_t i = 0; i < type->slot_count; i++) {
        if (type->slots[i].id == id) {
            return &type->slots[i];
        }
    }
    return nullptr;
}

/** True when every slot is valid and no id repeats. */
static bool slots_valid(const MoTechUiScreenType *type) {
    bool missing = type->slot_count > 0 && type->slots == nullptr;
    if (type->slot_count > MOTECH_UI_SCREEN_MAX_SLOTS || missing) {
        return false;
    }
    for (size_t i = 0; i < type->slot_count; i++) {
        if (!slot_valid(&type->slots[i]) || find_slot(type, type->slots[i].id) != &type->slots[i]) {
            return false;
        }
    }
    return true;
}

int motech_ui_screen_check(const MoTechUiScreenType *type) {
    MoTechUiPage page;
    bool unframed = type == nullptr || !framing_valid(type);
    if (unframed || !insets_within(type->borders, MOTECH_UI_SCREEN_MAX_BORDER) ||
        !slots_valid(type)) {
        return MOTECH_ERR_INVALID;
    }
    return motech_ui_page_init(&page, type->enter_seconds, type->exit_seconds);
}

/** Scales insets given in units of the shorter side to surface units. */
static MoTechInsets scaled(MoTechInsets in, float unit) {
    return (MoTechInsets){in.left * unit, in.top * unit, in.right * unit, in.bottom * unit};
}

int motech_ui_screen_resolve(const MoTechUiScreenType *type, float width, float height,
                             MoTechUiScreenLayout *out) {
    bool wide = isfinite(width) && width > 0.0f;
    bool tall = isfinite(height) && height > 0.0f;
    if (out == nullptr || !wide || !tall) {
        return MOTECH_ERR_INVALID;
    }
    if (motech_ui_screen_check(type) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    MoTechUiLayout screen;
    motech_ui_layout_compute(&screen, width, height, type->safe_percent, type->max_aspect);
    out->frame = screen.center;
    out->unit = fminf(out->frame.w, out->frame.h);
    motech_ui_nine_slice(out->frame, scaled(type->borders, out->unit), out->cells);
    return MOTECH_OK;
}

int motech_ui_screen_slot(const MoTechUiScreenType *type, const MoTechUiScreenLayout *layout,
                          uint32_t id, MoTechUiRegionSlots *out) {
    if (layout == nullptr || motech_ui_screen_check(type) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechUiScreenSlot *slot = find_slot(type, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    /* the center part of a slice is the region less its padding */
    MoTechRect padded[MOTECH_UI_REGION_COUNT];
    motech_ui_nine_slice(layout->cells[slot->region], scaled(slot->pad, layout->unit), padded);
    MoTechUiRegionContent content = {slot->content.policy, slot->content.w * layout->unit,
                                     slot->content.h * layout->unit};
    return motech_ui_region_place(slot->region, padded[MOTECH_UI_REGION_CENTER], content, out);
}

/** True while a page is on its way in or in. */
static bool toward_shown(MoTechUiPhase phase) {
    return phase == MOTECH_UI_ENTER || phase == MOTECH_UI_OPEN;
}

uint32_t motech_ui_screen_cue(const MoTechUiScreenType *type, MoTechUiPhase before,
                              MoTechUiPhase after) {
    if (toward_shown(before) == toward_shown(after)) {
        return MOTECH_UI_SCREEN_SILENT;
    }
    return toward_shown(after) ? type->enter_cue : type->exit_cue;
}

uint32_t motech_ui_screen_open(const MoTechUiScreenType *type, MoTechUiPage *page) {
    MoTechUiPhase before = page->phase;
    motech_ui_page_open(page);
    return motech_ui_screen_cue(type, before, page->phase);
}

uint32_t motech_ui_screen_close(const MoTechUiScreenType *type, MoTechUiPage *page) {
    MoTechUiPhase before = page->phase;
    motech_ui_page_close(page);
    return motech_ui_screen_cue(type, before, page->phase);
}
