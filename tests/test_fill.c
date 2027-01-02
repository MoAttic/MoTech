#include "check.h"
#include "motech/fill.h"

/*
 * A rectangle called a fill covers the middle of every pixel, on targets from one pixel to sides
 * past the largest of today, and each thing that makes it more or less than a fill is found.
 */

enum : uint32_t { LEFT_UP, RIGHT_UP, RIGHT_DOWN, LEFT_DOWN };

/* A rectangle over the whole clip space, reaching `reach` from its middle. */
static MoTechFill fill_of(uint32_t width, uint32_t height, float reach) {
    static const float SIDES[MOTECH_FILL_CORNERS][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
    MoTechFill fill = {.index = {LEFT_UP, RIGHT_UP, RIGHT_DOWN, LEFT_UP, RIGHT_DOWN, LEFT_DOWN},
                       .width = width,
                       .height = height};
    for (size_t i = 0; i < MOTECH_FILL_CORNERS; i++) {
        fill.corner[i] =
            (MoTechFillCorner){.clip = {SIDES[i][0] * reach, SIDES[i][1] * reach, 0, 1},
                               .color = {0.25f, 0.5f, 0.75f, 1}};
    }
    return fill;
}

/* Every size takes a whole rectangle, and none takes one that misses the middle of a pixel. */
static void test_sizes(void) {
    static const uint32_t SIZES[][2] = {
        {1, 1}, {320, 240}, {2400, 1080}, {7680, 4320}, {32768, 16384}};
    for (size_t i = 0; i < sizeof SIZES / sizeof SIZES[0]; i++) {
        const uint32_t width = SIZES[i][0];
        const uint32_t height = SIZES[i][1];
        const MoTechFill whole = fill_of(width, height, 1.0f);
        const MoTechFill larger = fill_of(width, height, 3.0f);
        CHECK(motech_fill_covers(&whole));
        CHECK(motech_fill_covers(&larger));
        /* The middle of the last pixel lies one pixel's share of the half width from the edge. */
        const float last = 1.0f - 1.0f / (float)width;
        MoTechFill narrow = whole;
        narrow.corner[RIGHT_UP].clip[0] = narrow.corner[RIGHT_DOWN].clip[0] = last;
        CHECK(!motech_fill_covers(&narrow));
        MoTechFill low = whole;
        low.corner[LEFT_UP].clip[1] = low.corner[RIGHT_UP].clip[1] = 1.0f - 1.0f / (float)height;
        CHECK(!motech_fill_covers(&low));
    }
}

/* Either diagonal and either way round cover the target. Two triangles on one half do not. */
static void test_triangles(void) {
    static const uint32_t WHOLE[][MOTECH_FILL_INDICES] = {
        {LEFT_UP, RIGHT_UP, RIGHT_DOWN, LEFT_UP, RIGHT_DOWN, LEFT_DOWN},
        {RIGHT_DOWN, RIGHT_UP, LEFT_UP, LEFT_DOWN, RIGHT_DOWN, LEFT_UP},
        {LEFT_UP, RIGHT_UP, LEFT_DOWN, RIGHT_UP, RIGHT_DOWN, LEFT_DOWN}};
    static const uint32_t PARTS[][MOTECH_FILL_INDICES] = {
        {LEFT_UP, RIGHT_UP, RIGHT_DOWN, LEFT_UP, RIGHT_UP, RIGHT_DOWN},
        {LEFT_UP, RIGHT_UP, RIGHT_DOWN, LEFT_UP, RIGHT_UP, LEFT_DOWN},
        {LEFT_UP, RIGHT_UP, RIGHT_DOWN, LEFT_DOWN, LEFT_DOWN, LEFT_UP}};
    MoTechFill fill = fill_of(64, 32, 1.0f);
    for (size_t i = 0; i < sizeof WHOLE / sizeof WHOLE[0]; i++) {
        memcpy(fill.index, WHOLE[i], sizeof fill.index);
        CHECK(motech_fill_covers(&fill));
    }
    for (size_t i = 0; i < sizeof PARTS / sizeof PARTS[0]; i++) {
        memcpy(fill.index, PARTS[i], sizeof fill.index);
        CHECK(!motech_fill_covers(&fill));
    }
}

/* A second color, a clear corner, a depth that hides it and a perspective each make it a draw. */
static void test_corners(void) {
    const MoTechFill whole = fill_of(64, 32, 1.0f);
    for (size_t i = 0; i < MOTECH_FILL_CORNERS; i++) {
        MoTechFill shaded = whole;
        shaded.corner[i].color[1] = 0.25f;
        CHECK(!motech_fill_covers(&shaded));
        MoTechFill behind = whole;
        behind.corner[i].clip[2] = 1.0f;
        CHECK(!motech_fill_covers(&behind));
        MoTechFill before = whole;
        before.corner[i].clip[2] = -0.5f;
        CHECK(!motech_fill_covers(&before));
        MoTechFill leaning = whole;
        leaning.corner[i].clip[3] = 2.0f;
        CHECK(!motech_fill_covers(&leaning));
        MoTechFill lost = whole;
        lost.corner[i].clip[0] = NAN;
        CHECK(!motech_fill_covers(&lost));
    }
    MoTechFill clear = whole;
    for (size_t i = 0; i < MOTECH_FILL_CORNERS; i++) {
        clear.corner[i].color[3] = 0.996f;
    }
    CHECK(!motech_fill_covers(&clear));
}

int main(void) {
    test_begin();
    test_sizes();
    test_triangles();
    test_corners();
    return test_finish();
}
