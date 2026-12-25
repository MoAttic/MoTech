#include "check.h"
#include "motech/ui_screen.h"

enum { SLOT_TITLE = 1, SLOT_LIST, SLOT_HINT };
enum { CUE_IN = 7, CUE_OUT = 9 };

static const MoTechUiScreenSlot SLOTS[] = {
    {SLOT_TITLE, MOTECH_UI_REGION_TOP, {}, {MOTECH_UI_REGION_FIXED, 0.5f, 0.1f}},
    {SLOT_LIST,
     MOTECH_UI_REGION_CENTER,
     {0.05f, 0.05f, 0.05f, 0.05f},
     {MOTECH_UI_REGION_FILL, 1.0f, 1.0f}},
    {SLOT_HINT, MOTECH_UI_REGION_BOTTOM_RIGHT, {}, {MOTECH_UI_REGION_FIXED, 0.1f, 0.05f}},
};

static const MoTechUiScreenType MENU = {
    .framing = MOTECH_UI_FRAMING_SURFACE,
    .borders = {0.2f, 0.2f, 0.2f, 0.2f},
    .slots = SLOTS,
    .slot_count = sizeof SLOTS / sizeof SLOTS[0],
    .enter_seconds = 0.5,
    .exit_seconds = 0.25,
    .enter_cue = CUE_IN,
    .exit_cue = CUE_OUT,
};

static void check_rect(MoTechRect r, double x, double y, double w, double h) {
    CHECK_NEAR(r.x, x, 1e-3);
    CHECK_NEAR(r.y, y, 1e-3);
    CHECK_NEAR(r.w, w, 1e-3);
    CHECK_NEAR(r.h, h, 1e-3);
}

static MoTechRect slot_rect(const MoTechUiScreenLayout *layout, uint32_t id) {
    MoTechUiRegionSlots slots = {0};
    CHECK_EQ(motech_ui_screen_slot(&MENU, layout, id, &slots), MOTECH_OK);
    return slots.first;
}

/* Wide, tall and very wide surfaces keep every corner and content shape. */
static void test_shapes_hold(void) {
    static const float SIZES[][2] = {{1600, 900}, {900, 1600}, {100000, 1000}, {1000, 100000}};
    for (size_t i = 0; i < sizeof SIZES / sizeof SIZES[0]; i++) {
        MoTechUiScreenLayout layout;
        CHECK_EQ(motech_ui_screen_resolve(&MENU, SIZES[i][0], SIZES[i][1], &layout), MOTECH_OK);
        CHECK_EQ(layout.unit, fminf(SIZES[i][0], SIZES[i][1]));
        MoTechRect corner = layout.cells[MOTECH_UI_REGION_TOP_LEFT];
        CHECK_NEAR(corner.w, corner.h, 1e-3);
        CHECK_NEAR(corner.w, layout.unit * 0.2f, 1e-3);
        MoTechRect list = slot_rect(&layout, SLOT_LIST);
        CHECK_NEAR(list.w, list.h, 1e-2);
        MoTechRect title = slot_rect(&layout, SLOT_TITLE);
        CHECK_NEAR(title.w, title.h * 5.0f, 1e-2);
    }
}

static void test_slot_resolution(void) {
    MoTechUiScreenLayout layout;
    CHECK_EQ(motech_ui_screen_resolve(&MENU, 2000, 1000, &layout), MOTECH_OK);
    check_rect(layout.frame, 0, 0, 2000, 1000);
    check_rect(layout.cells[MOTECH_UI_REGION_CENTER], 200, 200, 1600, 600);
    check_rect(slot_rect(&layout, SLOT_TITLE), 750, 0, 500, 100);
    check_rect(slot_rect(&layout, SLOT_LIST), 750, 250, 500, 500);
    check_rect(slot_rect(&layout, SLOT_HINT), 1900, 950, 100, 50);
    MoTechUiRegionSlots slots = {0};
    CHECK_EQ(motech_ui_screen_slot(&MENU, &layout, 99, &slots), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_ui_screen_slot(&MENU, nullptr, SLOT_LIST, &slots), MOTECH_ERR_INVALID);
}

static void test_framings(void) {
    MoTechUiScreenType type = MENU;
    MoTechUiScreenLayout layout;
    type.framing = MOTECH_UI_FRAMING_SAFE;
    type.safe_percent = 10;
    CHECK_EQ(motech_ui_screen_resolve(&type, 1000, 500, &layout), MOTECH_OK);
    check_rect(layout.frame, 100, 50, 800, 400);
    type.framing = MOTECH_UI_FRAMING_COLUMN;
    type.max_aspect = 1.0f;
    CHECK_EQ(motech_ui_screen_resolve(&type, 1000, 500, &layout), MOTECH_OK);
    check_rect(layout.frame, 300, 50, 400, 400);
}

