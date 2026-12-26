#ifndef MOTECH_CONTROLLER_TYPES_H
#define MOTECH_CONTROLLER_TYPES_H

#include <stddef.h>

#include "motech/plugin.h"
#include "motech/prompt.h"
#include "motech/safety.h"
#include "motech/seat.h"
#include "motech/status.h"

/**
 * @module Declarative table of popular controllers: resolves a pad to its profile and normalizes
 * face buttons so confirm is mapped once. No device calls and no third party dependency. A host
 * that reports buttons by position MUST pass MOTECH_CONTROLLER_BUTTONS_POSITIONAL, and a host that
 * reports them by label MUST pass MOTECH_CONTROLLER_BUTTONS_LABELLED. A Shimmy host on SDL2 MUST
 * set SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS to 0 before it opens a pad, so SDL reports
 * positions. SDL3 has no such hint, reports positions and names the print with
 * SDL_GetGamepadButtonLabel. Both hosts pass the positional naming and MUST NOT swap buttons
 * themselves.
 */

/**
 * The controllers of the table.
 * @behavior Names each popular pad, the standard gamepad and the generic HID joystick.
 * @invariant The values start at 0, index the types of the table and end before
 * MOTECH_CONTROLLER_KIND_COUNT.
 */
typedef enum MoTechControllerKind {
    MOTECH_CONTROLLER_XBOX_360 = 0,
    MOTECH_CONTROLLER_XBOX_ONE,
    MOTECH_CONTROLLER_XBOX_SERIES,
    MOTECH_CONTROLLER_DUALSHOCK_3,
    MOTECH_CONTROLLER_DUALSHOCK_4,
    MOTECH_CONTROLLER_DUALSENSE,
    MOTECH_CONTROLLER_DUALSENSE_EDGE,
    MOTECH_CONTROLLER_SWITCH_PRO,
    MOTECH_CONTROLLER_JOYCON_LEFT,
    MOTECH_CONTROLLER_JOYCON_RIGHT,
    MOTECH_CONTROLLER_JOYCON_PAIR,
    MOTECH_CONTROLLER_SWITCH_N64,
    MOTECH_CONTROLLER_RAPHNET_N64,
    MOTECH_CONTROLLER_STEAM_DECK,
    MOTECH_CONTROLLER_STANDARD,
    MOTECH_CONTROLLER_GENERIC_HID,
    MOTECH_CONTROLLER_KIND_COUNT
} MoTechControllerKind;

/**
 * How the host names the face buttons it reports.
 * @behavior POSITIONAL names a button by its place on the pad. LABELLED names it by its print, so
 * on a pad whose east button reads A the host reports east as south and north as west.
 * @invariant POSITIONAL is 0 and LABELLED is 1.
 */
typedef enum MoTechControllerButtons {
    MOTECH_CONTROLLER_BUTTONS_POSITIONAL = 0,
    MOTECH_CONTROLLER_BUTTONS_LABELLED = 1
} MoTechControllerButtons;

/**
 * What a game needs to know about a pad.
 * @behavior Holds the prompt family, the confirm layout, whether the east button reads A, the gyro
 * and rumble support and the place of the button that confirms.
 * @invariant positional_confirm_button is MOTECH_SEAT_FACE_EAST exactly when confirm_layout is
 * MOTECH_SEAT_EAST_CONFIRM, else MOTECH_SEAT_FACE_SOUTH. has_gyro means a three axis gyro.
 */
typedef struct MoTechControllerProfile {
    MoTechPromptFamily family;
    MoTechSeatLayout confirm_layout;
    bool east_label_a;
    bool has_gyro;
    bool has_rumble;
    MoTechSeatFace positional_confirm_button;
} MoTechControllerProfile;

/**
 * One controller of the table.
 * @behavior Holds the name of the pad, the pad type a gamepad layer reports for it and its profile.
 * @invariant The name is a static string.
 */
typedef struct MoTechControllerType {
    const char *name;
    MoTechPadType pad_type;
    MoTechControllerProfile profile;
} MoTechControllerType;

/**
 * One USB or Bluetooth identity of a controller.
 * @behavior Maps a vendor and product to a controller. With any_product set it matches every
 * product of the vendor.
 * @invariant No two entries of the table match the same vendor and product.
 */
typedef struct MoTechControllerId {
    unsigned vendor;
    unsigned product;
    bool any_product;
    MoTechControllerKind kind;
} MoTechControllerId;

/**
 * The whole controller table.
 * @behavior Holds the controllers, indexed by MoTechControllerKind, and their identities.
 * @invariant The header passes motech_table_check, type_count is MOTECH_CONTROLLER_KIND_COUNT and
 * the arrays are static and read only.
 */
typedef struct MoTechControllerTable {
    MoTechTableHeader table;
    const MoTechControllerType *types MOTECH_COUNTED_BY(type_count);
    size_t type_count;
    const MoTechControllerId *ids MOTECH_COUNTED_BY(id_count);
    size_t id_count;
} MoTechControllerTable;

/**
 * The built in controller table.
 * @behavior Returns the table motech_controller_resolve reads.
 * @invariant The result is never null and lives for the whole program.
 */
[[nodiscard]] MOTECH_NONNULL(const MoTechControllerTable *) motech_controller_table(void);

/**
 * Finds the identity of a vendor and product.
 * @behavior Returns the entry of the table that matches, so a caller can tell a pad the table names
 * from one it knows by type alone.
 * @invariant Returns nullptr for a vendor and product the table does not list. A result is static
 * and read only.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechControllerId *)
    motech_controller_find(unsigned vendor, unsigned product);

/**
 * Resolves a pad to its profile.
 * @behavior A vendor and product on the table win over the pad type. Any other pad takes the
 * controller of its type: a standard pad is the standard gamepad and an unknown pad is generic HID.
 * @invariant Writes out and returns MOTECH_OK, or returns MOTECH_ERR_INVALID and leaves out
 * unchanged for a pad type outside MoTechPadType or a null out.
 */
[[nodiscard]] int motech_controller_resolve(unsigned vendor, unsigned product, int pad_type,
                                            MoTechControllerProfile *out);

/**
 * Maps a reported face button to its meaning, swapping labels at most once.
 * @behavior Turns the reported button into its place on the pad, then applies the confirm layout of
 * the profile. The east A button of a Switch Pro confirms under both namings.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a null profile or out, an
 * unknown naming, button or confirm layout.
 */
[[nodiscard]] int motech_controller_resolve_confirm(const MoTechControllerProfile *profile,
                                                    MoTechControllerButtons naming,
                                                    MoTechSeatFace reported,
                                                    MoTechSeatSemantic *out);

#endif
