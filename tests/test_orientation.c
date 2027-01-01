#include "motech/orientation.h"

#include "check.h"

/* Every value has its stored word, reads back from it and stands in menu order. */
static void words(void) {
    static const char *const keys[MOTECH_ORIENTATION_COUNT] = {"auto", "system", "landscape", "0",
                                                               "90",   "180",    "270"};
    for (uint32_t i = 0; i < MOTECH_ORIENTATION_COUNT; i++) {
        MoTechOrientation back = MOTECH_ORIENTATION_COUNT;
        CHECK(test_same_text(motech_orientation_key((MoTechOrientation)i), keys[i]));
        CHECK(motech_orientation_label((MoTechOrientation)i) != nullptr);
        CHECK(motech_orientation_parse(keys[i], &back) == MOTECH_OK && (uint32_t)back == i);
    }
    MoTechOrientation kept = MOTECH_ORIENTATION_180;
    CHECK(motech_orientation_parse("AUTO", &kept) == MOTECH_ERR_INVALID);
    CHECK(motech_orientation_parse(nullptr, &kept) == MOTECH_ERR_INVALID);
    CHECK(kept == MOTECH_ORIENTATION_180);
    CHECK(motech_orientation_key(MOTECH_ORIENTATION_COUNT) == nullptr);
    CHECK(motech_orientation_label(MOTECH_ORIENTATION_COUNT) == nullptr);
    CHECK(test_same_text(motech_orientation_label(MOTECH_ORIENTATION_LANDSCAPE), "LANDSCAPE"));
}

/* A phone starts in landscape, a PC upright, and each value asks Android for its own request. */
static void defaults_and_requests(void) {
    CHECK(motech_orientation_default(MOTECH_ORIENTATION_ANDROID) == MOTECH_ORIENTATION_LANDSCAPE);
    CHECK(motech_orientation_default(MOTECH_ORIENTATION_PC) == MOTECH_ORIENTATION_0);
    static const int32_t requests[MOTECH_ORIENTATION_COUNT] = {10, 13, 6, 5, 5, 5, 5};
    static const uint32_t turns[MOTECH_ORIENTATION_COUNT] = {0, 0, 0, 0, 1, 2, 3};
    for (uint32_t i = 0; i < MOTECH_ORIENTATION_COUNT; i++) {
        int32_t request = 0;
        uint32_t turn = 9;
        CHECK(motech_orientation_android_request((MoTechOrientation)i, &request) == MOTECH_OK);
        CHECK(request == requests[i]);
        CHECK(motech_orientation_turns((MoTechOrientation)i, &turn) == MOTECH_OK);
        CHECK(turn == turns[i]);
    }
    uint32_t turn = 9;
    int32_t request = 0;
    CHECK(motech_orientation_turns(MOTECH_ORIENTATION_COUNT, &turn) == MOTECH_ERR_INVALID);
    CHECK(motech_orientation_android_request(MOTECH_ORIENTATION_COUNT, &request) ==
          MOTECH_ERR_INVALID);
    CHECK(turn == 9 && request == 0);
}

/* A corner of the glass lands on the corner of the picture that the turn put there. */
static void places(void) {
    /* the glass is 100 wide and 200 high, and the logical top left lies at a physical corner */
    static const float glass[MOTECH_ORIENTATION_TURNS][2] = {
        {0.0f, 0.0f}, {100.0f, 0.0f}, {100.0f, 200.0f}, {0.0f, 200.0f}};
    const MoTechOrientationPoint size = {100.0f, 200.0f};
    for (uint32_t turn = 0; turn < MOTECH_ORIENTATION_TURNS; turn++) {
        const MoTechOrientationPoint corner = {glass[turn][0], glass[turn][1]};
        MoTechOrientationPoint at = {-1.0f, -1.0f};
        CHECK(motech_orientation_point(turn, size, corner, &at) == MOTECH_OK);
        CHECK(at.x == 0.0f && at.y == 0.0f);
    }
    MoTechOrientationPoint at = {0.0f, 0.0f};
    CHECK(motech_orientation_point(1, size, (MoTechOrientationPoint){90.0f, 30.0f}, &at) ==
          MOTECH_OK);
    CHECK(at.x == 30.0f && at.y == 10.0f);
    CHECK(motech_orientation_point(3, size, (MoTechOrientationPoint){10.0f, 30.0f}, &at) ==
          MOTECH_OK);
    CHECK(at.x == 170.0f && at.y == 10.0f);
    CHECK(motech_orientation_point(4, size, size, &at) == MOTECH_ERR_INVALID);
    const MoTechOrientationPoint negative = {-1.0f, 1.0f};
    CHECK(motech_orientation_point(0, negative, size, &at) == MOTECH_ERR_INVALID);
    CHECK(at.x == 170.0f && at.y == 10.0f);
}

/* A movement to the right on a glass turned by 90 degrees is a movement up in the picture. */
static void movements_and_sizes(void) {
    static const float moved[MOTECH_ORIENTATION_TURNS][2] = {
        {3.0f, 4.0f}, {4.0f, -3.0f}, {-3.0f, -4.0f}, {-4.0f, 3.0f}};
    for (uint32_t turn = 0; turn < MOTECH_ORIENTATION_TURNS; turn++) {
        MoTechOrientationPoint d = {0.0f, 0.0f};
        const MoTechOrientationPoint given = {3.0f, 4.0f};
        CHECK(motech_orientation_delta(turn, given, &d) == MOTECH_OK);
        CHECK(d.x == moved[turn][0] && d.y == moved[turn][1]);
        int32_t width = 0;
        int32_t height = 0;
        CHECK(motech_orientation_size(turn, 1920, 1080, &width, &height) == MOTECH_OK);
        CHECK(width == (turn % 2 ? 1080 : 1920) && height == (turn % 2 ? 1920 : 1080));
    }
    MoTechOrientationPoint d = {7.0f, 7.0f};
    int32_t side = 7;
    CHECK(motech_orientation_delta(4, d, &d) == MOTECH_ERR_INVALID);
    CHECK(motech_orientation_size(0, -1, 1, &side, &side) == MOTECH_ERR_INVALID);
    CHECK(d.x == 7.0f && d.y == 7.0f && side == 7);
}

int main(void) {
    test_begin();
    words();
    defaults_and_requests();
    places();
    movements_and_sizes();
    return test_finish();
}