static void refused(MoTechUiScreenType type) {
    MoTechUiScreenLayout layout = {.unit = 3.0f};
    CHECK_EQ(motech_ui_screen_check(&type), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_screen_resolve(&type, 100, 100, &layout), MOTECH_ERR_INVALID);
    CHECK_EQ(layout.unit, 3.0f);
}

static void test_refusals(void) {
    CHECK_EQ(motech_ui_screen_check(&MENU), MOTECH_OK);
    CHECK_EQ(motech_ui_screen_check(nullptr), MOTECH_ERR_INVALID);
    MoTechUiScreenType type = MENU;
    type.safe_percent = 5;
    refused(type);
    type = MENU;
    type.framing = MOTECH_UI_FRAMING_COLUMN;
    refused(type);
    type = MENU;
    type.borders.left = 0.6f;
    refused(type);
    type = MENU;
    type.exit_seconds = -1.0;
    refused(type);
    type = MENU;
    type.slots = nullptr;
    refused(type);
    MoTechUiScreenSlot twice[] = {SLOTS[0], SLOTS[0]};
    type = MENU;
    type.slots = twice;
    type.slot_count = 2;
    refused(type);
    twice[1].id = SLOT_HINT;
    CHECK_EQ(motech_ui_screen_check(&type), MOTECH_OK);
    twice[1].content.policy = MOTECH_UI_REGION_STRETCH;
    refused(type);
    MoTechUiScreenLayout layout;
    CHECK_EQ(motech_ui_screen_resolve(&MENU, 0, 100, &layout), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_screen_resolve(&MENU, 100, NAN, &layout), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_screen_resolve(&MENU, 100, 100, nullptr), MOTECH_ERR_INVALID);
}

/* One life with reversals both ways, counting the cues of each id. */
static void play_life(const MoTechUiScreenType *type, int *in, int *out, int *any) {
    MoTechUiPage page;
    CHECK_EQ(motech_ui_page_init(&page, type->enter_seconds, type->exit_seconds), MOTECH_OK);
    /* 1 opens, 0 closes, in an order that repeats each and turns around both ways */
    static const int ORDER[] = {0, 1, 1, 0, 0, 1, 0, 1, 0};
    for (size_t i = 0; i < sizeof ORDER / sizeof ORDER[0]; i++) {
        uint32_t cue =
            ORDER[i] ? motech_ui_screen_open(type, &page) : motech_ui_screen_close(type, &page);
        *any += cue != MOTECH_UI_SCREEN_SILENT;
        *in += cue == CUE_IN;
        *out += cue == CUE_OUT;
        for (int step = 0; step < 200; step++) {
            MoTechUiPhase before = page.phase;
            CHECK_EQ(motech_ui_page_advance(&page, 1.0 / 2000.0), MOTECH_OK);
            *any += motech_ui_screen_cue(type, before, page.phase) != MOTECH_UI_SCREEN_SILENT;
        }
    }
    for (int step = 0; step < 1000; step++) {
        MoTechUiPhase before = page.phase;
        CHECK_EQ(motech_ui_page_advance(&page, 1.0 / 2000.0), MOTECH_OK);
        *any += motech_ui_screen_cue(type, before, page.phase) != MOTECH_UI_SCREEN_SILENT;
    }
    CHECK_EQ(page.phase, MOTECH_UI_CLOSED);
}

static void test_cues(void) {
    int in = 0, out = 0, any = 0;
    play_life(&MENU, &in, &out, &any);
    CHECK_EQ(in, 3);
    CHECK_EQ(out, 3);
    CHECK_EQ(any, 6);

    /* a boot screen declares no cue and stays silent through the same life */
    MoTechUiScreenType boot = MENU;
    boot.enter_cue = MOTECH_UI_SCREEN_SILENT;
    boot.exit_cue = MOTECH_UI_SCREEN_SILENT;
    in = out = any = 0;
    play_life(&boot, &in, &out, &any);
    CHECK_EQ(any, 0);
    boot.enter_seconds = 0.0;
    boot.exit_seconds = 0.0;
    play_life(&boot, &in, &out, &any);
    CHECK_EQ(any, 0);

    /* an instant screen still sounds each change once */
    MoTechUiScreenType instant = MENU;
    instant.enter_seconds = 0.0;
    instant.exit_seconds = 0.0;
    CHECK_EQ(motech_ui_screen_cue(&instant, MOTECH_UI_CLOSED, MOTECH_UI_OPEN), CUE_IN);
    CHECK_EQ(motech_ui_screen_cue(&instant, MOTECH_UI_OPEN, MOTECH_UI_CLOSED), CUE_OUT);
}

int main(void) {
    test_begin();
    test_shapes_hold();
    test_slot_resolution();
    test_framings();
    test_refusals();
    test_cues();
    return test_finish();
}
