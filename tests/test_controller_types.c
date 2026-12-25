#include "motech/controller_types.h"

#include <limits.h>

#include "check.h"

static MoTechControllerProfile resolve(unsigned vendor, unsigned product, int type) {
    MoTechControllerProfile profile = {.family = MOTECH_PROMPT_FAMILY_COUNT};
    CHECK_EQ(motech_controller_resolve(vendor, product, type, &profile), MOTECH_OK);
    return profile;
}

static MoTechSeatSemantic press(const MoTechControllerProfile *profile,
                                MoTechControllerButtons naming, MoTechSeatFace reported) {
    MoTechSeatSemantic meaning = MOTECH_SEAT_ACTION;
    CHECK_EQ(motech_controller_resolve_confirm(profile, naming, reported, &meaning), MOTECH_OK);
    return meaning;
}

static void test_table_shape(void) {
    const MoTechControllerTable *table = motech_controller_table();
    CHECK_EQ(motech_table_check(&table->table, sizeof *table), MOTECH_OK);
    CHECK_EQ(table->type_count, (size_t)MOTECH_CONTROLLER_KIND_COUNT);
    for (size_t i = 0; i < table->type_count; ++i) {
        const MoTechControllerProfile *profile = &table->types[i].profile;
        const bool east = profile->confirm_layout == MOTECH_SEAT_EAST_CONFIRM;
        CHECK(table->types[i].name != nullptr);
        CHECK_EQ(profile->east_label_a, east);
        CHECK_EQ(profile->positional_confirm_button,
                 east ? MOTECH_SEAT_FACE_EAST : MOTECH_SEAT_FACE_SOUTH);
    }
}

/* Each identity resolves to its own row, and its family agrees with prompt detection. */
static void test_every_identity(void) {
    const MoTechControllerTable *table = motech_controller_table();
    for (size_t i = 0; i < table->id_count; ++i) {
        const MoTechControllerId *id = &table->ids[i];
        const MoTechControllerType *type = &table->types[id->kind];
        const MoTechControllerProfile got = resolve(id->vendor, id->product, MOTECH_PAD_UNKNOWN);
        MoTechPromptFamily family = MOTECH_PROMPT_FAMILY_COUNT;
        CHECK_EQ(motech_prompt_detect((int)type->pad_type, id->vendor, id->product,
                                      got.east_label_a, &family),
                 MOTECH_OK);
        CHECK_EQ(got.family, family);
        CHECK_EQ(got.has_gyro, type->profile.has_gyro);
        CHECK_EQ(got.has_rumble, type->profile.has_rumble);
        for (size_t j = i + 1; j < table->id_count; ++j) {
            const MoTechControllerId *other = &table->ids[j];
            CHECK(id->vendor != other->vendor ||
                  (!id->any_product && !other->any_product && id->product != other->product));
        }
    }
}

/* Every vendor and product of the table with the controller it must name. */
static const struct {
    unsigned vendor, product;
    MoTechControllerKind kind;
} k_expected[] = {
    {0x045e, 0x028e, MOTECH_CONTROLLER_XBOX_360},
    {0x045e, 0x02d1, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x02dd, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x02e0, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x02ea, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x02fd, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x0b00, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x0b05, MOTECH_CONTROLLER_XBOX_ONE},
    {0x045e, 0x0b12, MOTECH_CONTROLLER_XBOX_SERIES},
    {0x045e, 0x0b13, MOTECH_CONTROLLER_XBOX_SERIES},
    {0x054c, 0x0268, MOTECH_CONTROLLER_DUALSHOCK_3},
    {0x054c, 0x05c4, MOTECH_CONTROLLER_DUALSHOCK_4},
    {0x054c, 0x09cc, MOTECH_CONTROLLER_DUALSHOCK_4},
    {0x054c, 0x0ce6, MOTECH_CONTROLLER_DUALSENSE},
    {0x054c, 0x0df2, MOTECH_CONTROLLER_DUALSENSE_EDGE},
    {0x057e, 0x2009, MOTECH_CONTROLLER_SWITCH_PRO},
    {0x057e, 0x2006, MOTECH_CONTROLLER_JOYCON_LEFT},
    {0x057e, 0x2007, MOTECH_CONTROLLER_JOYCON_RIGHT},
    {0x057e, 0x2008, MOTECH_CONTROLLER_JOYCON_PAIR},
    {0x057e, 0x2019, MOTECH_CONTROLLER_SWITCH_N64},
    {0x289b, 0x0000, MOTECH_CONTROLLER_RAPHNET_N64},
    {0x28de, 0x1205, MOTECH_CONTROLLER_STEAM_DECK},
};

