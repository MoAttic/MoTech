#ifndef MOTECH_PROMPT_H
#define MOTECH_PROMPT_H

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module Controller prompt families: classifies a pad into a family. One table names the label and
 * the cap of every prompt glyph and physical button. A menu MUST take a label and its cap from the
 * same family.
 */

/**
 * The family of prompts a pad shows.
 * @behavior Names the keyboard, the three console layouts, the classic pad and a generic joystick.
 * @invariant MOTECH_PROMPT_KEYBOARD is 0 and MOTECH_PROMPT_FAMILY_COUNT follows the last family.
 */
typedef enum MoTechPromptFamily {
    MOTECH_PROMPT_KEYBOARD = 0,
    MOTECH_PROMPT_XBOX,
    MOTECH_PROMPT_PLAYSTATION,
    MOTECH_PROMPT_NINTENDO,
    MOTECH_PROMPT_CLASSIC,
    MOTECH_PROMPT_GENERIC,
    MOTECH_PROMPT_FAMILY_COUNT
} MoTechPromptFamily;

/**
 * The meaning of a prompt, independent of any family.
 * @behavior Names what a prompt asks the player to press.
 * @invariant MOTECH_GLYPH_CONFIRM is 0 and MOTECH_GLYPH_COUNT follows the last glyph.
 */
typedef enum MoTechPromptGlyph {
    MOTECH_GLYPH_CONFIRM = 0,
    MOTECH_GLYPH_BACK,
    MOTECH_GLYPH_OPTION,
    MOTECH_GLYPH_ACTION,
    MOTECH_GLYPH_START,
    MOTECH_GLYPH_RESPAWN,
    MOTECH_GLYPH_BUMPER_L,
    MOTECH_GLYPH_BUMPER_R,
    MOTECH_GLYPH_COUNT
} MoTechPromptGlyph;

/**
 * The type a gamepad layer reports for an open pad.
 * @behavior Names the pad types the detection understands.
 * @invariant MOTECH_PAD_UNKNOWN is 0 and MOTECH_PAD_TYPE_COUNT follows the last type.
 */
typedef enum MoTechPadType {
    MOTECH_PAD_UNKNOWN = 0,
    MOTECH_PAD_STANDARD,
    MOTECH_PAD_XBOX360,
    MOTECH_PAD_XBOXONE,
    MOTECH_PAD_PS3,
    MOTECH_PAD_PS4,
    MOTECH_PAD_PS5,
    MOTECH_PAD_NINTENDO_PRO,
    MOTECH_PAD_JOYCON_LEFT,
    MOTECH_PAD_JOYCON_RIGHT,
    MOTECH_PAD_JOYCON_PAIR,
    MOTECH_PAD_TYPE_COUNT
} MoTechPadType;

/* Physical buttons of a console family follow the standard gamepad order: south, east, west,
 * north, back, guide, start, left stick, right stick, left shoulder, right shoulder, then the
 * four d-pad directions. */
constexpr int MOTECH_PROMPT_PAD_BUTTONS = 15;

/* A generic joystick has this many numbered buttons. */
constexpr int MOTECH_PROMPT_GENERIC_BUTTONS = 16;

/**
 * Classifies a pad into a prompt family.
 * @behavior A vendor and product on the controller table give that controller's family whatever
 * the type. Otherwise the family is the one of the type's controller, except that a standard or
 * unknown pad whose east face button is labelled A is nintendo.
 * @invariant Writes out and returns MOTECH_OK, or returns MOTECH_ERR_INVALID and leaves out
 * unchanged for a pad type outside MoTechPadType or a null out.
 */
int motech_prompt_detect(int pad_type, unsigned vendor, unsigned product, bool east_label_a,
                         MoTechPromptFamily *out);
/**
 * Name of a family.
 * @behavior Returns a static lower case name such as "xbox" or "classic".
 * @invariant Returns nullptr for a family out of range.
 */
MOTECH_NULLABLE(const char *) motech_prompt_family_name(MoTechPromptFamily family);
/**
 * Semantic label of a glyph.
 * @behavior Returns the text a menu shows for the glyph in the family, such as `CROSS` or `BTN 1`.
 * @invariant Reads the same table as motech_prompt_cap, so a label and a cap name one cap.
 * Returns nullptr for a family or glyph out of range.
 */
MOTECH_NULLABLE(const char *)
motech_prompt_label(MoTechPromptFamily family, MoTechPromptGlyph glyph);
/**
 * Cap name of a glyph.
 * @behavior Returns the name of the cap drawn for the glyph in the family, such as "xbox.a".
 * @invariant Reads the same table as motech_prompt_label. Returns nullptr for a family or glyph
 * out of range.
 */
MOTECH_NULLABLE(const char *) motech_prompt_cap(MoTechPromptFamily family, MoTechPromptGlyph glyph);
/**
 * Cap name of a physical button.
 * @behavior Returns the cap of the button index in the family. A console family uses the
 * standard gamepad order, a generic joystick numbers its buttons from 0 and the keyboard has no
 * physical buttons.
 * @invariant Returns nullptr for an index out of range, a button the family lacks or a family
 * out of range.
 */
MOTECH_NULLABLE(const char *) motech_prompt_physical(MoTechPromptFamily family, int button);
/**
 * Label of a physical button.
 * @behavior Returns the label of the same cap motech_prompt_physical names, so a generic
 * joystick button 0 is "BTN 1".
 * @invariant Returns nullptr exactly when motech_prompt_physical does.
 */
MOTECH_NULLABLE(const char *) motech_prompt_physical_label(MoTechPromptFamily family, int button);

#endif
