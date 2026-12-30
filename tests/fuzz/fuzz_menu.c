#include <math.h>
#include <stdlib.h>

#include "fuzz.h"
#include "motech/ui.h"
#include "motech/ui_screen.h"

/* Nested menu pages: a player opens, leaves and closes pages at any time and frame rate. */

/* More page ids than the stack has room for, so it also fills up. */
enum { PAGE_IDS = MOTECH_UI_STACK_MAX + 2 };
enum { ACTION_BACK = PAGE_IDS, ACTION_CLOSE, ACTION_WAIT, ACTION_COUNT };

constexpr float SURFACE_MOST = 100000.0F;

static const MoTechUiScreenSlot SLOTS[] = {
    {1, MOTECH_UI_REGION_CENTER, {0.05F, 0.05F, 0.05F, 0.05F}, {MOTECH_UI_REGION_FILL, 1.0F, 1.0F}},
};
static const MoTechUiScreenType SCREEN = {
    .framing = MOTECH_UI_FRAMING_SURFACE,
    .borders = {0.2F, 0.2F, 0.2F, 0.2F},
    .slots = SLOTS,
    .slot_count = sizeof SLOTS / sizeof SLOTS[0],
    .enter_seconds = 0.5,
    .exit_seconds = 0.25,
};

typedef struct Menu {
    MoTechUiStack stack;
    const char *broken;
} Menu;

/* The first four bytes are the size of the surface. A side of 0 has no screen. */
static void *open_menu(MoTechFuzzBytes *setup) {
    float width = motech_fuzz_unit(setup) * SURFACE_MOST;
    float height = motech_fuzz_unit(setup) * SURFACE_MOST;
    MoTechUiScreenLayout layout = {0};
    if (motech_ui_screen_resolve(&SCREEN, width, height, &layout) != MOTECH_OK) {
        return nullptr;
    }
    Menu *menu = (Menu *)calloc(1, sizeof *menu);
    if (menu == nullptr) {
        abort();
    }
    MoTechUiRegionSlots slots = {0};
    if (motech_ui_screen_slot(&SCREEN, &layout, SLOTS[0].id, &slots) != MOTECH_OK) {
        menu->broken = "a slot of the screen has a place";
    }
    return menu;
}

/* Does the action of a step and returns its status. The sticks give the durations of a page. */
static int act(Menu *menu, const MoTechFuzzStep *step) {
    switch (step->action) {
    case ACTION_BACK:
        return motech_ui_stack_pop(&menu->stack);
    case ACTION_CLOSE:
        motech_ui_stack_close(&menu->stack);
        return MOTECH_OK;
    case ACTION_WAIT:
        return MOTECH_OK;
    default:
        return motech_ui_stack_push(&menu->stack, step->action, fabs((double)step->axes[0]),
                                    fabs((double)step->axes[1]));
    }
}

static void step_menu(void *world, const MoTechFuzzStep *step) {
    Menu *menu = (Menu *)world;
    if (act(menu, step) == MOTECH_ERR_INVALID) {
        menu->broken = "a finite duration is valid";
    }
    if (motech_ui_stack_advance(&menu->stack, step->seconds) != MOTECH_OK) {
        menu->broken = "a stack takes any time that is not negative";
    }
}

static bool in_unit(double value) {
    return value >= 0.0 && value <= 1.0;
}

static const char *broken_entry(const MoTechUiStack *stack, size_t at) {
    const MoTechUiStackEntry *entry = &stack->entries[at];
    if (entry->page.phase == MOTECH_UI_CLOSED) {
        return "no entry is shut";
    }
    if (!in_unit(entry->page.progress) || !in_unit((double)motech_ui_page_value(&entry->page)) ||
        !in_unit((double)motech_ui_stack_cover(stack, at))) {
        return "a page is shown from 0 to 1";
    }
    for (size_t i = 0; i < at; i++) {
        if (stack->entries[i].id == entry->id) {
            return "no two entries share an id";
        }
    }
    return nullptr;
}

static const char *broken_menu(const void *world) {
    const Menu *menu = (const Menu *)world;
    if (menu->stack.count > MOTECH_UI_STACK_MAX) {
        return "the stack keeps its size";
    }
    const char *broken = menu->broken;
    for (size_t i = 0; broken == nullptr && i < menu->stack.count; i++) {
        broken = broken_entry(&menu->stack, i);
    }
    return broken;
}

static const MoTechFuzzDriver DRIVER = {.actions = ACTION_COUNT,
                                        .buttons = 1,
                                        .open = open_menu,
                                        .step = step_menu,
                                        .broken = broken_menu,
                                        .close = free};
const MoTechFuzzTarget motech_fuzz_target = {.driver = &DRIVER};
