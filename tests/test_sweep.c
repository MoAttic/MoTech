#include "check.h"
#include "motech/sweep.h"
#include "weird.h"

/*
 * The broadphase of a sweep leaves out no triangle that the body touches. The touch is measured
 * here with no regard for cost: every sphere of the body at many places of its way against the
 * nearest point of the triangle.
 */

enum { SWEEPS = 4000, PLACES = 24, SPHERES = 5, CROWD = 1999 };

static uint32_t g_roll = 2463534242u;

static float roll(float low, float high) {
    g_roll ^= g_roll << 13;
    g_roll ^= g_roll >> 17;
    g_roll ^= g_roll << 5;
    return low + (high - low) * ((float)(g_roll >> 8) / 16777216.0f);
}

static MoTechVec3 near_to(MoTechVec3 at, float spread) {
    return motech_vec3(at.x + roll(-spread, spread), at.y + roll(-spread, spread),
                       at.z + roll(-spread, spread));
}

static MoTechVec3 mix(MoTechVec3 a, MoTechVec3 b, float share) {
    return motech_vec3_add(a, motech_vec3_scale(motech_vec3_sub(b, a), share));
}

static float square_to(MoTechVec3 p, MoTechVec3 q) {
    const MoTechVec3 way = motech_vec3_sub(p, q);
    return motech_vec3_dot(way, way);
}

/* The square of the distance from a point to a segment. */
static float square_to_edge(MoTechVec3 p, MoTechVec3 a, MoTechVec3 b) {
    const MoTechVec3 edge = motech_vec3_sub(b, a);
    const float length = motech_vec3_dot(edge, edge);
    const float along =
        length > 0.0f ? motech_vec3_dot(motech_vec3_sub(p, a), edge) / length : 0.0f;
    return square_to(p, mix(a, b, fminf(fmaxf(along, 0.0f), 1.0f)));
}

/* The square of the distance from a point to a triangle. */
static float square_to_triangle(MoTechVec3 p, const MoTechVec3 t[3]) {
    const MoTechVec3 normal =
        motech_vec3_cross(motech_vec3_sub(t[1], t[0]), motech_vec3_sub(t[2], t[0]));
    const float area = motech_vec3_dot(normal, normal);
    bool inside = area > 0.0f;
    float best = INFINITY;
    for (int i = 0; i < 3; i++) {
        const MoTechVec3 next = t[(i + 1) % 3];
        const MoTechVec3 out = motech_vec3_cross(motech_vec3_sub(next, t[i]), normal);
        inside = inside && motech_vec3_dot(out, motech_vec3_sub(p, t[i])) <= 0.0f;
        best = fminf(best, square_to_edge(p, t[i], next));
    }
    if (inside) {
        const float height = motech_vec3_dot(normal, motech_vec3_sub(p, t[0]));
        best = fminf(best, height * height / area);
    }
    return best;
}

static bool touches(MoTechVec3 from, MoTechVec3 to, MoTechSweepBody body, const MoTechVec3 t[3]) {
    for (int place = 0; place <= PLACES; place++) {
        const MoTechVec3 at = mix(from, to, (float)place / (float)PLACES);
        for (int sphere = 0; sphere < SPHERES; sphere++) {
            const float lift =
                body.low + (body.high - body.low) * (float)sphere / (float)(SPHERES - 1);
            const MoTechVec3 center = motech_vec3(at.x, at.y + lift, at.z);
            if (square_to_triangle(center, t) <= body.radius * body.radius) {
                return true;
            }
        }
    }
    return false;
}

static void check_touch(void) {
    int touched = 0;
    int missed = 0;
    for (int i = 0; i < SWEEPS; i++) {
        const MoTechVec3 from = near_to(motech_vec3(0, 0, 0), i % 3 == 0 ? 20000.0f : 300.0f);
        const MoTechVec3 to = near_to(from, i % 4 == 0 ? 2000.0f : 30.0f);
        const float radius = i % 5 == 0 ? 0.0f : roll(1.0f, 40.0f);
        const MoTechSweepBody body = {radius, radius, radius + roll(-20.0f, 120.0f), 1.0f, 0.5f};
        const MoTechSweepBox box = motech_sweep_box(from, to, body);
        const MoTechVec3 a = near_to(mix(from, to, roll(0.0f, 1.0f)), 120.0f);
        const MoTechVec3 t[3] = {a, near_to(a, 90.0f), near_to(a, 90.0f)};
        const bool misses = motech_sweep_misses(&box, t[0], t[1], t[2]);
        const bool touch = touches(from, to, body, t);
        CHECK(!(misses && touch));
        touched += touch;
        missed += misses;
    }
    CHECK(touched > SWEEPS / 20);
    CHECK(missed > SWEEPS / 20);
}

static void check_edges(void) {
    const MoTechSweepBody body = {10.0f, 10.0f, 90.0f, 1.0f, 1.0f};
    const MoTechVec3 from = {0, 0, 0}, to = {100.0f, 0, 0};
    const MoTechSweepBox box = motech_sweep_box(from, to, body);
    const MoTechVec3 a = {50.0f, 0, 400.0f}, b = {60.0f, 0, 450.0f}, c = {20.0f, 0, 490.0f};
    CHECK(motech_sweep_misses(&box, a, b, c));
    CHECK(box.high.z < 30.0f);
    /* around the body, with no corner near it */
    CHECK(!motech_sweep_misses(&box, motech_vec3(-900, 0, -900), motech_vec3(900, 0, -900),
                               motech_vec3(0, 0, 900)));
    /* a corner that is no number, a sliver and a triangle with no area go to the exact test */
    CHECK(!motech_sweep_misses(&box, a, motech_vec3(NAN, NAN, NAN), c));
    CHECK(!motech_sweep_misses(&box, a, motech_vec3(1050.0f, 0, 400.0f),
                               motech_vec3(550.0f, 0, 400.0001f)));
    CHECK(!motech_sweep_misses(&box, a, a, a));
    /* a way that is no number leaves out nothing */
    const MoTechSweepBox lost = motech_sweep_box(motech_vec3(NAN, NAN, NAN), to, body);
    const MoTechSweepBox open =
        motech_sweep_box(motech_vec3(INFINITY, INFINITY, INFINITY), to, body);
    CHECK(!motech_sweep_misses(&lost, a, b, c));
    CHECK(!motech_sweep_misses(&open, motech_vec3(200.0f, 200.0f, 200.0f),
                               motech_vec3(300.0f, 200.0f, 200.0f),
                               motech_vec3(200.0f, 200.0f, 300.0f)));
}

static void check_crowd(void) {
    static int objects[CROWD];
    MoTechSweepHits hits;
    motech_sweep_hits_start(&hits);
    for (int i = 0; i < CROWD; i++) {
        CHECK(motech_sweep_hits_add(&hits, &objects[i], (float)i));
    }
    CHECK_EQ(hits.count, (size_t)CROWD);
    for (int i = 0; i < CROWD; i++) {
        CHECK(hits.items[i].object == &objects[i] && hits.items[i].at == (float)i);
    }
    motech_sweep_hits_end(&hits);
    CHECK_EQ(hits.count, (size_t)0);
    CHECK(hits.items == hits.first);
}

int main(void) {
    test_begin();
    check_touch();
    check_edges();
    check_crowd();
    return test_finish();
}
