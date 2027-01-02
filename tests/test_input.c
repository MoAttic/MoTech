#include <float.h>
#include <string.h>

#include "check.h"
#include "motech/input.h"

enum { KEY_W = 17, KEY_S = 31, KEY_SPACE = 57, PAD_A = 0, PAD_LX = 0, PAD_TRIGGER = 4 };

static MoTechInputSource src(uint32_t device, uint32_t type, uint32_t code) {
    MoTechInputSource s = {device, type, code};
    return s;
}

static MoTechInputEvent button(uint32_t device, uint32_t code, float value) {
    MoTechInputEvent e = {MOTECH_INPUT_BUTTON, device, code, value, 0, 0};
    return e;
}

static MoTechInputEvent analog(uint32_t device, uint32_t code, float value) {
    MoTechInputEvent e = {MOTECH_INPUT_AXIS, device, code, value, 0, 0};
    return e;
}

static MoTechInputEvent motion(float dx, float dy) {
    MoTechInputEvent e = {MOTECH_INPUT_MOTION, MOTECH_DEVICE_MOUSE, 0, 0, dx, dy};
    return e;
}

static void test_actions(void) {
    MoTechInputMap *m = motech_input_create();
    CHECK(m != nullptr);
    int jump = motech_input_define_action(m, "jump");
    CHECK(jump >= 0);
    CHECK_EQ(motech_input_define_action(m, "jump"), jump);
    CHECK_EQ(motech_input_find_action(m, "jump"), jump);
    CHECK_EQ(motech_input_find_action(m, "nope"), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_input_define_action(m, ""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_input_define_action(nullptr, "x"), MOTECH_ERR_INVALID);

    /* two sources for one action */
    CHECK_EQ(motech_input_bind_action(m, jump,
                                      src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_SPACE)),
             MOTECH_OK);
    CHECK_EQ(
        motech_input_bind_action(m, jump, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_BUTTON, PAD_A)),
        MOTECH_OK);
    CHECK_EQ(
        motech_input_bind_action(m, jump, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_BUTTON, PAD_A)),
        MOTECH_ERR_EXISTS);
    CHECK_EQ(motech_input_bind_action(m, jump, src(0, MOTECH_INPUT_BUTTON, 1)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_input_bind_action(m, jump, src(MOTECH_DEVICE_MOUSE, MOTECH_INPUT_MOTION, 0)),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_input_bind_action(m, 55, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 1)),
             MOTECH_ERR_INVALID);

    CHECK(!motech_input_action_down(m, jump));
    motech_input_begin_frame(m);
    MoTechInputEvent e = button(MOTECH_DEVICE_KEYBOARD, KEY_SPACE, 1);
    motech_input_handle_event(m, &e);
    CHECK(motech_input_action_down(m, jump));
    CHECK(motech_input_action_pressed(m, jump));
    CHECK(!motech_input_action_released(m, jump));

    /* edges last one frame, the level stays */
    motech_input_begin_frame(m);
    CHECK(motech_input_action_down(m, jump));
    CHECK(!motech_input_action_pressed(m, jump));

    /* a second source keeps the action down */
    e = button(MOTECH_DEVICE_GAMEPAD, PAD_A, 1);
    motech_input_handle_event(m, &e);
    CHECK(!motech_input_action_pressed(m, jump)); /* already down */
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_SPACE, 0);
    motech_input_handle_event(m, &e);
    CHECK(motech_input_action_down(m, jump));
    CHECK(!motech_input_action_released(m, jump));
    e = button(MOTECH_DEVICE_GAMEPAD, PAD_A, 0);
    motech_input_handle_event(m, &e);
    CHECK(!motech_input_action_down(m, jump));
    CHECK(motech_input_action_released(m, jump));

    /* events of other devices, types and codes do nothing */
    motech_input_begin_frame(m);
    e = button(MOTECH_DEVICE_MOUSE, KEY_SPACE, 1);
    motech_input_handle_event(m, &e);
    e = analog(MOTECH_DEVICE_KEYBOARD, KEY_SPACE, 1);
    motech_input_handle_event(m, &e);
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 1);
    motech_input_handle_event(m, &e);
    CHECK(!motech_input_action_down(m, jump));

    /* an analog trigger acts as a button past half travel */
    int fire = motech_input_define_action(m, "fire");
    motech_input_bind_action(m, fire, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, PAD_TRIGGER));
    e = analog(MOTECH_DEVICE_GAMEPAD, PAD_TRIGGER, 0.3f);
    motech_input_handle_event(m, &e);
    CHECK(!motech_input_action_down(m, fire));
    e = analog(MOTECH_DEVICE_GAMEPAD, PAD_TRIGGER, 0.8f);
    motech_input_handle_event(m, &e);
    CHECK(motech_input_action_down(m, fire));

    /* rebinding replaces every old source */
    CHECK_EQ(motech_input_rebind_action(m, jump,
                                        src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_W)),
             MOTECH_OK);
    motech_input_begin_frame(m);
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_SPACE, 1);
    motech_input_handle_event(m, &e);
    CHECK(!motech_input_action_down(m, jump));
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 1);
    motech_input_handle_event(m, &e);
    CHECK(motech_input_action_down(m, jump));

    /* clearing a held action releases it */
    motech_input_begin_frame(m);
    CHECK_EQ(motech_input_clear_action(m, jump), MOTECH_OK);
    CHECK(!motech_input_action_down(m, jump));
    CHECK(motech_input_action_released(m, jump));
    CHECK_EQ(motech_input_clear_action(m, 60), MOTECH_ERR_INVALID);

    /* out of range ids are inert */
    CHECK(!motech_input_action_down(m, -1));
    CHECK(!motech_input_action_down(m, 999));
    CHECK(!motech_input_action_pressed(m, 40));

    /* the binding cap */
    int many = motech_input_define_action(m, "many");
    for (uint32_t i = 0; i < MOTECH_INPUT_MAX_BINDINGS; i++) {
        CHECK_EQ(motech_input_bind_action(
                     m, many, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 100 + i)),
                 MOTECH_OK);
    }
    CHECK_EQ(
        motech_input_bind_action(m, many, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 500)),
        MOTECH_ERR_FULL);

    /* the action cap */
    int last = 0;
    for (int i = 0; i < MOTECH_INPUT_MAX_ACTIONS; i++) {
        char n[16];
        test_format(n, sizeof(n), "a%d", i);
        last = motech_input_define_action(m, n);
        if (last < 0) {
            break;
        }
    }
    CHECK_EQ(last, MOTECH_ERR_FULL);
    motech_input_destroy(m);
}

