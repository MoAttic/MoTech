#include "check.h"
#include "fuzz.h"

/* What the fake game saw. A test resets it before each run. */
typedef struct Seen {
    int opened;
    int closed;
    uint64_t steps;
    uint8_t setup;
    MoTechFuzzStep last;
    uint64_t break_at; /* the rule breaks once so many steps ran */
} Seen;

static Seen g_seen;

static void *fake_open(MoTechFuzzBytes *setup) {
    g_seen.setup = motech_fuzz_byte(setup);
    if (g_seen.setup == UINT8_MAX) {
        return nullptr;
    }
    g_seen.opened++;
    return &g_seen;
}

static void fake_step(void *world, const MoTechFuzzStep *step) {
    Seen *seen = (Seen *)world;
    CHECK_EQ(step->index, seen->steps);
    seen->last = *step;
    seen->steps++;
}

static const char *fake_broken(const void *world) {
    const Seen *seen = (const Seen *)world;
    return seen->steps >= seen->break_at ? "fake rule" : nullptr;
}

static void fake_close(void *world) {
    ((Seen *)world)->closed++;
}

static const char *fake_parse(const uint8_t *bytes, size_t size) {
    return size > 0 && bytes[0] == '!' ? "no bang" : nullptr;
}

static const MoTechFuzzParser PARSER = {.parse = fake_parse};
static const MoTechFuzzDriver DRIVER = {.actions = 3,
                                        .buttons = 2,
                                        .open = fake_open,
                                        .step = fake_step,
                                        .broken = fake_broken,
                                        .close = fake_close};
static const MoTechFuzzTarget GAME = {.driver = &DRIVER};
const MoTechFuzzTarget motech_fuzz_target = {.parser = &PARSER};

/* One setup byte, a step that turns button 1 down, one that turns it up and a rest that is too
 * short for a third. */
static const uint8_t PLAY[] = {
    7,                                                          /* setup */
    4, 0x81, 0,    128,  255,  1,    0,    0,    255, 255, 0,   /* down */
    2, 0x83, 0x80, 0x80, 0x80, 0x80, 0xff, 0xff, 0,   0,   255, /* up */
    9, 9,                                                       /* no step */
};
constexpr size_t FIRST_STEP_END = 1 + MOTECH_FUZZ_STEP_BYTES;

static MoTechFuzzResult play(size_t size, uint64_t break_at) {
    g_seen = (Seen){.break_at = break_at};
    return motech_fuzz_run(&GAME, PLAY, size);
}

static void test_reader(void) {
    const uint8_t data[] = {5, 0xff, 0xff, 1};
    MoTechFuzzBytes bytes = {.data = data, .size = sizeof data};
    CHECK_EQ(motech_fuzz_byte(&bytes), 5);
    CHECK_EQ(motech_fuzz_unit(&bytes), 1.0F);
    CHECK_EQ(bytes.size, 1U);
    CHECK_NEAR(motech_fuzz_unit(&bytes), 1.0 / 65535.0, 1e-9);
    CHECK_EQ(motech_fuzz_byte(&bytes), 0);
    CHECK_EQ(motech_fuzz_unit(&bytes), 0.0F);
}

static void test_first_step(void) {
    MoTechFuzzResult result = play(FIRST_STEP_END, UINT64_MAX);
    CHECK_EQ(result.outcome, MOTECH_FUZZ_HELD);
    CHECK_EQ(result.steps, 1U);
    CHECK_EQ(g_seen.setup, 7);
    CHECK_EQ(g_seen.last.action, 1U);
    CHECK_EQ(g_seen.last.held, 2U);
    CHECK_EQ(g_seen.last.pressed, 2U);
    CHECK_EQ(g_seen.last.released, 0U);
    CHECK_EQ(g_seen.last.axes[0], -1.0F);
    CHECK_EQ(g_seen.last.axes[1], 0.0F);
    CHECK_EQ(g_seen.last.axes[2], 1.0F);
    CHECK_EQ(g_seen.last.axes[3], -1.0F);
    CHECK_EQ(g_seen.last.pointer_x, 0.0F);
    CHECK_EQ(g_seen.last.pointer_y, 1.0F);
    CHECK_EQ(g_seen.last.seconds, 0.0);
}

