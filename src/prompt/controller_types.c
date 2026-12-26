#include "motech/controller_types.h"

/* A pad whose east button reads A confirms with it. Every other pad confirms with south. */
#define EAST_A(family, gyro, rumble)                                                               \
    {(family), MOTECH_SEAT_EAST_CONFIRM, true, (gyro), (rumble), MOTECH_SEAT_FACE_EAST}
#define SOUTH(family, gyro, rumble)                                                                \
    {(family), MOTECH_SEAT_SOUTH_CONFIRM, false, (gyro), (rumble), MOTECH_SEAT_FACE_SOUTH}

static const MoTechControllerType k_types[MOTECH_CONTROLLER_KIND_COUNT] = {
    [MOTECH_CONTROLLER_XBOX_360] = {"Xbox 360", MOTECH_PAD_XBOX360,
                                    SOUTH(MOTECH_PROMPT_XBOX, false, true)},
    [MOTECH_CONTROLLER_XBOX_ONE] = {"Xbox One", MOTECH_PAD_XBOXONE,
                                    SOUTH(MOTECH_PROMPT_XBOX, false, true)},
    [MOTECH_CONTROLLER_XBOX_SERIES] = {"Xbox Series", MOTECH_PAD_XBOXONE,
                                       SOUTH(MOTECH_PROMPT_XBOX, false, true)},
    [MOTECH_CONTROLLER_DUALSHOCK_3] = {"DualShock 3", MOTECH_PAD_PS3,
                                       SOUTH(MOTECH_PROMPT_PLAYSTATION, false, true)},
    [MOTECH_CONTROLLER_DUALSHOCK_4] = {"DualShock 4", MOTECH_PAD_PS4,
                                       SOUTH(MOTECH_PROMPT_PLAYSTATION, true, true)},
    [MOTECH_CONTROLLER_DUALSENSE] = {"DualSense", MOTECH_PAD_PS5,
                                     SOUTH(MOTECH_PROMPT_PLAYSTATION, true, true)},
    [MOTECH_CONTROLLER_DUALSENSE_EDGE] = {"DualSense Edge", MOTECH_PAD_PS5,
                                          SOUTH(MOTECH_PROMPT_PLAYSTATION, true, true)},
    [MOTECH_CONTROLLER_SWITCH_PRO] = {"Nintendo Switch Pro", MOTECH_PAD_NINTENDO_PRO,
                                      EAST_A(MOTECH_PROMPT_NINTENDO, true, true)},
    [MOTECH_CONTROLLER_JOYCON_LEFT] = {"Joy-Con L", MOTECH_PAD_JOYCON_LEFT,
                                       EAST_A(MOTECH_PROMPT_NINTENDO, true, true)},
    [MOTECH_CONTROLLER_JOYCON_RIGHT] = {"Joy-Con R", MOTECH_PAD_JOYCON_RIGHT,
                                        EAST_A(MOTECH_PROMPT_NINTENDO, true, true)},
    [MOTECH_CONTROLLER_JOYCON_PAIR] = {"Joy-Con Pair", MOTECH_PAD_JOYCON_PAIR,
                                       EAST_A(MOTECH_PROMPT_NINTENDO, true, true)},
    [MOTECH_CONTROLLER_SWITCH_N64] = {"Switch N64 Online", MOTECH_PAD_NINTENDO_PRO,
                                      SOUTH(MOTECH_PROMPT_CLASSIC, false, true)},
    [MOTECH_CONTROLLER_RAPHNET_N64] = {"Raphnet N64", MOTECH_PAD_STANDARD,
                                       SOUTH(MOTECH_PROMPT_CLASSIC, false, true)},
    [MOTECH_CONTROLLER_STEAM_DECK] = {"Steam Deck", MOTECH_PAD_STANDARD,
                                      SOUTH(MOTECH_PROMPT_XBOX, true, true)},
    [MOTECH_CONTROLLER_STANDARD] = {"Standard Gamepad", MOTECH_PAD_STANDARD,
                                    SOUTH(MOTECH_PROMPT_XBOX, false, false)},
    [MOTECH_CONTROLLER_GENERIC_HID] = {"Generic HID", MOTECH_PAD_UNKNOWN,
                                       SOUTH(MOTECH_PROMPT_GENERIC, false, false)},
};

