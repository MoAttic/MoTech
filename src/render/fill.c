#include "motech/fill.h"

#include <math.h>

/* The test of a rectangle against the corners of a target. */

/** The places of a clip position, and of the alpha in a color. */
enum : size_t { ACROSS, UP, DEEP, FAR, OPACITY = 3 };

/** The sides that a corner of a target lies on, whose sum is its number. */
enum : uint32_t { RIGHT = 1, UPPER = 2 };

/** Sets of corners, a bit for each number: the two diagonals and all four. */
enum : uint32_t {
    FALLING = 1u << RIGHT | 1u << UPPER,      /* from the upper left to the lower right */
    RISING = 1u << 0 | 1u << (RIGHT | UPPER), /* from the lower left to the upper right */
    ALL_CORNERS = FALLING | RISING
};

/** The corners of one triangle. */
constexpr size_t TRIANGLE = 3;

/** True when a value lies past the middle of the last pixel on either side of `pixels` of them. */
static bool past_edge(float value, uint32_t pixels) {
    return fabsf(value) >= 1.0f - 0.5f / (float)pixels;
}

/** True when a corner lies at or past one of the target and shows over a cleared depth. */
static bool corner_holds(const MoTechFill *fill, const MoTechFillCorner *corner) {
    const float *clip = corner->clip;
    const bool outside = past_edge(clip[ACROSS], fill->width) && past_edge(clip[UP], fill->height);
    const bool shown = clip[DEEP] >= 0.0f && clip[DEEP] < 1.0f;
    return outside && shown && clip[FAR] == 1.0f;
}

/** True when two colors are the same in every channel. */
static bool same_color(const float a[MOTECH_VEC4_FLOATS], const float b[MOTECH_VEC4_FLOATS]) {
    bool same = true;
    for (size_t i = 0; i < MOTECH_VEC4_FLOATS; i++) {
        same = same && a[i] == b[i];
    }
    return same;
}

/** The corners of the target that a triangle stands in, a bit for each. */
static uint32_t corners_of(const MoTechFill *fill, size_t first) {
    uint32_t corners = 0;
    for (size_t i = first; i < first + TRIANGLE; i++) {
        const float *clip = fill->corner[fill->index[i]].clip;
        const uint32_t across = clip[ACROSS] > 0.0f ? RIGHT : 0;
        const uint32_t up = clip[UP] > 0.0f ? UPPER : 0;
        corners |= 1u << (across | up);
    }
    return corners;
}

bool motech_fill_covers(const MoTechFill *fill) {
    const float *color = fill->corner[0].color;
    bool held = color[OPACITY] >= 1.0f;
    for (size_t i = 0; i < MOTECH_FILL_CORNERS; i++) {
        const MoTechFillCorner *corner = &fill->corner[i];
        held = held && corner_holds(fill, corner) && same_color(corner->color, color);
    }
    /* The two triangles share a diagonal, and their third corners lie on its two sides. */
    const uint32_t first = corners_of(fill, 0);
    const uint32_t second = corners_of(fill, TRIANGLE);
    const uint32_t shared = first & second;
    const bool halves = shared == FALLING || shared == RISING;
    return held && halves && (first | second) == ALL_CORNERS;
}
