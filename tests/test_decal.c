#include "check.h"
#include "motech/decal.h"

/* The mark sits 0.25 before an edge or a corner at x = 1 and is 1 wide and 1 high, so 0.75 of it
 * lies on the floor and 0.25 past the line. */

static constexpr size_t ROOM = 256;
static constexpr float LIFTED = 0.004f;

/** The area of a list of triangles. */
static float area_of(const MoTechSceneVertex *v, size_t count) {
    float area = 0.0f;
    for (size_t i = 0; i + 2 < count; i += 3) {
        MoTechVec3 a = motech_vec3_sub(v[i + 1].position, v[i].position);
        MoTechVec3 b = motech_vec3_sub(v[i + 2].position, v[i].position);
        area += 0.5f * motech_vec3_length(motech_vec3_cross(a, b));
    }
    return area;
}

/** The area of the same triangles in the picture. */
static float picture_of(const MoTechSceneVertex *v, size_t count) {
    float area = 0.0f;
    for (size_t i = 0; i + 2 < count; i += 3) {
        area += 0.5f * fabsf((v[i + 1].u - v[i].u) * (v[i + 2].v - v[i].v) -
                             (v[i + 2].u - v[i].u) * (v[i + 1].v - v[i].v));
    }
    return area;
}

static MoTechDecal mark_at(float x) {
    return (MoTechDecal){.center = {x, 0, 0},
                         .normal = {0, 2, 0},
                         .up = {0, 0, 3},
                         .half_width = 0.5f,
                         .half_height = 0.5f,
                         .depth = 0.6f,
                         .min_facing = MOTECH_DECAL_LEAST_FACING,
                         .offset = LIFTED,
                         .color = {1, 0, 0, 1}};
}

/** The floor up to x = 1 and a second face of 4 corners, counter clockwise from its front. */
static size_t project(const MoTechVec3 second[static 4], const MoTechDecal *mark,
                      MoTechSceneVertex out[static ROOM]) {
    const MoTechVec3 corners[8] = {{-2, 0, -2}, {-2, 0, 2}, {1, 0, 2}, {1, 0, -2},
                                   second[0],   second[1],  second[2], second[3]};
    static const uint32_t indices[12] = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
    static const uint16_t surfaces[4] = {0};
    const MoTechLevelMesh mesh = {.vertices = corners,
                                  .indices = indices,
                                  .surfaces = surfaces,
                                  .vertex_count = 8,
                                  .triangle_count = 4};
    size_t count = 0;
    CHECK_EQ(motech_decal_project(&mesh, mark, out, ROOM, &count), MOTECH_OK);
    CHECK_EQ(count % 3, 0u);
    for (size_t i = 0; i < count; i++) {
        CHECK(out[i].u >= -1e-5f && out[i].u <= 1.00001f);
        CHECK(out[i].v >= -1e-5f && out[i].v <= 1.00001f);
    }
    return count;
}

static const MoTechVec3 RISING[4] = {{1, 0, -2}, {1, 0, 2}, {1, 2, 2}, {1, 2, -2}};
static const MoTechVec3 DROPPING[4] = {{1, 0, -2}, {1, 0, 2}, {1, -2, 2}, {1, -2, -2}};
static const MoTechVec3 AWAY[4] = {{1, 2, -2}, {1, 2, 2}, {1, 0, 2}, {1, 0, -2}};
static const MoTechVec3 RAMP[4] = {{1, 0, -2}, {1, 0, 2}, {2, 1, 2}, {2, 1, -2}};

/* Over a corner, an edge and a ramp the picture keeps its size: nothing stretches. */
static void test_wraps(void) {
    static MoTechSceneVertex out[ROOM];
    const MoTechVec3 *const shapes[3] = {RISING, DROPPING, RAMP};
    const MoTechDecal mark = mark_at(0.75f);
    for (size_t s = 0; s < 3; s++) {
        size_t count = project(shapes[s], &mark, out);
        CHECK_NEAR(area_of(out, count), 1.0, 1e-4);
        CHECK_NEAR(picture_of(out, count), 1.0, 1e-4);
        size_t folded = 0;
        for (size_t i = 0; i < count; i++) {
            MoTechVec3 p = out[i].position;
            /* every vertex is lifted off the floor or off the other face, never floating */
            float over_floor = fabsf(p.y - LIFTED);
            folded += over_floor > 1e-4f ? 1u : 0u;
            CHECK_NEAR(motech_vec3_length(out[i].normal), 1.0, 1e-5);
        }
        CHECK(folded > 0);
    }
    /* a hit right on the line marks both faces, half on each */
    const MoTechDecal on_line = mark_at(1.0f);
    for (size_t s = 0; s < 3; s++) {
        CHECK_NEAR(area_of(out, project(shapes[s], &on_line, out)), 1.0, 1e-4);
    }
}

