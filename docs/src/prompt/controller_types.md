<!-- motech:generated, do not edit by hand -->
[Prev](../pointer/pointer.md) | [Up](../../Home.md) | [Next](prompt.md)

# controller_types

Declarative table of popular controllers: resolves a pad to its profile and normalizes face buttons so confirm is mapped once. No device calls and no third party dependency. A host that reports buttons by position MUST pass MOTECH_CONTROLLER_BUTTONS_POSITIONAL, and a host that reports them by label MUST pass MOTECH_CONTROLLER_BUTTONS_LABELLED. A Shimmy host on SDL2 MUST set SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS to 0 before it opens a pad, so SDL reports positions. SDL3 has no such hint, reports positions and names the print with SDL_GetGamepadButtonLabel. Both hosts pass the positional naming and MUST NOT swap buttons themselves.

- Module: `prompt`
- Header: `include/motech/controller_types.h`
- Source: `src/prompt/controller_types.c`

## Types

- `MoTechControllerKind`: Names each popular pad, the standard gamepad and the generic HID joystick.
- `MoTechControllerButtons`: POSITIONAL names a button by its place on the pad. LABELLED names it by its print, so on a pad whose east button reads A the host reports east as south and north as west.
- `MoTechControllerProfile`: Holds the prompt family, the confirm layout, whether the east button reads A, the gyro and rumble support and the place of the button that confirms.
- `MoTechControllerType`: Holds the name of the pad, the pad type a gamepad layer reports for it and its profile.
- `MoTechControllerId`: Maps a vendor and product to a controller. With any_product set it matches every product of the vendor.
- `MoTechControllerTable`: Holds the controllers, indexed by MoTechControllerKind, and their identities.

## Functions

- `motech_controller_table`: Returns the table motech_controller_resolve reads.
- `motech_controller_find`: Returns the entry of the table that matches, so a caller can tell a pad the table names from one it knows by type alone.
- `motech_controller_resolve`: A vendor and product on the table win over the pad type. Any other pad takes the controller of its type: a standard pad is the standard gamepad and an unknown pad is generic HID.
- `motech_controller_resolve_confirm`: Turns the reported button into its place on the pad, then applies the confirm layout of the profile. The east A button of a Switch Pro confirms under both namings.

---

## Related

- Module: `prompt`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [plugin](../core/plugin.md)
  - [prompt](prompt.md)
  - [seat](../seat/seat.md)
- Used By:
  - [prompt](prompt.md)