static void test_axes(void) {
    MoTechInputMap *m = motech_input_create();
    int move = motech_input_define_axis(m, "move", 1);
    int look = motech_input_define_axis(m, "look_x", 0);
    CHECK(move >= 0 && look >= 0 && move != look);
    CHECK_EQ(motech_input_define_axis(m, "move", 0), move);
    CHECK_EQ(motech_input_find_axis(m, "look_x"), look);
    CHECK_EQ(motech_input_find_axis(m, "nope"), MOTECH_ERR_NOT_FOUND);

    /* keys form an axis, a stick adds to it, the total clamps */
    CHECK_EQ(motech_input_bind_axis(
                 m, move, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_W), 1.0f, 0),
             MOTECH_OK);
    CHECK_EQ(motech_input_bind_axis(
                 m, move, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_S), -1.0f, 0),
             MOTECH_OK);
    CHECK_EQ(motech_input_bind_axis(m, move, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, PAD_LX),
                                    1.0f, 0.2f),
             MOTECH_OK);
    CHECK_EQ(motech_input_bind_axis(m, move, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, PAD_LX),
                                    1.0f, 0.2f),
             MOTECH_ERR_EXISTS);
    CHECK_EQ(
        motech_input_bind_axis(m, move, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, 9), NAN, 0),
        MOTECH_ERR_INVALID);
    CHECK_EQ(motech_input_bind_axis(m, move, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, 9), 1.0f,
                                    -1.0f),
             MOTECH_ERR_INVALID);
    CHECK_EQ(
        motech_input_bind_axis(m, 30, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, 9), 1.0f, 0),
        MOTECH_ERR_INVALID);

    CHECK_NEAR(motech_input_axis_value(m, move), 0.0, 1e-6);
    MoTechInputEvent e = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 1);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, move), 1.0, 1e-6);
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_S, 1);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, move), 0.0, 1e-6); /* opposing keys cancel */
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 0);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, move), -1.0, 1e-6);
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_S, 0);
    motech_input_handle_event(m, &e);

    /* a hard dead zone and no smoothing: values pass through untouched */
    e = analog(MOTECH_DEVICE_GAMEPAD, PAD_LX, 0.15f);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, move), 0.0, 1e-6);
    e = analog(MOTECH_DEVICE_GAMEPAD, PAD_LX, 0.25f);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, move), 0.25, 1e-6);
    e = analog(MOTECH_DEVICE_GAMEPAD, PAD_LX, -0.6f);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, move), -0.6, 1e-6);
    e = analog(MOTECH_DEVICE_GAMEPAD, PAD_LX, 0.0f);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, move), 0.0, 1e-6); /* instant return, no decay */

    /* sum clamps to the unit range */
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 1);
    motech_input_handle_event(m, &e);
    e = analog(MOTECH_DEVICE_GAMEPAD, PAD_LX, 0.9f);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, move), 1.0, 1e-6);

    /* raw mouse motion adds up per frame and is scaled only by the binding */
    CHECK_EQ(motech_input_bind_axis(
                 m, look, src(MOTECH_DEVICE_MOUSE, MOTECH_INPUT_MOTION, MOTECH_MOTION_X), 0.5f, 0),
             MOTECH_OK);
    int look_y = motech_input_define_axis(m, "look_y", 0);
    CHECK_EQ(motech_input_bind_axis(m, look_y,
                                    src(MOTECH_DEVICE_MOUSE, MOTECH_INPUT_MOTION, MOTECH_MOTION_Y),
                                    -1.0f, 0),
             MOTECH_OK);
    motech_input_begin_frame(m);
    e = motion(10, 4);
    motech_input_handle_event(m, &e);
    e = motion(30, -2);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, look), 20.0, 1e-6); /* beyond one, no clamp */
    CHECK_NEAR(motech_input_axis_value(m, look_y), -2.0, 1e-6);
    motech_input_begin_frame(m);
    CHECK_NEAR(motech_input_axis_value(m, look), 0.0, 1e-6);
    CHECK_NEAR(motech_input_axis_value(m, look_y), 0.0, 1e-6);
    /* a tiny delta is never dropped */
    e = motion(0.001f, 0);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, look), 0.0005, 1e-6);

    /* button state survives the frame reset */
    motech_input_begin_frame(m);
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 1);
    motech_input_handle_event(m, &e);
    motech_input_begin_frame(m);
    CHECK_NEAR(motech_input_axis_value(m, move), 1.0, 1e-6);

    /* rebinding swaps the sources */
    CHECK_EQ(motech_input_rebind_axis(
                 m, move, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_SPACE), 2.0f, 0),
             MOTECH_OK);
    CHECK_NEAR(motech_input_axis_value(m, move), 0.0, 1e-6);
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_SPACE, 1);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, move), 1.0, 1e-6); /* 2.0 clamped */
    /* a refused rebind keeps the binding */
    CHECK_EQ(motech_input_rebind_axis(m, move, src(0, MOTECH_INPUT_AXIS, 1), 1.0f, 0),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_input_rebind_axis(m, move, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, 1),
                                      (float)NAN, 0),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_input_rebind_axis(m, move, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, 1),
                                      1.0f, -1.0f),
             MOTECH_ERR_INVALID);
    CHECK_NEAR(motech_input_axis_value(m, move), 1.0, 1e-6);
    CHECK_EQ(motech_input_clear_axis(m, move), MOTECH_OK);
    CHECK_NEAR(motech_input_axis_value(m, move), 0.0, 1e-6);
    CHECK_EQ(motech_input_clear_axis(m, 31), MOTECH_ERR_INVALID);
    CHECK_NEAR(motech_input_axis_value(m, -1), 0.0, 1e-6);

    motech_input_destroy(m);
}