static void test_expected_identities(void) {
    const MoTechControllerTable *table = motech_controller_table();
    const size_t count = sizeof k_expected / sizeof k_expected[0];
    CHECK_EQ(table->id_count, count);
    for (size_t i = 0; i < count && i < table->id_count; ++i) {
        CHECK_EQ(table->ids[i].vendor, k_expected[i].vendor);
        CHECK_EQ(table->ids[i].product, k_expected[i].product);
        CHECK_EQ(table->ids[i].kind, k_expected[i].kind);
    }
}

static void test_type_fallback(void) {
    CHECK_EQ(resolve(0, 0, MOTECH_PAD_UNKNOWN).family, MOTECH_PROMPT_GENERIC);
    CHECK_EQ(resolve(0, 0, MOTECH_PAD_STANDARD).family, MOTECH_PROMPT_XBOX);
    CHECK_EQ(resolve(0, 0, MOTECH_PAD_PS4).family, MOTECH_PROMPT_PLAYSTATION);
    CHECK_EQ(resolve(0, 0, MOTECH_PAD_NINTENDO_PRO).positional_confirm_button,
             MOTECH_SEAT_FACE_EAST);
    /* the identity wins over the reported type */
    CHECK_EQ(resolve(0x057e, 0x2019, MOTECH_PAD_NINTENDO_PRO).family, MOTECH_PROMPT_CLASSIC);
    CHECK_EQ(resolve(0x289b, 0x1234, MOTECH_PAD_STANDARD).family, MOTECH_PROMPT_CLASSIC);
    CHECK_EQ(resolve(0x28de, 0x1205, MOTECH_PAD_STANDARD).has_gyro, true);
}

static void test_find(void) {
    const MoTechControllerId *pro = motech_controller_find(0x057e, 0x2009);
    CHECK(pro != nullptr && pro->kind == MOTECH_CONTROLLER_SWITCH_PRO);
    CHECK(motech_controller_find(0x289b, 0xffff) != nullptr);
    CHECK(motech_controller_find(0x057e, 0x0000) == nullptr);
    CHECK(motech_controller_find(0, 0) == nullptr);
}