static void test_facing(void) {
    static MoTechSceneVertex out[ROOM];
    MoTechDecal mark = mark_at(0.75f);
    /* the back of a thin wall takes nothing */
    CHECK_NEAR(area_of(out, project(AWAY, &mark, out)), 0.75, 1e-4);
    /* a game that asks for faces near the hit normal gets no wall */
    mark.min_facing = 0.35f;
    CHECK_NEAR(area_of(out, project(RISING, &mark, out)), 0.75, 1e-4);
    CHECK_NEAR(area_of(out, project(RAMP, &mark, out)), 1.0, 1e-4);
    /* a mark in the open floor is whole and flat */
    mark = mark_at(-0.5f);
    size_t count = project(RISING, &mark, out);
    CHECK_NEAR(area_of(out, count), 1.0, 1e-4);
    for (size_t i = 0; i < count; i++) {
        CHECK_NEAR(out[i].position.y, LIFTED, 1e-6);
    }
    /* a floor deeper than the box takes nothing */
    mark.center.y = 1.0f;
    CHECK_EQ(project(RISING, &mark, out), 0u);
}

static void test_refusals(void) {
    static MoTechSceneVertex out[ROOM];
    static const MoTechVec3 corners[3] = {{-1, 0, -1}, {0, 0, 1}, {1, 0, -1}};
    static const uint32_t indices[3] = {0, 1, 2};
    static const uint16_t surfaces[1] = {0};
    MoTechLevelMesh mesh = {.vertices = corners,
                            .indices = indices,
                            .surfaces = surfaces,
                            .vertex_count = 3,
                            .triangle_count = 1};
    MoTechDecal mark = mark_at(0);
    size_t count = 7;
    CHECK_EQ(motech_decal_project(nullptr, &mark, out, ROOM, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_decal_project(&mesh, nullptr, out, ROOM, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_decal_project(&mesh, &mark, nullptr, ROOM, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_decal_project(&mesh, &mark, out, ROOM, nullptr), MOTECH_ERR_INVALID);
    out[0].u = 9;
    CHECK_EQ(motech_decal_project(&mesh, &mark, out, 2, &count), MOTECH_ERR_FULL);
    CHECK(out[0].u == 9 && count == 7);
    mesh.triangle_count = 0;
    CHECK_EQ(motech_decal_project(&mesh, &mark, out, ROOM, &count), MOTECH_ERR_INVALID);
    mesh.triangle_count = 1;
    MoTechDecal bad[7] = {mark, mark, mark, mark, mark, mark, mark};
    bad[0].up = bad[0].normal;
    bad[1].half_width = 0;
    bad[2].depth = NAN;
    bad[3].min_facing = -0.75f;
    bad[4].min_facing = 1;
    bad[5].offset = -1;
    bad[6].color[2] = INFINITY;
    for (size_t i = 0; i < 7; i++) {
        CHECK_EQ(motech_decal_project(&mesh, &bad[i], out, ROOM, &count), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(count, 7u);
}

static void test_ring(void) {
    MoTechDecalSlot slots[3];
    MoTechDecalRing ring;
    CHECK_EQ(motech_decal_ring_init(nullptr, slots, 3, 2, 10), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_decal_ring_init(&ring, nullptr, 3, 2, 10), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_decal_ring_init(&ring, slots, 3, 0, 10), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_decal_ring_init(&ring, slots, 1, 2, 10), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_decal_ring_init(&ring, slots, 3, 2, 10), MOTECH_OK);
    uint32_t slot = 9;
    CHECK_EQ(motech_decal_ring_push(nullptr, 0, &slot), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_decal_ring_push(&ring, 0, nullptr), MOTECH_ERR_INVALID);
    CHECK_NEAR(motech_decal_ring_alpha(&ring, 0, 0), 0.0, 0.0);
    for (uint32_t i = 0; i < 2; i++) {
        CHECK_EQ(motech_decal_ring_push(&ring, i, &slot), MOTECH_OK);
        CHECK_EQ(slot, i);
    }
    CHECK_NEAR(motech_decal_ring_alpha(&ring, 2, 2), 0.0, 0.0);
    CHECK_EQ(motech_decal_ring_push(&ring, 5, &slot), MOTECH_OK);
    CHECK_EQ(slot, 2u);
    CHECK_NEAR(motech_decal_ring_alpha(&ring, 0, 10), 0.5, 1e-6);
    CHECK_NEAR(motech_decal_ring_alpha(&ring, 1, 10), 1.0, 0.0);
    CHECK_NEAR(motech_decal_ring_alpha(&ring, 0, 15), 0.0, 0.0);
    CHECK_NEAR(motech_decal_ring_alpha(&ring, 3, 10), 0.0, 0.0);
    /* a full ring gives up its oldest mark at once and the next one starts to fade */
    CHECK_EQ(motech_decal_ring_push(&ring, 6, &slot), MOTECH_OK);
    CHECK_EQ(slot, 0u);
    CHECK_NEAR(motech_decal_ring_alpha(&ring, 0, 6), 1.0, 0.0);
    CHECK_NEAR(motech_decal_ring_alpha(&ring, 1, 11), 0.5, 1e-6);
    CHECK_NEAR(motech_decal_ring_alpha(&ring, 2, 11), 1.0, 0.0);
}

int main(void) {
    test_begin();
    test_wraps();
    test_facing();
    test_refusals();
    test_ring();
    return test_finish();
}