static void test_touch_device(void) {
    MoTechInputMap *m = motech_input_create();
    CHECK(m != nullptr);
    int fire = motech_input_define_action(m, "fire");
    int move = motech_input_define_axis(m, "move", 0);
    CHECK(fire >= 0 && move >= 0);
    CHECK_EQ(motech_input_bind_action(m, fire, src(MOTECH_DEVICE_TOUCH, MOTECH_INPUT_BUTTON, 3)),
             MOTECH_OK);
    CHECK_EQ(
        motech_input_bind_axis(m, move, src(MOTECH_DEVICE_TOUCH, MOTECH_INPUT_AXIS, 0), 1.0f, 0.0f),
        MOTECH_OK);
    /* a device past touch is still invalid */
    CHECK_EQ(
        motech_input_bind_action(m, fire, src(MOTECH_DEVICE_TOUCH + 1, MOTECH_INPUT_BUTTON, 3)),
        MOTECH_ERR_INVALID);
    /* touch motion cannot bind an action */
    CHECK_EQ(motech_input_bind_action(m, fire, src(MOTECH_DEVICE_TOUCH, MOTECH_INPUT_MOTION, 0)),
             MOTECH_ERR_INVALID);

    MoTechInputEvent e = button(MOTECH_DEVICE_TOUCH, 3, 1);
    motech_input_begin_frame(m);
    motech_input_handle_event(m, &e);
    CHECK(motech_input_action_down(m, fire));
    e = analog(MOTECH_DEVICE_TOUCH, 0, 0.5f);
    motech_input_handle_event(m, &e);
    CHECK_NEAR(motech_input_axis_value(m, move), 0.5, 1e-6);
    /* the same code on another device does not reach a touch binding */
    e = button(MOTECH_DEVICE_GAMEPAD, 3, 0);
    motech_input_handle_event(m, &e);
    CHECK(motech_input_action_down(m, fire));
    motech_input_destroy(m);
}