static void test_second_step(void) {
    MoTechFuzzResult result = play(sizeof PLAY, UINT64_MAX);
    CHECK_EQ(result.outcome, MOTECH_FUZZ_HELD);
    CHECK_EQ(result.steps, 2U);
    CHECK_EQ(g_seen.last.held, 0U);
    CHECK_EQ(g_seen.last.pressed, 0U);
    CHECK_EQ(g_seen.last.released, 2U);
    CHECK_NEAR(g_seen.last.seconds, 0.25, 1e-12);
    CHECK_EQ(g_seen.opened, 1);
    CHECK_EQ(g_seen.closed, 1);
}

/* A broken rule ends the run at once and still closes the world. */
static void test_broken_rule(void) {
    MoTechFuzzResult result = play(sizeof PLAY, 1);
    CHECK_EQ(result.outcome, MOTECH_FUZZ_BROKEN);
    CHECK_STR(result.broken, "fake rule");
    CHECK_EQ(result.steps, 1U);
    CHECK_EQ(g_seen.closed, 1);
    result = play(sizeof PLAY, 0);
    CHECK_EQ(result.outcome, MOTECH_FUZZ_BROKEN);
    CHECK_EQ(result.steps, 0U);
    CHECK_EQ(g_seen.closed, 1);
}

static void test_refused_setup(void) {
    const uint8_t refused[] = {UINT8_MAX, 1, 2};
    g_seen = (Seen){.break_at = UINT64_MAX};
    MoTechFuzzResult result = motech_fuzz_run(&GAME, refused, sizeof refused);
    CHECK_EQ(result.outcome, MOTECH_FUZZ_REFUSED);
    CHECK_EQ(g_seen.opened, 0);
    CHECK_EQ(g_seen.closed, 0);
}

static void test_parser(void) {
    const uint8_t good[] = {'a'};
    const uint8_t bad[] = {'!'};
    CHECK_EQ(motech_fuzz_run(&motech_fuzz_target, good, 1).outcome, MOTECH_FUZZ_HELD);
    MoTechFuzzResult result = motech_fuzz_run(&motech_fuzz_target, bad, 1);
    CHECK_EQ(result.outcome, MOTECH_FUZZ_BROKEN);
    CHECK_STR(result.broken, "no bang");
    CHECK_EQ(LLVMFuzzerTestOneInput(good, 1), 0);
    CHECK_EQ(LLVMFuzzerTestOneInput(good, 0), 0);
}

static void check_bad(const MoTechFuzzTarget *target) {
    const uint8_t data[] = {0};
    CHECK_EQ(motech_fuzz_run(target, data, 1).outcome, MOTECH_FUZZ_BAD_TARGET);
}

static void check_bad_driver(MoTechFuzzDriver driver) {
    const MoTechFuzzTarget target = {.driver = &driver};
    check_bad(&target);
}

static void test_bad_targets(void) {
    const MoTechFuzzParser no_parse = {0};
    const MoTechFuzzTarget none = {0};
    const MoTechFuzzTarget both = {.parser = &PARSER, .driver = &DRIVER};
    const MoTechFuzzTarget empty = {.parser = &no_parse};
    check_bad(nullptr);
    check_bad(&none);
    check_bad(&both);
    check_bad(&empty);
}

static void test_bad_drivers(void) {
    MoTechFuzzDriver driver = DRIVER;
    driver.actions = 0;
    check_bad_driver(driver);
    driver.actions = MOTECH_FUZZ_ACTIONS_MAX + 1;
    check_bad_driver(driver);
    driver = DRIVER;
    driver.buttons = 0;
    check_bad_driver(driver);
    driver.buttons = MOTECH_FUZZ_BUTTONS_MAX + 1;
    check_bad_driver(driver);
    driver = DRIVER;
    driver.open = nullptr;
    check_bad_driver(driver);
    driver = DRIVER;
    driver.step = nullptr;
    check_bad_driver(driver);
    driver = DRIVER;
    driver.broken = nullptr;
    check_bad_driver(driver);
    driver = DRIVER;
    driver.close = nullptr;
    check_bad_driver(driver);
}

int main(void) {
    test_begin();
    test_reader();
    test_first_step();
    test_second_step();
    test_broken_rule();
    test_refused_setup();
    test_parser();
    test_bad_targets();
    test_bad_drivers();
    return test_finish();
}