static const MoTechControllerId k_ids[] = {
    {0x045e, 0x028e, false, MOTECH_CONTROLLER_XBOX_360},
    {0x045e, 0x02d1, false, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x02dd, false, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x02e0, false, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x02ea, false, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x02fd, false, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x0b00, false, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x0b05, false, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x0b12, false, MOTECH_CONTROLLER_XBOX_SERIES},
    {0x045e, 0x0b13, false, MOTECH_CONTROLLER_XBOX_SERIES},
    {0x054c, 0x0268, false, MOTECH_CONTROLLER_DUALSHOCK_3},
    {0x054c, 0x05c4, false, MOTECH_CONTROLLER_DUALSHOCK_4},
    {0x054c, 0x09cc, false, MOTECH_CONTROLLER_DUALSHOCK_4},
    {0x054c, 0x0ce6, false, MOTECH_CONTROLLER_DUALSENSE},
    {0x054c, 0x0df2, false, MOTECH_CONTROLLER_DUALSENSE_EDGE},
    {0x057e, 0x2009, false, MOTECH_CONTROLLER_SWITCH_PRO},
    {0x057e, 0x2006, false, MOTECH_CONTROLLER_JOYCON_LEFT},
    {0x057e, 0x2007, false, MOTECH_CONTROLLER_JOYCON_RIGHT},
    {0x057e, 0x2008, false, MOTECH_CONTROLLER_JOYCON_PAIR},
    {0x057e, 0x2019, false, MOTECH_CONTROLLER_SWITCH_N64},
    {0x289b, 0x0000, true, MOTECH_CONTROLLER_RAPHNET_N64},
    {0x28de, 0x1205, false, MOTECH_CONTROLLER_STEAM_DECK},
};

static const MoTechControllerTable k_table = {
    MOTECH_TABLE_HEADER(MoTechControllerTable),
    k_types,
    MOTECH_CONTROLLER_KIND_COUNT,
    k_ids,
    sizeof k_ids / sizeof k_ids[0],
};

/* The controller of a pad whose identity is not on the table. */
static const MoTechControllerKind k_type_kinds[MOTECH_PAD_TYPE_COUNT] = {
    [MOTECH_PAD_UNKNOWN] = MOTECH_CONTROLLER_GENERIC_HID,
    [MOTECH_PAD_STANDARD] = MOTECH_CONTROLLER_STANDARD,
    [MOTECH_PAD_XBOX360] = MOTECH_CONTROLLER_XBOX_360,
    [MOTECH_PAD_XBOXONE] = MOTECH_CONTROLLER_XBOX_ONE,
    [MOTECH_PAD_PS3] = MOTECH_CONTROLLER_DUALSHOCK_3,
    [MOTECH_PAD_PS4] = MOTECH_CONTROLLER_DUALSHOCK_4,
    [MOTECH_PAD_PS5] = MOTECH_CONTROLLER_DUALSENSE,
    [MOTECH_PAD_NINTENDO_PRO] = MOTECH_CONTROLLER_SWITCH_PRO,
    [MOTECH_PAD_JOYCON_LEFT] = MOTECH_CONTROLLER_JOYCON_LEFT,
    [MOTECH_PAD_JOYCON_RIGHT] = MOTECH_CONTROLLER_JOYCON_RIGHT,
    [MOTECH_PAD_JOYCON_PAIR] = MOTECH_CONTROLLER_JOYCON_PAIR,
};

const MoTechControllerTable *motech_controller_table(void) {
    return &k_table;
}

const MoTechControllerId *motech_controller_find(unsigned vendor, unsigned product) {
    for (size_t i = 0; i < k_table.id_count; ++i) {
        const MoTechControllerId *id = &k_ids[i];
        bool product_matches = id->any_product || product == id->product;
        if (vendor == id->vendor && product_matches) {
            return id;
        }
    }
    return nullptr;
}

int motech_controller_resolve(unsigned vendor, unsigned product, int pad_type,
                              MoTechControllerProfile *out) {
    if (!out || pad_type < 0 || pad_type >= (int)MOTECH_PAD_TYPE_COUNT) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechControllerId *id = motech_controller_find(vendor, product);
    *out = k_types[id ? id->kind : k_type_kinds[pad_type]].profile;
    return MOTECH_OK;
}

/** Gives the place of a button that a host named by its print on an east A pad. */
static MoTechSeatFace unswapped(MoTechSeatFace face) {
    switch (face) {
    case MOTECH_SEAT_FACE_SOUTH:
        return MOTECH_SEAT_FACE_EAST;
    case MOTECH_SEAT_FACE_EAST:
        return MOTECH_SEAT_FACE_SOUTH;
    case MOTECH_SEAT_FACE_WEST:
        return MOTECH_SEAT_FACE_NORTH;
    case MOTECH_SEAT_FACE_NORTH:
        return MOTECH_SEAT_FACE_WEST;
    default:
        return face;
    }
}

int motech_controller_resolve_confirm(const MoTechControllerProfile *profile,
                                      MoTechControllerButtons naming, MoTechSeatFace reported,
                                      MoTechSeatSemantic *out) {
    bool unknown_naming = naming != MOTECH_CONTROLLER_BUTTONS_POSITIONAL &&
                          naming != MOTECH_CONTROLLER_BUTTONS_LABELLED;
    if (!profile || unknown_naming) {
        return MOTECH_ERR_INVALID;
    }
    const bool swap = naming == MOTECH_CONTROLLER_BUTTONS_LABELLED && profile->east_label_a;
    return motech_seat_semantic(profile->confirm_layout, swap ? unswapped(reported) : reported,
                                out);
}
