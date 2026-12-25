<!-- motech:generated, do not edit by hand -->
[Prev](controller_types.md) | [Up](../../Home.md) | [Next](../render/lighting.md)

# prompt

Controller prompt families: classifies a pad into a family. One table names the label and the cap of every prompt glyph and physical button. A menu MUST take a label and its cap from the same family.

- Module: `prompt`
- Header: `include/motech/prompt.h`
- Source: `src/prompt/prompt.c`

## Types

- `MoTechPromptFamily`: Names the keyboard, the three console layouts, the classic pad and a generic joystick.
- `MoTechPromptGlyph`: Names what a prompt asks the player to press.
- `MoTechPadType`: Names the pad types the detection understands.

## Functions

- `motech_prompt_detect`: A pad on the classic table is classic whatever its type. Otherwise PlayStation types are playstation, Xbox types are xbox and Nintendo types are nintendo. A standard pad is xbox, or nintendo when its east face button is labelled A. An unknown pad is nintendo with that label and generic without it.
- `motech_prompt_family_name`: Returns a static lower case name such as "xbox" or "classic".
- `motech_prompt_label`: Returns the text a menu shows for the glyph in the family, such as `CROSS` or `BTN 1`.
- `motech_prompt_cap`: Returns the name of the cap drawn for the glyph in the family, such as "xbox.a".
- `motech_prompt_physical`: Returns the cap of the button index in the family. A console family uses the standard gamepad order, a generic joystick numbers its buttons from 0 and the keyboard has no physical buttons.
- `motech_prompt_physical_label`: Returns the label of the same cap motech_prompt_physical names, so a generic joystick button 0 is "BTN 1".

---

## Related

- Module: `prompt`
- Uses:
  - [status](../../include/motech/status.md)
- Used By:
  - [controller_types](controller_types.md)