/* A restore brings back held keys, edges and bindings, and refuses a map of another shape. */
static void test_state_part(void) {
    MoTechInputMap *m = motech_input_create();
    int fire = motech_input_define_action(m, "fire");
    int move = motech_input_define_axis(m, "move", 0);
    const MoTechInputSource old_key = src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 5);
    CHECK_EQ(motech_input_bind_action(m, fire, old_key), MOTECH_OK);
    CHECK_EQ(motech_input_bind_axis(m, move, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, 0), 2.0f,
                                    0.0f),
             MOTECH_OK);
    MoTechInputEvent e = button(MOTECH_DEVICE_KEYBOARD, 5, 1);
    motech_input_handle_event(m, &e);
    e = analog(MOTECH_DEVICE_GAMEPAD, 0, 0.25f);
    motech_input_handle_event(m, &e);

    MoTechStatePart part;
    CHECK_EQ(motech_input_state_part(m, &part), MOTECH_OK);
    static uint8_t bytes[65536];
    size_t size = 0;
    uint64_t before = 0;
    uint64_t after = 0;
    CHECK_EQ(part.save(part.self, bytes, sizeof(bytes), &size), MOTECH_OK);
    CHECK(size > 0 && size <= part.max_bytes);
    CHECK_EQ(part.hash(part.self, &before), MOTECH_OK);
    motech_input_begin_frame(m);
    CHECK_EQ(
        motech_input_rebind_action(m, fire, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, 6)),
        MOTECH_OK);
    CHECK(!motech_input_action_down(m, fire));
    CHECK_EQ(part.hash(part.self, &after), MOTECH_OK);
    CHECK(after != before);
    CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_OK);
    CHECK_EQ(part.hash(part.self, &after), MOTECH_OK);
    CHECK_EQ(after, before);
    CHECK(motech_input_action_down(m, fire) && motech_input_action_pressed(m, fire));
    CHECK_NEAR(motech_input_axis_value(m, move), 0.5, 1e-6);
    CHECK_EQ(motech_input_bind_action(m, fire, old_key), MOTECH_ERR_EXISTS);

    CHECK_EQ(part.save(part.self, bytes, size - 1, &size), MOTECH_ERR_FULL);
    CHECK(motech_input_define_action(m, "more") >= 0);
    CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_input_state_part(nullptr, &part), MOTECH_ERR_INVALID);
    motech_input_destroy(m);
}

