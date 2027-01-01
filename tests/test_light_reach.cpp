/*
 * motech_light_reach of light_surface.glsl, run as C++ over packed rows. A lamp out of range loads
 * its first row alone. A lamp in range gives what motech_light_sample gives.
 */
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

extern "C" {
#include "check.h"
#include "motech/shadow.h"
}

namespace {

struct vec3 {
    float x, y, z;
    vec3() : x(0), y(0), z(0) {
    }
    explicit vec3(double v) : x(float(v)), y(float(v)), z(float(v)) {
    }
    vec3(float a, float b, float c) : x(a), y(b), z(c) {
    }
};

struct vec4 {
    vec3 xyz, rgb;
    float x, w;
};

vec3 operator-(vec3 a) {
    return {-a.x, -a.y, -a.z};
}
vec3 operator-(vec3 a, vec3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
vec3 operator*(vec3 a, float s) {
    return {a.x * s, a.y * s, a.z * s};
}
float dot(vec3 a, vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
float inversesqrt(float v) {
    return 1.0f / std::sqrt(v);
}
float max(float a, float b) {
    return a > b ? a : b;
}
float clamp(float v, float low, float high) {
    return v < low ? low : (v > high ? high : v);
}

constexpr int MOTECH_LIGHT_ROWS = MOTECH_LIGHT_ROW_ROWS;
constexpr int MOTECH_ROW_CONSTANT_FALLOFF = MOTECH_LIGHT_ROW_CONSTANT_FALLOFF;

/* The shader reads light 1, so a row of light 0 read by mistake is seen. */
MoTechLightRow g_rows[2];
int g_loads[8];
int g_load_count;

vec4 motech_light_at(int row) {
    if (g_load_count < 8) {
        g_loads[g_load_count] = row;
    }
    g_load_count++;
    float v[4];
    std::memcpy(v, reinterpret_cast<const unsigned char *>(g_rows) + sizeof(v) * size_t(row),
                sizeof(v));
    const vec3 head = {v[0], v[1], v[2]};
    return {head, head, v[0], v[3]};
}

#include "light_reach.inc"

const MoTechShadowPlan g_plan = {};

MoTechLight lamp(MoTechLightType type) {
    MoTechLight light = {};
    light.type = type;
    light.flags = MOTECH_LIGHT_NO_SHADOW;
    light.position = {0.0f, 4.0f, 0.0f};
    light.direction = {0.0f, -1.0f, 0.0f};
    light.color = {1.0f, 0.5f, 0.25f};
    light.intensity = 60.0f;
    light.attenuation = motech_attenuation_inverse_square(8.0f);
    light.inner_cone = 0.5f;
    light.outer_cone = 1.0f;
    return light;
}

vec3 reach_at(const MoTechLight &light, vec3 world, vec3 &toward) {
    CHECK_EQ(motech_light_pack(&light, 0, nullptr, &g_plan, &g_rows[1]), MOTECH_OK);
    g_load_count = 0;
    toward = vec3(7.0);
    return motech_light_reach(1, world, toward);
}

void check_black_after_one_load(const MoTechLight &light, vec3 world) {
    vec3 toward;
    const vec3 reach = reach_at(light, world, toward);
    CHECK_EQ(g_load_count, 1);
    CHECK_EQ(g_loads[0], MOTECH_LIGHT_ROWS);
    CHECK(reach.x == 0.0f && reach.y == 0.0f && reach.z == 0.0f);
    CHECK(toward.x == 0.0f && toward.y == 0.0f && toward.z == 0.0f);
}

void test_out_of_range(void) {
    for (MoTechLightType type : {MOTECH_LIGHT_POINT, MOTECH_LIGHT_SPOT}) {
        const MoTechLight light = lamp(type);
        check_black_after_one_load(light, {0.0f, -4.0f, 0.0f}); /* at the range */
        check_black_after_one_load(light, {30.0f, 0.0f, 0.0f}); /* past it */
        check_black_after_one_load(light, {0.0f, 4.0f, 0.0f});  /* in the lamp */
    }
}

/* Points under the lamp, aside in the cone, in its edge and outside it. */
void test_in_range(void) {
    const vec3 points[] = {{0, 3.5f, 0}, {1, 0, 0}, {3, 0, 1}, {6, 2, 0}, {0, 7, 0}};
    for (MoTechLightType type : {MOTECH_LIGHT_POINT, MOTECH_LIGHT_SPOT}) {
        const MoTechLight light = lamp(type);
        for (const vec3 &p : points) {
            vec3 toward;
            const vec3 reach = reach_at(light, p, toward);
            CHECK_EQ(g_load_count, 4);
            CHECK_EQ(g_loads[0], MOTECH_LIGHT_ROWS);
            MoTechLightSample sample = {};
            const bool lit = motech_light_sample(&light, {p.x, p.y, p.z}, &sample);
            CHECK_NEAR(reach.x, lit ? sample.radiance.x : 0.0f, 1e-4);
            CHECK_NEAR(reach.y, lit ? sample.radiance.y : 0.0f, 1e-4);
            CHECK_NEAR(reach.z, lit ? sample.radiance.z : 0.0f, 1e-4);
            const vec3 offset = vec3(0.0f, 4.0f, 0.0f) - p;
            const vec3 unit = offset * inversesqrt(dot(offset, offset));
            CHECK_NEAR(toward.x, unit.x, 1e-6);
            CHECK_NEAR(toward.y, unit.y, 1e-6);
            CHECK_NEAR(toward.z, unit.z, 1e-6);
        }
    }
}

/* A sun has no range. */
void test_directional(void) {
    const MoTechLight light = lamp(MOTECH_LIGHT_DIRECTIONAL);
    vec3 toward;
    const vec3 reach = reach_at(light, {100.0f, 0.0f, 100.0f}, toward);
    CHECK_EQ(g_load_count, 3);
    CHECK_EQ(g_loads[0], MOTECH_LIGHT_ROWS);
    CHECK_NEAR(reach.x, 60.0f, 1e-4);
    CHECK_NEAR(reach.y, 30.0f, 1e-4);
    CHECK_NEAR(reach.z, 15.0f, 1e-4);
    CHECK(toward.x == 0.0f && toward.y == 1.0f && toward.z == 0.0f);
}

} // namespace

int main() {
    test_begin();
    test_out_of_range();
    test_in_range();
    test_directional();
    return test_finish();
}