static void test_resolve_refuses(void) {
    MoTechControllerProfile profile = {.family = MOTECH_PROMPT_FAMILY_COUNT};
    CHECK_EQ(motech_controller_resolve(0, 0, -1, &profile), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_controller_resolve(0, 0, MOTECH_PAD_TYPE_COUNT, &profile), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_controller_resolve(0, 0, MOTECH_PAD_PS5, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(profile.family, MOTECH_PROMPT_FAMILY_COUNT);
}

/* Ids at the ends of their range, or with a known id in their low bits, fall back to the type. */
static void test_hostile_identities(void) {
    CHECK_EQ(resolve(UINT_MAX, UINT_MAX, MOTECH_PAD_UNKNOWN).family, MOTECH_PROMPT_GENERIC);
    CHECK_EQ(resolve(0x1057eu, 0x2009, MOTECH_PAD_UNKNOWN).family, MOTECH_PROMPT_GENERIC);
    CHECK_EQ(resolve(0x057e, 0x12009u, MOTECH_PAD_UNKNOWN).family, MOTECH_PROMPT_GENERIC);
    CHECK_EQ(resolve(0, 0x2009, MOTECH_PAD_PS4).family, MOTECH_PROMPT_PLAYSTATION);
    CHECK_EQ(resolve(0x289b, UINT_MAX, MOTECH_PAD_UNKNOWN).family, MOTECH_PROMPT_CLASSIC);
    MoTechControllerProfile profile = {.family = MOTECH_PROMPT_FAMILY_COUNT};
    CHECK_EQ(motech_controller_resolve(0x057e, 0x2009, INT_MIN, &profile), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_controller_resolve(0x057e, 0x2009, INT_MAX, &profile), MOTECH_ERR_INVALID);
    CHECK_EQ(profile.family, MOTECH_PROMPT_FAMILY_COUNT);
}

/* Every pad type without a known identity takes a controller of that pad type. */
static void test_every_pad_type(void) {
    for (int type = MOTECH_PAD_UNKNOWN; type < MOTECH_PAD_TYPE_COUNT; ++type) {
        const MoTechControllerProfile got = resolve(0, 0, type);
        MoTechPromptFamily family = MOTECH_PROMPT_FAMILY_COUNT;
        CHECK_EQ(motech_prompt_detect(type, 0, 0, got.east_label_a, &family), MOTECH_OK);
        CHECK_EQ(got.family, family);
    }
}

/* The physical A of a Switch Pro is east. A host on labels reports it as south. */
static void test_switch_pro_east_confirms_once(void) {
    const MoTechControllerProfile pro = resolve(0x057e, 0x2009, MOTECH_PAD_NINTENDO_PRO);
    const MoTechControllerButtons positional = MOTECH_CONTROLLER_BUTTONS_POSITIONAL;
    const MoTechControllerButtons labelled = MOTECH_CONTROLLER_BUTTONS_LABELLED;
    CHECK_EQ(press(&pro, positional, MOTECH_SEAT_FACE_EAST), MOTECH_SEAT_CONFIRM);
    CHECK_EQ(press(&pro, positional, MOTECH_SEAT_FACE_SOUTH), MOTECH_SEAT_CANCEL);
    CHECK_EQ(press(&pro, positional, MOTECH_SEAT_FACE_WEST), MOTECH_SEAT_ACTION);
    CHECK_EQ(press(&pro, positional, MOTECH_SEAT_FACE_NORTH), MOTECH_SEAT_OPTION);
    CHECK_EQ(press(&pro, labelled, MOTECH_SEAT_FACE_SOUTH), MOTECH_SEAT_CONFIRM);
    CHECK_EQ(press(&pro, labelled, MOTECH_SEAT_FACE_EAST), MOTECH_SEAT_CANCEL);
    CHECK_EQ(press(&pro, labelled, MOTECH_SEAT_FACE_NORTH), MOTECH_SEAT_ACTION);
    CHECK_EQ(press(&pro, labelled, MOTECH_SEAT_FACE_WEST), MOTECH_SEAT_OPTION);
}

static void test_south_pads_never_swap(void) {
    const MoTechControllerProfile xbox = resolve(0x045e, 0x0b12, MOTECH_PAD_XBOXONE);
    for (int naming = MOTECH_CONTROLLER_BUTTONS_POSITIONAL;
         naming <= MOTECH_CONTROLLER_BUTTONS_LABELLED; ++naming) {
        const MoTechControllerButtons names = (MoTechControllerButtons)naming;
        CHECK_EQ(press(&xbox, names, MOTECH_SEAT_FACE_SOUTH), MOTECH_SEAT_CONFIRM);
        CHECK_EQ(press(&xbox, names, MOTECH_SEAT_FACE_EAST), MOTECH_SEAT_CANCEL);
        CHECK_EQ(press(&xbox, names, MOTECH_SEAT_FACE_WEST), MOTECH_SEAT_ACTION);
    }
}

static void test_confirm_refuses(void) {
    const MoTechControllerProfile pro = resolve(0x057e, 0x2009, MOTECH_PAD_NINTENDO_PRO);
    const MoTechControllerButtons labelled = MOTECH_CONTROLLER_BUTTONS_LABELLED;
    MoTechSeatSemantic meaning = MOTECH_SEAT_ACTION;
    CHECK_EQ(motech_controller_resolve_confirm(nullptr, labelled, MOTECH_SEAT_FACE_EAST, &meaning),
             MOTECH_ERR_INVALID);
    /* every byte set makes a value outside both enums without a cast of a constant */
    MoTechControllerButtons naming;
    MoTechSeatFace face;
    memset(&naming, 0x7f, sizeof naming);
    memset(&face, 0x7f, sizeof face);
    CHECK_EQ(motech_controller_resolve_confirm(&pro, naming, MOTECH_SEAT_FACE_EAST, &meaning),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_controller_resolve_confirm(&pro, labelled, face, &meaning), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_controller_resolve_confirm(&pro, labelled, MOTECH_SEAT_FACE_EAST, nullptr),
             MOTECH_ERR_INVALID);
    MoTechControllerProfile broken = pro;
    memset(&broken.confirm_layout, 0x7f, sizeof broken.confirm_layout);
    CHECK_EQ(motech_controller_resolve_confirm(&broken, labelled, MOTECH_SEAT_FACE_EAST, &meaning),
             MOTECH_ERR_INVALID);
    CHECK_EQ(meaning, MOTECH_SEAT_ACTION);
}

int main(void) {
    test_begin();
    test_table_shape();
    test_every_identity();
    test_expected_identities();
    test_type_fallback();
    test_find();
    test_resolve_refuses();
    test_hostile_identities();
    test_every_pad_type();
    test_switch_pro_east_confirms_once();
    test_south_pads_never_swap();
    test_confirm_refuses();
    return test_finish();
}
