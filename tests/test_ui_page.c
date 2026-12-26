#include "check.h"
#include "motech/ui.h"

static const uint32_t RATES[] = {30, 60, 144, 240, 1000, 2000};
constexpr size_t RATE_COUNT = sizeof RATES / sizeof RATES[0];

static void check_rect(MoTechRect r, double x, double y, double w, double h) {
    CHECK_NEAR(r.x, x, 1e-4);
    CHECK_NEAR(r.y, y, 1e-4);
    CHECK_NEAR(r.w, w, 1e-4);
    CHECK_NEAR(r.h, h, 1e-4);
}

static void run_page(MoTechUiPage *page, uint32_t hz, uint32_t steps) {
    for (uint32_t i = 0; i < steps; i++) {
        CHECK_EQ(motech_ui_page_advance(page, 1.0 / hz), MOTECH_OK);
    }
}

/* Half a second in and out ends on the same frame of time at every rate. */
static void test_rates(void) {
    for (size_t i = 0; i < RATE_COUNT; i++) {
        uint32_t hz = RATES[i];
        MoTechUiPage page;
        CHECK_EQ(motech_ui_page_init(&page, 0.5, 0.5), MOTECH_OK);
        CHECK_EQ(page.phase, MOTECH_UI_CLOSED);
        motech_ui_page_open(&page);
        uint32_t quarter = hz / 4;
        run_page(&page, hz, quarter);
        CHECK_EQ(page.phase, MOTECH_UI_ENTER);
        CHECK_NEAR(page.progress, quarter * 2.0 / hz, 1e-9);
        run_page(&page, hz, hz / 2 - quarter);
        CHECK_EQ(page.phase, MOTECH_UI_OPEN);
        CHECK_EQ(motech_ui_page_value(&page), 1.0f);
        motech_ui_page_close(&page);
        run_page(&page, hz, hz / 2 - 1);
        CHECK_EQ(page.phase, MOTECH_UI_EXIT);
        run_page(&page, hz, 1);
        CHECK_EQ(page.phase, MOTECH_UI_CLOSED);
        CHECK_EQ(motech_ui_page_value(&page), 0.0f);
    }
}

/* A turn around keeps the value, both ways and with unequal durations. */
static void test_reversal(void) {
    MoTechUiPage page;
    CHECK_EQ(motech_ui_page_init(&page, 1.0, 0.25), MOTECH_OK);
    motech_ui_page_open(&page);
    CHECK_EQ(motech_ui_page_advance(&page, 0.75), MOTECH_OK);
    float held = motech_ui_page_value(&page);
    motech_ui_page_close(&page);
    CHECK_EQ(page.phase, MOTECH_UI_EXIT);
    CHECK_EQ(motech_ui_page_value(&page), held);
    CHECK_EQ(motech_ui_page_advance(&page, 0.125), MOTECH_OK);
    CHECK_NEAR(page.progress, 0.25, 1e-12);
    held = motech_ui_page_value(&page);
    motech_ui_page_open(&page);
    CHECK_EQ(page.phase, MOTECH_UI_ENTER);
    CHECK_EQ(motech_ui_page_value(&page), held);
    CHECK_EQ(motech_ui_page_advance(&page, (double)INFINITY), MOTECH_OK);
    CHECK_EQ(page.phase, MOTECH_UI_OPEN);
    motech_ui_page_open(&page);
    CHECK_EQ(page.phase, MOTECH_UI_OPEN);
}

