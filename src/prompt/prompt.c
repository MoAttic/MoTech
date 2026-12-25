#include "motech/prompt.h"

#include <stddef.h>

#include "motech/controller_types.h"

int motech_prompt_detect(int pad_type, unsigned vendor, unsigned product, bool east_label_a,
                         MoTechPromptFamily *out) {
    MoTechControllerProfile profile;
    if (!out || motech_controller_resolve(vendor, product, pad_type, &profile) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    /* The print of the east button decides only for a pad that neither its identity nor its type
     * names. */
    const bool untyped = pad_type == MOTECH_PAD_STANDARD || pad_type == MOTECH_PAD_UNKNOWN;
    const bool by_print = east_label_a && untyped && !motech_controller_find(vendor, product);
    *out = by_print ? MOTECH_PROMPT_NINTENDO : profile.family;
    return MOTECH_OK;
}

/* The labels of the d-pad caps, named once for every family. */
static const char DPAD_UP[] = "DPAD UP";
static const char DPAD_DOWN[] = "DPAD DOWN";
static const char DPAD_LEFT[] = "DPAD LEFT";
static const char DPAD_RIGHT[] = "DPAD RIGHT";

/**
 * One row of the one cap table.
 * @behavior Holds the cap art name, the family, a dot and the button, and the label a menu shows
 * where it cannot draw the art. A glyph and a physical button both point at a row, so the label
 * and the cap of a prompt cannot disagree.
 */
typedef struct Cap {
    const char *name;
    const char *label;
} Cap;

static const Cap k_keyboard_caps[] = {
    {"keyboard.enter", "ENTER"}, {"keyboard.escape", "ESC"},  {"keyboard.tab", "TAB"},
    {"keyboard.e", "E"},         {"keyboard.space", "SPACE"}, {"keyboard.q", "Q"},
    {"keyboard.r", "R"},
};

static const Cap k_xbox_caps[] = {
    {"xbox.a", "A"},          {"xbox.b", "B"},          {"xbox.x", "X"},
    {"xbox.y", "Y"},          {"xbox.view", "VIEW"},    {"xbox.guide", "GUIDE"},
    {"xbox.menu", "MENU"},    {"xbox.ls", "LS"},        {"xbox.rs", "RS"},
    {"xbox.lb", "LB"},        {"xbox.rb", "RB"},        {"xbox.up", DPAD_UP},
    {"xbox.down", DPAD_DOWN}, {"xbox.left", DPAD_LEFT}, {"xbox.right", DPAD_RIGHT},
};

static const Cap k_playstation_caps[] = {
    {"playstation.cross", "CROSS"},     {"playstation.circle", "CIRCLE"},
    {"playstation.square", "SQUARE"},   {"playstation.triangle", "TRIANGLE"},
    {"playstation.share", "SHARE"},     {"playstation.ps", "PS"},
    {"playstation.options", "OPTIONS"}, {"playstation.l3", "L3"},
    {"playstation.r3", "R3"},           {"playstation.l1", "L1"},
    {"playstation.r1", "R1"},           {"playstation.up", DPAD_UP},
    {"playstation.down", DPAD_DOWN},    {"playstation.left", DPAD_LEFT},
    {"playstation.right", DPAD_RIGHT},
};

static const Cap k_nintendo_caps[] = {
    {"nintendo.b", "B"},          {"nintendo.a", "A"},          {"nintendo.y", "Y"},
    {"nintendo.x", "X"},          {"nintendo.minus", "-"},      {"nintendo.home", "HOME"},
    {"nintendo.plus", "+"},       {"nintendo.ls", "LS"},        {"nintendo.rs", "RS"},
    {"nintendo.l", "L"},          {"nintendo.r", "R"},          {"nintendo.up", DPAD_UP},
    {"nintendo.down", DPAD_DOWN}, {"nintendo.left", DPAD_LEFT}, {"nintendo.right", DPAD_RIGHT},
};

static const Cap k_classic_caps[] = {
    {"classic.a", "A"},          {"classic.b", "B"},          {"classic.c-left", "C-LEFT"},
    {"classic.c-up", "C-UP"},    {"classic.z", "Z"},          {"classic.start", "START"},
    {"classic.l", "L"},          {"classic.r", "R"},          {"classic.up", DPAD_UP},
    {"classic.down", DPAD_DOWN}, {"classic.left", DPAD_LEFT}, {"classic.right", DPAD_RIGHT},
};

static const Cap k_generic_caps[] = {
    {"generic.1", "BTN 1"},   {"generic.2", "BTN 2"},   {"generic.3", "BTN 3"},
    {"generic.4", "BTN 4"},   {"generic.5", "BTN 5"},   {"generic.6", "BTN 6"},
    {"generic.7", "BTN 7"},   {"generic.8", "BTN 8"},   {"generic.9", "BTN 9"},
    {"generic.10", "BTN 10"}, {"generic.11", "BTN 11"}, {"generic.12", "BTN 12"},
    {"generic.13", "BTN 13"}, {"generic.14", "BTN 14"}, {"generic.15", "BTN 15"},
    {"generic.16", "BTN 16"},
};

static_assert(sizeof k_generic_caps / sizeof k_generic_caps[0] ==
                  (size_t)MOTECH_PROMPT_GENERIC_BUTTONS,
              "generic caps cover every numbered button");

/* A physical button with no cap in the family. */
constexpr signed char NO_CAP = -1;

/* Console pads list their caps in the standard gamepad order, so a button index is a cap index. */
static const signed char k_pad_order[MOTECH_PROMPT_PAD_BUTTONS] = {0, 1, 2,  3,  4,  5,  6, 7,
                                                                   8, 9, 10, 11, 12, 13, 14};

/* The classic pad has no guide or stick buttons and its C buttons stand in for the face. */
static const signed char k_classic_order[MOTECH_PROMPT_PAD_BUTTONS] = {
    0, 1, 2, 3, 4, NO_CAP, 5, NO_CAP, NO_CAP, 6, 7, 8, 9, 10, 11};

/** The caps of a family and the maps from glyphs and buttons to them. */
typedef struct Layout {
    const Cap *caps;
    const signed char *physical; /* button index to cap index, nullptr when the index is the cap */
    int button_count;
    signed char glyph[MOTECH_GLYPH_COUNT]; /* glyph to cap index */
} Layout;

static const Layout k_layouts[MOTECH_PROMPT_FAMILY_COUNT] = {
    [MOTECH_PROMPT_KEYBOARD] = {k_keyboard_caps, nullptr, 0, {0, 1, 2, 3, 1, 4, 5, 6}},
    [MOTECH_PROMPT_XBOX] = {k_xbox_caps,
                            k_pad_order,
                            MOTECH_PROMPT_PAD_BUTTONS,
                            {0, 1, 3, 2, 6, 0, 9, 10}},
    [MOTECH_PROMPT_PLAYSTATION] = {k_playstation_caps,
                                   k_pad_order,
                                   MOTECH_PROMPT_PAD_BUTTONS,
                                   {0, 1, 3, 2, 6, 0, 9, 10}},
    [MOTECH_PROMPT_NINTENDO] = {k_nintendo_caps,
                                k_pad_order,
                                MOTECH_PROMPT_PAD_BUTTONS,
                                {1, 0, 3, 2, 6, 1, 9, 10}},
    [MOTECH_PROMPT_CLASSIC] = {k_classic_caps,
                               k_classic_order,
                               MOTECH_PROMPT_PAD_BUTTONS,
                               {0, 1, 3, 4, 5, 0, 6, 7}},
    [MOTECH_PROMPT_GENERIC] = {k_generic_caps,
                               nullptr,
                               MOTECH_PROMPT_GENERIC_BUTTONS,
                               {0, 1, 3, 2, 7, 0, 4, 5}},
};

/** Tells whether a family is inside the enum range. */
static bool family_ok(MoTechPromptFamily family) {
    return (int)family >= 0 && (int)family < (int)MOTECH_PROMPT_FAMILY_COUNT;
}

/** Finds the cap row of a glyph in a family. */
static const Cap *glyph_cap(MoTechPromptFamily family, MoTechPromptGlyph glyph) {
    if (!family_ok(family) || (int)glyph < 0 || (int)glyph >= (int)MOTECH_GLYPH_COUNT) {
        return nullptr;
    }
    const Layout *layout = &k_layouts[family];
    return &layout->caps[layout->glyph[glyph]];
}

/** Finds the cap row of a physical button in a family. */
static const Cap *physical_cap(MoTechPromptFamily family, int button) {
    if (!family_ok(family)) {
        return nullptr;
    }
    const Layout *layout = &k_layouts[family];
    if (button < 0 || button >= layout->button_count) {
        return nullptr;
    }
    int index = layout->physical ? layout->physical[button] : button;
    if (index == NO_CAP) {
        return nullptr;
    }
    return &layout->caps[index];
}

const char *motech_prompt_family_name(MoTechPromptFamily family) {
    switch (family) {
    case MOTECH_PROMPT_KEYBOARD:
        return "keyboard";
    case MOTECH_PROMPT_XBOX:
        return "xbox";
    case MOTECH_PROMPT_PLAYSTATION:
        return "playstation";
    case MOTECH_PROMPT_NINTENDO:
        return "nintendo";
    case MOTECH_PROMPT_CLASSIC:
        return "classic";
    case MOTECH_PROMPT_GENERIC:
        return "generic";
    case MOTECH_PROMPT_FAMILY_COUNT:
    default:
        return nullptr;
    }
}

const char *motech_prompt_label(MoTechPromptFamily family, MoTechPromptGlyph glyph) {
    const Cap *cap = glyph_cap(family, glyph);
    return cap ? cap->label : nullptr;
}

const char *motech_prompt_cap(MoTechPromptFamily family, MoTechPromptGlyph glyph) {
    const Cap *cap = glyph_cap(family, glyph);
    return cap ? cap->name : nullptr;
}

const char *motech_prompt_physical(MoTechPromptFamily family, int button) {
    const Cap *cap = physical_cap(family, button);
    return cap ? cap->name : nullptr;
}

const char *motech_prompt_physical_label(MoTechPromptFamily family, int button) {
    const Cap *cap = physical_cap(family, button);
    return cap ? cap->label : nullptr;
}