/* Motion summed over one second of frames gives the same total at any frame rate. */
static void test_weird_rates(void) {
    MoTechInputMap *m = motech_input_create();
    int look = motech_input_define_axis(m, "look", 0);
    CHECK_EQ(motech_input_bind_axis(
                 m, look, src(MOTECH_DEVICE_MOUSE, MOTECH_INPUT_MOTION, MOTECH_MOTION_X), 1.0f, 0),
             MOTECH_OK);
    static const unsigned rates[] = {37, 984};
    for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
        double total = 0.0;
        for (unsigned frame = 0; frame < rates[r]; frame++) {
            motech_input_begin_frame(m);
            MoTechInputEvent e = motion(20000.0f / (float)rates[r], 0);
            motech_input_handle_event(m, &e);
            total += (double)motech_input_axis_value(m, look);
        }
        CHECK_NEAR(total, 20000.0, 0.01);
    }
    motech_input_destroy(m);
}

/* Lost and huge values never leave an axis that is not finite. */
static void test_weird_values(void) {
    MoTechInputMap *m = motech_input_create();
    int fire = motech_input_define_action(m, "fire");
    int move = motech_input_define_axis(m, "move", 0);
    int unit = motech_input_define_axis(m, "unit", 1);
    const MoTechInputSource stick = src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, PAD_LX);
    const MoTechInputSource mouse = src(MOTECH_DEVICE_MOUSE, MOTECH_INPUT_MOTION, MOTECH_MOTION_X);
    CHECK_EQ(motech_input_bind_action(m, fire, stick), MOTECH_OK);
    CHECK_EQ(motech_input_bind_axis(m, move, stick, FLT_MAX, 0), MOTECH_OK);
    CHECK_EQ(motech_input_bind_axis(m, move, mouse, -FLT_MAX, 0), MOTECH_OK);
    CHECK_EQ(motech_input_bind_axis(m, unit, stick, 1.0f, 0), MOTECH_OK);
    CHECK_EQ(
        motech_input_bind_axis(m, unit, src(MOTECH_DEVICE_MOUSE, MOTECH_INPUT_MOTION, 2), 1.0f, 0),
        MOTECH_ERR_INVALID); /* motion has an x and a y only */

    static const float lost[] = {NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof(lost) / sizeof(lost[0]); i++) {
        MoTechInputEvent e = analog(MOTECH_DEVICE_GAMEPAD, PAD_LX, 1.0f);
        motech_input_handle_event(m, &e);
        CHECK(motech_input_action_down(m, fire));
        e.value = lost[i];
        motech_input_handle_event(m, &e);
        CHECK(!motech_input_action_down(m, fire));
        CHECK_EQ(motech_input_axis_value(m, unit), 0.0f);
        e = motion(lost[i], lost[i]);
        motech_input_handle_event(m, &e);
        CHECK_EQ(motech_input_axis_value(m, move), 0.0f);
    }
    MoTechInputEvent e = analog(MOTECH_DEVICE_GAMEPAD, PAD_LX, FLT_MAX);
    motech_input_handle_event(m, &e);
    e = motion(FLT_MAX, 0);
    motech_input_handle_event(m, &e);
    motech_input_handle_event(m, &e);
    CHECK(isfinite(motech_input_axis_value(m, move)));
    CHECK_EQ(motech_input_axis_value(m, unit), 1.0f);
    motech_input_destroy(m);
}