static void test_page_edges(void) {
    MoTechUiPage page = {0};
    CHECK_EQ(motech_ui_page_init(&page, -1.0, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_page_init(&page, 1.0, (double)NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_page_init(&page, (double)INFINITY, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(page.enter_seconds, 0.0);
    CHECK_EQ(motech_ui_page_init(&page, 0.0, 0.0), MOTECH_OK);
    motech_ui_page_close(&page);
    CHECK_EQ(page.phase, MOTECH_UI_CLOSED);
    motech_ui_page_open(&page);
    CHECK_EQ(page.phase, MOTECH_UI_OPEN);
    motech_ui_page_close(&page);
    CHECK_EQ(page.phase, MOTECH_UI_CLOSED);
    CHECK_EQ(motech_ui_page_init(&page, 1.0, 1.0), MOTECH_OK);
    motech_ui_page_open(&page);
    CHECK_EQ(motech_ui_page_advance(&page, -0.1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_page_advance(&page, (double)NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(page.progress, 0.0);
    /* shut again before any time passed */
    motech_ui_page_close(&page);
    CHECK_EQ(page.phase, MOTECH_UI_CLOSED);
}

static void test_stack(void) {
    MoTechUiStack stack = {0};
    CHECK_EQ(motech_ui_stack_pop(&stack), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_ui_stack_push(&stack, 1, 0.0, 0.5), MOTECH_OK);
    CHECK_EQ(motech_ui_stack_push(&stack, 2, 0.5, 0.5), MOTECH_OK);
    CHECK_EQ(motech_ui_stack_push(&stack, 2, 0.5, 0.5), MOTECH_ERR_EXISTS);
    CHECK_EQ(motech_ui_stack_push(&stack, 3, -1.0, 0.5), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ui_stack_advance(&stack, -1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(stack.count, 2);
    /* the parent is covered as much as the child is shown */
    CHECK_EQ(motech_ui_stack_advance(&stack, 0.25), MOTECH_OK);
    CHECK_NEAR(motech_ui_stack_cover(&stack, 0), 0.5, 1e-6);
    CHECK_EQ(motech_ui_stack_cover(&stack, 1), 0.0f);
    CHECK_EQ(motech_ui_stack_cover(&stack, SIZE_MAX), 0.0f);
    /* a pop turned back by a push keeps its place in time */
    CHECK_EQ(motech_ui_stack_pop(&stack), MOTECH_OK);
    CHECK_EQ(stack.entries[1].page.phase, MOTECH_UI_EXIT);
    CHECK_EQ(motech_ui_stack_push(&stack, 2, 0.5, 0.5), MOTECH_OK);
    CHECK_EQ(stack.count, 2);
    CHECK_EQ(stack.entries[1].page.phase, MOTECH_UI_ENTER);
    CHECK_NEAR(stack.entries[1].page.progress, 0.5, 1e-12);
    /* two pops in a row close two levels */
    CHECK_EQ(motech_ui_stack_pop(&stack), MOTECH_OK);
    CHECK_EQ(motech_ui_stack_pop(&stack), MOTECH_OK);
    CHECK_EQ(motech_ui_stack_pop(&stack), MOTECH_ERR_NOT_FOUND);
    /* a page that turns back below an exiting one moves to the top */
    CHECK_EQ(motech_ui_stack_push(&stack, 1, 0.5, 0.5), MOTECH_OK);
    CHECK_EQ(stack.entries[1].id, 1);
    CHECK_EQ(motech_ui_stack_advance(&stack, 0.5), MOTECH_OK);
    CHECK_EQ(stack.count, 1);
    CHECK_EQ(stack.entries[0].id, 1);
    CHECK_EQ(stack.entries[0].page.phase, MOTECH_UI_OPEN);
}

static void test_stack_full_and_close(void) {
    MoTechUiStack stack = {0};
    for (uint32_t id = 0; id < MOTECH_UI_STACK_MAX; id++) {
        CHECK_EQ(motech_ui_stack_push(&stack, id, 0.0, id % 2 ? 0.5 : 0.0), MOTECH_OK);
    }
    CHECK_EQ(motech_ui_stack_push(&stack, 100, 0.0, 0.0), MOTECH_ERR_FULL);
    motech_ui_stack_close(&stack);
    CHECK_EQ(stack.count, MOTECH_UI_STACK_MAX / 2);
    CHECK_EQ(stack.entries[0].id, 1);
    CHECK_EQ(motech_ui_stack_advance(&stack, 0.5), MOTECH_OK);
    CHECK_EQ(stack.count, 0);
}

static void test_shapes(void) {
    MoTechRect screen = {0, 0, 100, 50};
    MoTechRect rest = {10, 20, 30, 10};
    check_rect(motech_ui_slide_rect(rest, screen, MOTECH_UI_EDGE_LEFT, 0), -30, 20, 30, 10);
    check_rect(motech_ui_slide_rect(rest, screen, MOTECH_UI_EDGE_RIGHT, 0), 100, 20, 30, 10);
    check_rect(motech_ui_slide_rect(rest, screen, MOTECH_UI_EDGE_TOP, 0), 10, -10, 30, 10);
    check_rect(motech_ui_slide_rect(rest, screen, MOTECH_UI_EDGE_BOTTOM, 0), 10, 50, 30, 10);
    check_rect(motech_ui_slide_rect(rest, screen, MOTECH_UI_EDGE_LEFT, 0.5f), -10, 20, 30, 10);
    check_rect(motech_ui_slide_rect(rest, screen, MOTECH_UI_EDGE_TOP, 2.0f), 10, 20, 30, 10);

    MoTechRect out[2];
    motech_ui_door_rects(screen, MOTECH_UI_DOORS_SIDEWAYS, 0, out);
    check_rect(out[0], 0, 0, 50, 50);
    check_rect(out[1], 50, 0, 50, 50);
    motech_ui_door_rects(screen, MOTECH_UI_DOORS_SIDEWAYS, 1, out);
    check_rect(out[0], -50, 0, 50, 50);
    check_rect(out[1], 100, 0, 50, 50);
    motech_ui_door_rects(screen, MOTECH_UI_DOORS_UPRIGHT, 0.5f, out);
    check_rect(out[0], 0, -12.5, 100, 25);
    check_rect(out[1], 0, 37.5, 100, 25);

    check_rect(motech_ui_expand_rect(rest, 0.5f, 0), 17.5, 25, 15, 0);
    check_rect(motech_ui_expand_rect(rest, 1, 1), 10, 20, 30, 10);
    check_rect(motech_ui_expand_rect(rest, NAN, 1), 25, 20, 0, 10);

    CHECK_EQ(motech_ui_stage(0.25f, 0.5f, 1.0f), 0.0f);
    CHECK_EQ(motech_ui_stage(0.75f, 0.5f, 1.0f), 0.5f);
    CHECK_EQ(motech_ui_stage(1.0f, 0.0f, 0.5f), 1.0f);
    CHECK_EQ(motech_ui_stage(0.4f, 0.5f, 0.5f), 0.0f);
    CHECK_EQ(motech_ui_stage(0.5f, 0.5f, 0.5f), 1.0f);
}

int main(void) {
    test_begin();
    test_rates();
    test_reversal();
    test_page_edges();
    test_stack();
    test_stack_full_and_close();
    test_shapes();
    return test_finish();
}