/* A saved state with a bad binding count is refused and leaves the whole map alone. */
static void test_refused_restore(void) {
    MoTechInputMap *m = motech_input_create();
    int first = motech_input_define_action(m, "first");
    int second = motech_input_define_action(m, "second");
    const MoTechInputSource key = src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_W);
    CHECK_EQ(motech_input_bind_action(m, first, key), MOTECH_OK);
    CHECK_EQ(motech_input_bind_action(m, second, key), MOTECH_OK);
    MoTechStatePart part;
    CHECK_EQ(motech_input_state_part(m, &part), MOTECH_OK);
    static uint8_t bytes[4096];
    size_t size = 0;
    CHECK_EQ(part.save(part.self, bytes, sizeof(bytes), &size), MOTECH_OK);
    MoTechInputEvent e = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 1);
    motech_input_handle_event(m, &e);
    uint64_t before = 0;
    uint64_t after = 0;
    CHECK_EQ(part.hash(part.self, &before), MOTECH_OK);
    bytes[size / 2] = 0xff; /* the count of the second action */
    CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_ERR_FORMAT);
    CHECK_EQ(part.hash(part.self, &after), MOTECH_OK);
    CHECK_EQ(after, before);
    CHECK(motech_input_action_down(m, first) && motech_input_action_down(m, second));
    motech_input_destroy(m);
}

/* Rewrites the only word of a saved state that holds `from`, and expects a refusal. */
static void expect_refused(MoTechStatePart *part, const uint8_t *saved, size_t size, uint32_t from,
                           uint32_t to) {
    static uint8_t bytes[4096];
    size_t found = 0;
    memcpy(bytes, saved, size);
    for (size_t at = 0; at + 4 <= size; at += 4) {
        if (motech_state_get_u32(saved + at) == from) {
            motech_state_put_u32(bytes + at, to);
            found++;
        }
    }
    uint64_t before = 0;
    uint64_t after = 0;
    CHECK_EQ(found, 1u);
    CHECK_EQ(part->hash(part->self, &before), MOTECH_OK);
    CHECK_EQ(part->restore(part->self, bytes, size), MOTECH_ERR_FORMAT);
    CHECK_EQ(part->hash(part->self, &after), MOTECH_OK);
    CHECK_EQ(after, before);
}

static uint32_t bits_of(float v) {
    uint32_t word = 0;
    memcpy(&word, &v, sizeof(word));
    return word;
}

/* A saved value that no bind or event could leave behind is refused and changes nothing. */
static void test_spoiled_restore(void) {
    MoTechInputMap *m = motech_input_create();
    int look = motech_input_define_axis(m, "look", 0);
    CHECK_EQ(motech_input_bind_axis(m, look,
                                    src(MOTECH_DEVICE_MOUSE, MOTECH_INPUT_MOTION, MOTECH_MOTION_Y),
                                    37.0f, 984.0f),
             MOTECH_OK);
    MoTechInputEvent e = motion(0, 419.0f);
    motech_input_handle_event(m, &e);
    MoTechStatePart part;
    CHECK_EQ(motech_input_state_part(m, &part), MOTECH_OK);
    static uint8_t saved[4096];
    size_t size = 0;
    CHECK_EQ(part.save(part.self, saved, sizeof(saved), &size), MOTECH_OK);
    expect_refused(&part, saved, size, bits_of(37.0f), bits_of(NAN));
    expect_refused(&part, saved, size, bits_of(37.0f), bits_of(INFINITY));
    expect_refused(&part, saved, size, bits_of(984.0f), bits_of(-1.0f));
    expect_refused(&part, saved, size, bits_of(419.0f), bits_of(-INFINITY));
    expect_refused(&part, saved, size, MOTECH_DEVICE_MOUSE, 0);
    expect_refused(&part, saved, size, MOTECH_INPUT_MOTION, 37);
    CHECK_EQ(part.restore(part.self, saved, size), MOTECH_OK);
    motech_input_destroy(m);

    m = motech_input_create();
    int fire = motech_input_define_action(m, "fire");
    CHECK_EQ(
        motech_input_bind_action(m, fire, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_W)),
        MOTECH_OK);
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 984.0f);
    motech_input_handle_event(m, &e);
    motech_input_begin_frame(m);
    CHECK_EQ(motech_input_state_part(m, &part), MOTECH_OK);
    CHECK_EQ(part.save(part.self, saved, sizeof(saved), &size), MOTECH_OK);
    expect_refused(&part, saved, size, bits_of(984.0f), bits_of(NAN));
    /* the held flag follows the binding count, and only 0 and 1 are flags */
    motech_state_put_u32(saved + 4, 37);
    CHECK_EQ(part.restore(part.self, saved, size), MOTECH_ERR_FORMAT);
    CHECK(motech_input_action_down(m, fire));
    motech_input_destroy(m);
}

/* The held flag and its edges follow from the bindings, so a saved state where they disagree is one
 * that no map could hold. An action is saved as its count, down, pressed, released and bindings. */
static void test_disagreeing_flags_restore(void) {
    MoTechInputMap *m = motech_input_create();
    int fire = motech_input_define_action(m, "fire");
    CHECK_EQ(
        motech_input_bind_action(m, fire, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_W)),
        MOTECH_OK);
    MoTechStatePart part;
    CHECK_EQ(motech_input_state_part(m, &part), MOTECH_OK);
    static uint8_t saved[4096];
    static uint8_t bytes[4096];
    size_t size = 0;
    CHECK_EQ(part.save(part.self, saved, sizeof(saved), &size), MOTECH_OK);

    memcpy(bytes, saved, size);
    motech_state_put_u32(bytes + 4, 1); /* held with every binding at rest */
    CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_ERR_FORMAT);
    CHECK(!motech_input_action_down(m, fire));
    memcpy(bytes, saved, size);
    motech_state_put_u32(bytes + 8, 1); /* pressed, not held and never released */
    CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_ERR_FORMAT);
    CHECK(!motech_input_action_pressed(m, fire));

    MoTechInputEvent e = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 1.0f);
    motech_input_handle_event(m, &e);
    CHECK_EQ(part.save(part.self, saved, sizeof(saved), &size), MOTECH_OK);
    memcpy(bytes, saved, size);
    motech_state_put_u32(bytes + 4, 0); /* at rest with a binding held */
    CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_ERR_FORMAT);
    CHECK(motech_input_action_down(m, fire));

    /* a press and a release within one frame is a state that a map does hold */
    e = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 0.0f);
    motech_input_handle_event(m, &e);
    CHECK_EQ(part.save(part.self, saved, sizeof(saved), &size), MOTECH_OK);
    CHECK_EQ(part.restore(part.self, saved, size), MOTECH_OK);
    CHECK(motech_input_action_pressed(m, fire) && motech_input_action_released(m, fire));
    motech_input_destroy(m);
}

/* A saved state that binds one source twice is one that no map could hold. */
static void test_repeated_source_restore(void) {
    MoTechInputMap *m = motech_input_create();
    int fire = motech_input_define_action(m, "fire");
    int look = motech_input_define_axis(m, "look", 0);
    const uint32_t keys[] = {1337, 777};
    const uint32_t sticks[] = {419, 1999};
    for (size_t i = 0; i < 2; i++) {
        CHECK_EQ(motech_input_bind_action(
                     m, fire, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, keys[i])),
                 MOTECH_OK);
        CHECK_EQ(motech_input_bind_axis(
                     m, look, src(MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, sticks[i]), 1.0f, 0.0f),
                 MOTECH_OK);
    }
    MoTechStatePart part;
    CHECK_EQ(motech_input_state_part(m, &part), MOTECH_OK);
    static uint8_t saved[4096];
    size_t size = 0;
    CHECK_EQ(part.save(part.self, saved, sizeof(saved), &size), MOTECH_OK);
    expect_refused(&part, saved, size, 777, 1337);
    expect_refused(&part, saved, size, 1999, 419);
    CHECK_EQ(part.restore(part.self, saved, size), MOTECH_OK);
    motech_input_destroy(m);
}

static int no_event(void *, MoTechInputEvent *) {
    return 0;
}
static int no_reading(void *, MoTechSensorEvent *) {
    return 0;
}
static int no_switch(void *, uint32_t, bool) {
    return MOTECH_ERR_NOT_FOUND;
}

/* Only a whole table of ABI 1.1 has sensors. One of 1.0 ends after poll. */
static void test_sensor_table(void) {
    MoTechInputApi api = {
        .poll = no_event, .poll_sensor = no_reading, .set_sensor_enabled = no_switch};
    MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                             .kind = MOTECH_PLUGIN_INPUT,
                             .api_size = sizeof(api),
                             .name = "sensors",
                             .api = &api};
    CHECK(motech_input_sensors(nullptr) == nullptr);
    CHECK(motech_input_sensors(&info) == &api);
    info.kind = MOTECH_PLUGIN_AUDIO;
    CHECK(motech_input_sensors(&info) == nullptr);
    info.kind = MOTECH_PLUGIN_INPUT;
    info.api_size = offsetof(MoTechInputApi, poll_sensor);
    CHECK(motech_input_sensors(&info) == nullptr);
    info.api_size = offsetof(MoTechInputApi, set_sensor_enabled);
    CHECK(motech_input_sensors(&info) == nullptr);
    info.api_size = sizeof(api);
    info.api = nullptr;
    CHECK(motech_input_sensors(&info) == nullptr);
    info.api = &api;
    api.poll_sensor = nullptr;
    CHECK(motech_input_sensors(&info) == nullptr);
    api.poll_sensor = no_reading;
    api.set_sensor_enabled = nullptr;
    CHECK(motech_input_sensors(&info) == nullptr);

    /* a sensor is no source of an action or an axis */
    MoTechInputMap *m = motech_input_create();
    const int act = motech_input_define_action(m, "act");
    const int axis = motech_input_define_axis(m, "axis", 0);
    const MoTechInputSource gyro = {MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_GYRO, 0};
    CHECK_EQ(motech_input_bind_action(m, act, gyro), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_input_bind_axis(m, axis, gyro, 1.0f, 0.0f), MOTECH_ERR_INVALID);
    motech_input_destroy(m);
}

/** A held mask fills as many words as its count takes and no more. */
static void test_held_mask(void) {
    enum { COUNT = 130 };
    MoTechInputMap *m = motech_input_create();
    CHECK(m != nullptr);
    const int up = motech_input_define_action(m, "up");
    const int down = motech_input_define_action(m, "down");
    CHECK_EQ(
        motech_input_bind_action(m, up, src(MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_W)),
        MOTECH_OK);
    const MoTechInputEvent press = button(MOTECH_DEVICE_KEYBOARD, KEY_W, 1.0f);
    motech_input_handle_event(m, &press);
    int actions[COUNT];
    for (int i = 0; i < COUNT; i++) {
        actions[i] = down;
    }
    actions[0] = actions[64] = actions[COUNT - 1] = up;
    actions[1] = -1;
    uint64_t held[MOTECH_INPUT_HELD_WORDS(COUNT) + 1];
    memset(held, 0xFF, sizeof held);
    motech_input_held(m, actions, COUNT, held);
    CHECK(held[0] == 1u && held[1] == 1u && held[2] == 2u && held[3] == UINT64_MAX);
    motech_input_held(nullptr, actions, COUNT, held);
    CHECK(held[0] == 0u && held[1] == 0u && held[2] == 0u && held[3] == UINT64_MAX);
    motech_input_held(m, nullptr, COUNT, held);
    motech_input_held(m, actions, COUNT, nullptr);
    CHECK(held[0] == 0u);
    motech_input_destroy(m);
}

int main(void) {
    test_begin();
    test_held_mask();
    test_sensor_table();
    test_repeated_source_restore();
    test_state_part();
    test_actions();
    test_axes();
    test_touch_device();
    test_weird_rates();
    test_weird_values();
    test_refused_restore();
    test_spoiled_restore();
    test_disagreeing_flags_restore();
    return test_finish();
}
