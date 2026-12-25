#include <float.h>
#include <string.h>

#include "check.h"
#include "motech/conformance.h"
#include "motech/render.h"
#include "weird.h"

static const MoTechRendererApi *g_api;
static uint8_t g_buf[64 * 64 * 4];

static const uint8_t *px(uint32_t w, uint32_t x, uint32_t y) {
    return g_buf + ((size_t)y * w + x) * 4u;
}

static bool is_color(const uint8_t *p, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return p[0] == r && p[1] == g && p[2] == b && p[3] == a;
}

static MoTechQuad solid(float x, float y, float w, float h, MoTechColor c) {
    MoTechQuad q = {{x, y, w, h}, {0, 0, 0, 0}, nullptr, c};
    return q;
}

static void begin(uint32_t w, uint32_t h) {
    CHECK_EQ(g_api->begin_frame(g_api->self, w, h), MOTECH_OK);
}

static void finish(uint32_t w, uint32_t h) {
    uint32_t rw = 0, rh = 0;
    CHECK_EQ(g_api->end_frame(g_api->self), MOTECH_OK);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, sizeof(g_buf), &rw, &rh), MOTECH_OK);
    CHECK_EQ(rw, w);
    CHECK_EQ(rh, h);
}

static void test_frame_rules(void) {
    MoTechQuad q = solid(0, 0, 1, 1, (MoTechColor){1, 2, 3, 255});
    uint32_t w, h;
    CHECK(motech_renderer_api_complete(g_api));
    CHECK_EQ(g_api->draw_quad(g_api->self, &q), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->end_frame(g_api->self), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, sizeof(g_buf), &w, &h), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_frame(g_api->self, 0, 4), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_frame(g_api->self, 4, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_frame(g_api->self, MOTECH_RENDER_MAX_DIMENSION + 1u, 4),
             MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_frame(g_api->self, 4, MOTECH_RENDER_MAX_DIMENSION + 1u),
             MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->begin_frame(g_api->self, UINT32_MAX, UINT32_MAX), MOTECH_ERR_INVALID);
    begin(4, 4);
    CHECK_EQ(g_api->begin_frame(g_api->self, 4, 4), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, sizeof(g_buf), &w, &h), MOTECH_ERR_INVALID);
    finish(4, 4);

    /* a size query and a buffer that is too small */
    CHECK_EQ(g_api->readback_rgba(g_api->self, nullptr, 0, &w, &h), MOTECH_ERR_FULL);
    CHECK_EQ(w, 4u);
    CHECK_EQ(h, 4u);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, 63, &w, &h), MOTECH_ERR_FULL);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, 64, &w, &h), MOTECH_OK);
}

static void test_clear_and_quad(void) {
    begin(8, 8);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){10, 20, 30, 255}), MOTECH_OK);
    /* pixel centers decide: x 1.4 to 3.4 covers the centers 1.5 and 2.5 */
    MoTechQuad q = solid(1.4f, 1.4f, 2.0f, 2.0f, (MoTechColor){200, 100, 50, 255});
    CHECK_EQ(g_api->draw_quad(g_api->self, &q), MOTECH_OK);
    finish(8, 8);
    CHECK(is_color(px(8, 0, 0), 10, 20, 30, 255));
    CHECK(is_color(px(8, 0, 1), 10, 20, 30, 255));
    CHECK(is_color(px(8, 1, 1), 200, 100, 50, 255));
    CHECK(is_color(px(8, 2, 2), 200, 100, 50, 255));
    CHECK(is_color(px(8, 3, 2), 10, 20, 30, 255));
    CHECK(is_color(px(8, 2, 3), 10, 20, 30, 255));

    /* empty and inverted quads draw nothing, and a quad off the target is clipped */
    begin(8, 8);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
    MoTechQuad none = solid(2, 2, 0, 5, (MoTechColor){255, 255, 255, 255});
    MoTechQuad neg = solid(2, 2, -3, 5, (MoTechColor){255, 255, 255, 255});
    MoTechQuad far = solid(-50, -50, 200, 200, (MoTechColor){9, 9, 9, 255});
    MoTechQuad away = solid(100, 100, 5, 5, (MoTechColor){255, 255, 255, 255});
    CHECK_EQ(g_api->draw_quad(g_api->self, &none), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &neg), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &away), MOTECH_OK);
    finish(8, 8);
    CHECK(is_color(px(8, 3, 3), 0, 0, 0, 255));
    begin(8, 8);
    CHECK_EQ(g_api->draw_quad(g_api->self, &far), MOTECH_OK);
    finish(8, 8);
    CHECK(is_color(px(8, 0, 0), 9, 9, 9, 255));
    CHECK(is_color(px(8, 7, 7), 9, 9, 9, 255));
}

static void test_blend_and_tint(void) {
    begin(4, 4);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
    MoTechQuad glass = solid(0, 0, 2, 2, (MoTechColor){255, 255, 255, 128});
    MoTechQuad zero = solid(2, 0, 2, 2, (MoTechColor){255, 255, 255, 0});
    CHECK_EQ(g_api->draw_quad(g_api->self, &glass), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &zero), MOTECH_OK);
    finish(4, 4);
    CHECK(is_color(px(4, 0, 0), 128, 128, 128, 255));
    CHECK(is_color(px(4, 3, 0), 0, 0, 0, 255));

    /* a transparent target keeps straight alpha */
    begin(4, 4);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 0}), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &glass), MOTECH_OK);
    finish(4, 4);
    CHECK(is_color(px(4, 0, 0), 128, 128, 128, 128));

    /* the tint multiplies the texel */
    static const uint8_t texel[4] = {200, 100, 50, 255};
    MoTechImage img = {1, 1, texel};
    MoTechQuad tinted = {{0, 0, 2, 2}, {0, 0, 0, 0}, &img, {128, 128, 128, 255}};
    begin(4, 4);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &tinted), MOTECH_OK);
    finish(4, 4);
    CHECK(is_color(px(4, 1, 1), 100, 50, 25, 255));
}

static void test_texture(void) {
    static const uint8_t tex[2 * 2 * 4] = {255, 0, 0,   255, 0,   255, 0,   255,
                                           0,   0, 255, 255, 255, 255, 255, 255};
    MoTechImage img = {2, 2, tex};
    MoTechQuad q = {{0, 0, 4, 4}, {0, 0, 0, 0}, &img, {255, 255, 255, 255}};
    begin(4, 4);
    CHECK_EQ(g_api->draw_quad(g_api->self, &q), MOTECH_OK);
    finish(4, 4);
    CHECK(is_color(px(4, 0, 0), 255, 0, 0, 255));
    CHECK(is_color(px(4, 1, 1), 255, 0, 0, 255));
    CHECK(is_color(px(4, 2, 0), 0, 255, 0, 255));
    CHECK(is_color(px(4, 1, 3), 0, 0, 255, 255));
    CHECK(is_color(px(4, 3, 3), 255, 255, 255, 255));

    /* a source rect picks one texel */
    MoTechQuad part = {{0, 0, 4, 4}, {1, 1, 1, 1}, &img, {255, 255, 255, 255}};
    begin(4, 4);
    CHECK_EQ(g_api->draw_quad(g_api->self, &part), MOTECH_OK);
    finish(4, 4);
    CHECK(is_color(px(4, 0, 0), 255, 255, 255, 255));
    CHECK(is_color(px(4, 3, 3), 255, 255, 255, 255));

    MoTechImage bad = {0, 0, nullptr};
    MoTechQuad broken = {{0, 0, 4, 4}, {0, 0, 0, 0}, &bad, {255, 255, 255, 255}};
    begin(4, 4);
    CHECK_EQ(g_api->draw_quad(g_api->self, &broken), MOTECH_ERR_INVALID);
    finish(4, 4);
}

static void test_9slice(void) {
    uint8_t tex[3 * 3 * 4];
    for (size_t i = 0; i < 9; i++) {
        bool corner = (i % 3 != 1) && (i / 3 != 1);
        uint8_t v = i == 4 ? 3 : (corner ? 1 : 2);
        tex[i * 4] = (uint8_t)(v * 80);
        tex[i * 4 + 1] = 0;
        tex[i * 4 + 2] = 0;
        tex[i * 4 + 3] = 255;
    }
    MoTechImage img = {3, 3, tex};
    MoTech9Slice s = {{0, 0, 10, 8}, {2, 2, 2, 2}, &img, {1, 1, 1, 1}, {255, 255, 255, 255}};
    begin(10, 8);
    CHECK_EQ(g_api->draw_9slice(g_api->self, &s), MOTECH_OK);
    finish(10, 8);
    CHECK_EQ(px(10, 0, 0)[0], 80); /* corners keep their size */
    CHECK_EQ(px(10, 1, 1)[0], 80);
    CHECK_EQ(px(10, 9, 7)[0], 80);
    CHECK_EQ(px(10, 8, 6)[0], 80);
    CHECK_EQ(px(10, 2, 0)[0], 160); /* edges stretch */
    CHECK_EQ(px(10, 7, 0)[0], 160);
    CHECK_EQ(px(10, 0, 4)[0], 160);
    CHECK_EQ(px(10, 5, 4)[0], 240); /* center stretches */
    CHECK_EQ(px(10, 2, 2)[0], 240);
    CHECK_EQ(px(10, 7, 5)[0], 240);

    /* borders that do not fit shrink together and still cover the panel */
    MoTech9Slice tight = {{0, 0, 4, 4}, {4, 4, 4, 4}, &img, {1, 1, 1, 1}, {255, 255, 255, 255}};
    begin(4, 4);
    CHECK_EQ(g_api->draw_9slice(g_api->self, &tight), MOTECH_OK);
    finish(4, 4);
    for (uint32_t y = 0; y < 4; y++) {
        for (uint32_t x = 0; x < 4; x++) {
            CHECK_EQ(px(4, x, y)[0], 80);
            CHECK_EQ(px(4, x, y)[3], 255);
        }
    }
    MoTech9Slice no_image = {
        {0, 0, 4, 4}, {1, 1, 1, 1}, nullptr, {1, 1, 1, 1}, {255, 255, 255, 255}};
    begin(4, 4);
    CHECK_EQ(g_api->draw_9slice(g_api->self, &no_image), MOTECH_ERR_INVALID);
    finish(4, 4);
}

static void test_mesh(void) {
    static const MoTechColor white = {255, 255, 255, 255};
    static const MoTechVertex tri[3] = {{0, 0, white}, {8, 0, white}, {0, 8, white}};
    MoTechMesh m = {tri, 3, nullptr, 0};
    begin(10, 10);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &m), MOTECH_OK);
    finish(10, 10);
    int covered = 0;
    for (uint32_t y = 0; y < 10; y++) {
        for (uint32_t x = 0; x < 10; x++) {
            covered += px(10, x, y)[0] == 255;
        }
    }
    CHECK_EQ(covered, 28); /* centers with x + y + 1 < 8, the diagonal itself is out */

    /* two triangles of a square share an edge: no pixel is drawn twice or missed */
    static const MoTechColor half = {255, 255, 255, 128};
    static const MoTechVertex square[4] = {{0, 0, half}, {8, 0, half}, {8, 8, half}, {0, 8, half}};
    static const uint32_t idx[6] = {0, 1, 2, 0, 2, 3};
    MoTechMesh quad = {square, 4, idx, 6};
    begin(10, 10);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &quad), MOTECH_OK);
    finish(10, 10);
    for (uint32_t y = 0; y < 10; y++) {
        for (uint32_t x = 0; x < 10; x++) {
            CHECK_EQ(px(10, x, y)[0], (x < 8 && y < 8) ? 128 : 0);
        }
    }

    /* winding does not matter, the first vertex gives the color, order is painter order */
    static const MoTechVertex ccw[3] = {
        {0, 0, {255, 0, 0, 255}}, {0, 8, {0, 255, 0, 255}}, {8, 0, {0, 0, 255, 255}}};
    MoTechMesh flipped = {ccw, 3, nullptr, 0};
    begin(10, 10);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &flipped), MOTECH_OK);
    finish(10, 10);
    CHECK(is_color(px(10, 1, 1), 255, 0, 0, 255));

    /* camera and viewport move the mesh */
    static const MoTechVertex small[3] = {{0, 0, white}, {2, 0, white}, {0, 2, white}};
    MoTechMesh sm = {small, 3, nullptr, 0};
    MoTechCamera cam = {-4, -4, 2};
    begin(16, 16);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &sm), MOTECH_OK);
    finish(16, 16);
    CHECK_EQ(px(16, 8, 8)[0], 255); /* world (0, 0) at 8, 8 */
    CHECK_EQ(px(16, 9, 9)[0], 255);
    CHECK_EQ(px(16, 7, 7)[0], 0);
    CHECK_EQ(px(16, 12, 12)[0], 0);

    /* bad meshes */
    static const uint32_t out_of_range[3] = {0, 1, 7};
    MoTechMesh bad_index = {tri, 3, out_of_range, 3};
    MoTechMesh odd = {tri, 2, nullptr, 0};
    MoTechMesh missing = {nullptr, 3, nullptr, 0};
    MoTechMesh empty = {nullptr, 0, nullptr, 0};
    begin(4, 4);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &bad_index), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &odd), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &missing), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &empty), MOTECH_OK);
    CHECK_EQ(g_api->draw_mesh(g_api->self, nullptr), MOTECH_ERR_INVALID);
    finish(4, 4);
}

static void test_camera_and_viewport(void) {
    MoTechColor c = {255, 255, 255, 255};
    begin(16, 16);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
    CHECK_EQ(g_api->set_viewport(g_api->self, (MoTechViewport){8, 8, 8, 8}), MOTECH_OK);
    MoTechCamera cam = {1, 1, 2};
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    MoTechQuad q = solid(1, 1, 2, 2, c); /* screen 8..12 */
    MoTechQuad wide = solid(-100, -100, 400, 400, (MoTechColor){0, 255, 0, 255});
    CHECK_EQ(g_api->draw_quad(g_api->self, &q), MOTECH_OK);
    finish(16, 16);
    CHECK_EQ(px(16, 8, 8)[0], 255);
    CHECK_EQ(px(16, 11, 11)[0], 255);
    CHECK_EQ(px(16, 12, 12)[0], 0);
    CHECK_EQ(px(16, 7, 7)[0], 0);

    /* the viewport clips, and a zero viewport selects the whole target again */
    begin(16, 16);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
    CHECK_EQ(g_api->set_viewport(g_api->self, (MoTechViewport){4, 4, 8, 8}), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &wide), MOTECH_OK);
    CHECK_EQ(g_api->set_viewport(g_api->self, (MoTechViewport){0, 0, 0, 0}), MOTECH_OK);
    MoTechQuad dot = solid(0, 0, 1, 1, c);
    CHECK_EQ(g_api->draw_quad(g_api->self, &dot), MOTECH_OK);
    finish(16, 16);
    CHECK_EQ(px(16, 3, 3)[1], 0);
    CHECK_EQ(px(16, 4, 4)[1], 255);
    CHECK_EQ(px(16, 11, 11)[1], 255);
    CHECK_EQ(px(16, 12, 12)[1], 0);
    CHECK_EQ(px(16, 0, 0)[0], 255);

    /* a viewport that sticks out of the target is clipped to it */
    begin(16, 16);
    CHECK_EQ(g_api->set_viewport(g_api->self, (MoTechViewport){-4, 12, 40, 40}), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &wide), MOTECH_OK);
    finish(16, 16);
    CHECK_EQ(px(16, 0, 12)[1], 255);
    CHECK_EQ(px(16, 15, 15)[1], 255);

    /* a new frame resets both, bad values are refused */
    begin(16, 16);
    CHECK_EQ(g_api->draw_quad(g_api->self, &dot), MOTECH_OK);
    MoTechCamera zero = {0, 0, 0};
    MoTechCamera not_a_number = {NAN, 0, 1};
    CHECK_EQ(g_api->set_camera(g_api->self, &zero), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_camera(g_api->self, &not_a_number), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_camera(g_api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_viewport(g_api->self, (MoTechViewport){0, 0, -1, 4}), MOTECH_ERR_INVALID);
    finish(16, 16);
    CHECK_EQ(px(16, 0, 0)[0], 255);
}

static uint64_t scene_hash(void) {
    static const uint8_t tex[2 * 2 * 4] = {255, 0, 0,   255, 0,   255, 0, 255,
                                           0,   0, 255, 255, 255, 255, 0, 128};
    MoTechImage img = {2, 2, tex};
    static const MoTechVertex tri[3] = {{3.3f, 2.2f, {250, 20, 20, 255}},
                                        {28.7f, 9.1f, {0, 0, 0, 255}},
                                        {7.5f, 27.9f, {0, 0, 0, 255}}};
    MoTechMesh mesh = {tri, 3, nullptr, 0};
    MoTechQuad q = {{5.5f, 6.25f, 13.3f, 9.7f}, {0, 0, 0, 0}, &img, {240, 250, 255, 200}};
    MoTech9Slice s = {{10, 12, 20, 18}, {3, 3, 3, 3}, &img, {1, 1, 1, 1}, {255, 255, 255, 180}};
    MoTechCamera cam = {1.5f, -0.5f, 1.25f};
    begin(32, 32);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){12, 34, 56, 255}), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &cam), MOTECH_OK);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &mesh), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &q), MOTECH_OK);
    CHECK_EQ(g_api->draw_9slice(g_api->self, &s), MOTECH_OK);
    finish(32, 32);
    return motech_render_hash(g_buf, (size_t)32 * 32 * 4);
}

static void test_determinism(void) {
    uint64_t a = scene_hash();
    uint64_t b = scene_hash();
    CHECK_EQ(a, b);
    /* a second renderer with other history gives the same frame */
    MoTechSoftRenderer *other = motech_soft_renderer_create();
    const MoTechRendererApi *saved = g_api;
    g_api = motech_soft_renderer_api(other);
    begin(7, 3);
    finish(7, 3);
    CHECK_EQ(scene_hash(), a);
    g_api = saved;
    motech_soft_renderer_destroy(other);
    /* pinned: integer blending and edge functions must not drift between compilers */
    CHECK_EQ(a, 0xea405fd6fa880ea1ull);
    CHECK_EQ(motech_render_hash(nullptr, 0), 0xcbf29ce484222325ull);
}

static void test_conformance(void) {
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_render(&report, g_api), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 20u);

    /* a table with a hole is reported */
    MoTechRendererApi broken = *g_api;
    broken.draw_mesh = nullptr;
    CHECK(!motech_renderer_api_complete(&broken));
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_render(&report, &broken), MOTECH_ERR_CONTRACT);
    CHECK(report.first_failure[0] != 0);
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_render(&report, nullptr), MOTECH_ERR_CONTRACT);
}

/* Frames of weird sizes, read back into a buffer that holds the largest of them. */
constexpr size_t BIG_BYTES = (size_t)1337 * 777 * 4;
static_assert((size_t)419 * 1999 * 4 <= BIG_BYTES, "the tall frame must fit");
static uint8_t g_big[BIG_BYTES];

static void big_finish(uint32_t w, uint32_t h) {
    uint32_t rw = 0;
    uint32_t rh = 0;
    CHECK_EQ(g_api->end_frame(g_api->self), MOTECH_OK);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_big, sizeof(g_big), &rw, &rh), MOTECH_OK);
    CHECK_EQ(rw, w);
    CHECK_EQ(rh, h);
}

/* Pixels whose centers fall in [lo, hi) once the span is cut to a side of the given length. */
static uint32_t centers_in(float lo, float hi, uint32_t side) {
    float a = fmaxf(ceilf(lo - 0.5f), 0.0f);
    float b = fminf(ceilf(hi - 0.5f), (float)side);
    return a < b ? (uint32_t)(b - a) : 0u;
}

static uint32_t count_red(uint32_t w, uint32_t h, uint8_t red) {
    uint32_t n = 0;
    for (size_t i = 0; i < (size_t)w * h; i++) {
        n += g_big[i * 4u] == red ? 1u : 0u;
    }
    return n;
}

static void test_weird_frames(void) {
    /* the widest and the tallest frames hold one row or one column, and the size round trips */
    begin(20000, 1);
    float x0 = (float)(weird_fraction(1) * 9000.0);
    float span = (float)(weird_fraction(2) * 9000.0 + 3000.0);
    MoTechQuad row = solid(x0, 0, span, 1, (MoTechColor){200, 0, 0, 255});
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){100, 0, 0, 255}), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &row), MOTECH_OK);
    big_finish(20000, 1);
    CHECK_EQ(count_red(20000, 1, 200), centers_in(x0, x0 + span, 20000));
    CHECK_EQ(count_red(20000, 1, 100), 20000u - centers_in(x0, x0 + span, 20000));

    begin(1, 10984);
    float y0 = (float)(weird_fraction(3) * 4000.0);
    float tall = (float)(weird_fraction(4) * 4000.0 + 5000.0);
    MoTechQuad column = solid(0, y0, 1, tall, (MoTechColor){200, 0, 0, 255});
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){100, 0, 0, 255}), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &column), MOTECH_OK);
    big_finish(1, 10984);
    CHECK_EQ(count_red(1, 10984, 200), centers_in(y0, y0 + tall, 10984));

    /* a size query on a 20000 wide frame needs exactly 20000 * 2 * 4 bytes */
    begin(20000, 2);
    CHECK_EQ(g_api->end_frame(g_api->self), MOTECH_OK);
    uint32_t w = 0;
    uint32_t h = 0;
    CHECK_EQ(g_api->readback_rgba(g_api->self, nullptr, 0, &w, &h), MOTECH_ERR_FULL);
    CHECK_EQ(w, 20000u);
    CHECK_EQ(h, 2u);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_big, (size_t)20000 * 2 * 4 - 1, &w, &h),
             MOTECH_ERR_FULL);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_big, (size_t)20000 * 2 * 4, &w, &h), MOTECH_OK);

    /* a 1337 by 777 frame: a quad at fractional edges covers exactly the centers inside it */
    begin(1337, 777);
    float qx = (float)(weird_fraction(5) * 300.0);
    float qy = (float)(weird_fraction(6) * 200.0);
    float qw = (float)(weird_fraction(7) * 500.0 + 400.0);
    float qh = (float)(weird_fraction(8) * 300.0 + 300.0);
    MoTechQuad box = solid(qx, qy, qw, qh, (MoTechColor){200, 0, 0, 255});
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){100, 0, 0, 255}), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &box), MOTECH_OK);
    big_finish(1337, 777);
    uint32_t cols = centers_in(qx, qx + qw, 1337);
    uint32_t rows = centers_in(qy, qy + qh, 777);
    CHECK_EQ(count_red(1337, 777, 200), cols * rows);
    CHECK_EQ(g_big[((size_t)776 * 1337 + 1336) * 4u], 100);
}

static void test_weird_mesh(void) {
    /* a right triangle with legs A and B inside a 419 by 1999 frame, corner at (OX, OY): centers
     * below the diagonal are covered, centers exactly on it follow the top left rule */
    constexpr uint32_t W = 419;
    constexpr uint32_t H = 1999;
    constexpr uint64_t OX = 61;
    constexpr uint64_t OY = 1433;
    constexpr uint64_t A = 277;
    constexpr uint64_t B = 519;
    static const MoTechColor white = {255, 255, 255, 255};
    MoTechVertex tri[3] = {{(float)OX, (float)OY, white},
                           {(float)(OX + A), (float)OY, white},
                           {(float)OX, (float)(OY + B), white}};
    MoTechMesh m = {tri, 3, nullptr, 0};
    begin(W, H);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &m), MOTECH_OK);
    big_finish(W, H);
    uint64_t below = 0;
    uint64_t on = 0;
    for (uint64_t y = 0; y < B; y++) {
        /* exact integers: (2x + 1) / (2A) + (2y + 1) / (2B) against 1, scaled by 2 A B */
        for (uint64_t x = 0; x < A; x++) {
            uint64_t lhs = B * (2 * x + 1) + A * (2 * y + 1);
            below += lhs < 2ull * A * B ? 1u : 0u;
            on += lhs == 2ull * A * B ? 1u : 0u;
        }
    }
    uint32_t covered = count_red(W, H, 255);
    CHECK(covered >= below);
    CHECK(covered <= below + on);

    /* a camera zoom of any size leaves no overflow: the vertex far off screen is refused whole */
    MoTechCamera huge = {0, 0, 1.0e30f};
    begin(8, 8);
    CHECK_EQ(g_api->set_camera(g_api->self, &huge), MOTECH_OK);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &m), MOTECH_ERR_INVALID);
    MoTechCamera five = {0, 0, 5.0f};
    MoTechVertex far_tri[3] = {
        {-1.0e6f, -1.0e6f, white}, {1.0e6f, -1.0e6f, white}, {-1.0e6f, 1.0e6f, white}};
    MoTechMesh far_mesh = {far_tri, 3, nullptr, 0};
    CHECK_EQ(g_api->set_camera(g_api->self, &five), MOTECH_OK);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &far_mesh), MOTECH_ERR_INVALID);
    /* at zoom 2 the same triangle spans 4 million pixels and is drawn, covering every pixel */
    MoTechCamera two = {-50.0f, -50.0f, 2.0f};
    CHECK_EQ(g_api->set_camera(g_api->self, &two), MOTECH_OK);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &far_mesh), MOTECH_OK);
    finish(8, 8);
    for (uint32_t y = 0; y < 8; y++) {
        for (uint32_t x = 0; x < 8; x++) {
            CHECK_EQ(px(8, x, y)[0], 255);
        }
    }
}

/* A quad that is not finite is refused whole, with and without an image. */
static void test_weird_quads(void) {
    static const uint8_t texel[4] = {9, 9, 9, 255};
    MoTechImage image = {1, 1, texel};
    MoTechQuad good = {{0, 0, 4, 4}, {0, 0, 1, 1}, &image, {255, 255, 255, 255}};
    static const float bad[] = {NAN, INFINITY, -INFINITY};
    begin(4, 4);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){7, 7, 7, 255}), MOTECH_OK);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        for (size_t member = 0; member < 8; member++) {
            MoTechQuad q = good;
            float *slots[8] = {&q.dst.x, &q.dst.y, &q.dst.w, &q.dst.h,
                               &q.src.x, &q.src.y, &q.src.w, &q.src.h};
            *slots[member] = bad[i];
            CHECK_EQ(g_api->draw_quad(g_api->self, &q), MOTECH_ERR_INVALID);
            q.image = nullptr;
            CHECK_EQ(g_api->draw_quad(g_api->self, &q),
                     member < 4 ? MOTECH_ERR_INVALID : MOTECH_OK);
            CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){7, 7, 7, 255}), MOTECH_OK);
        }
    }
    /* a camera whose offset leaves the float range */
    MoTechCamera far_away = {FLT_MAX, 0, 1.0e10f};
    CHECK_EQ(g_api->set_camera(g_api->self, &far_away), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &good), MOTECH_ERR_INVALID);
    finish(4, 4);
    CHECK(is_color(px(4, 0, 0), 7, 7, 7, 255));
    CHECK(is_color(px(4, 3, 3), 7, 7, 7, 255));
}

/* A shape far from the origin stays where it is: nothing moves it onto or off the target. */
static void test_far_coordinates(void) {
    MoTechColor red = {200, 0, 0, 255};
    begin(20000, 1);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){100, 0, 0, 255}), MOTECH_OK);
    MoTechQuad left = solid(-3.0e6f, 0, 1.5e6f, 1, red);
    MoTechQuad right = solid(2.0e6f, 0, 1.5e6f, 1, red);
    CHECK_EQ(g_api->draw_quad(g_api->self, &left), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, &right), MOTECH_OK);
    big_finish(20000, 1);
    CHECK_EQ(count_red(20000, 1, 200), 0u);

    /* a camera that is just as far brings a far quad and a far mesh to the origin */
    begin(1, 10984);
    MoTechCamera there = {0, 4.0e6f, 1.0f};
    CHECK_EQ(g_api->set_camera(g_api->self, &there), MOTECH_OK);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){100, 0, 0, 255}), MOTECH_OK);
    MoTechQuad column = solid(0, 4.0e6f, 1, 984, red);
    CHECK_EQ(g_api->draw_quad(g_api->self, &column), MOTECH_OK);
    const MoTechVertex tri[3] = {{0, 4002000.0f, red}, {8, 4002000.0f, red}, {0, 4002037.0f, red}};
    MoTechMesh mesh = {tri, 3, nullptr, 0};
    CHECK_EQ(g_api->draw_mesh(g_api->self, &mesh), MOTECH_OK);
    big_finish(1, 10984);
    CHECK_EQ(g_big[(size_t)983 * 4u], 200);
    CHECK_EQ(g_big[(size_t)984 * 4u], 100);
    CHECK_EQ(g_big[(size_t)2000 * 4u], 200);
    CHECK_EQ(g_big[(size_t)2037 * 4u], 100);
}

/* A panel that is not finite is refused whole, as a quad is. */
static void test_weird_9slice(void) {
    static const uint8_t texel[4] = {9, 9, 9, 255};
    MoTechImage image = {1, 1, texel};
    static const float bad[] = {NAN, INFINITY, -INFINITY};
    begin(4, 4);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){7, 7, 7, 255}), MOTECH_OK);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        for (size_t member = 0; member < 4; member++) {
            MoTech9Slice s = {
                {0, 0, 4, 4}, {1, 1, 1, 1}, &image, {0, 0, 0, 0}, {255, 255, 255, 255}};
            float *slots[4] = {&s.dst.x, &s.dst.y, &s.dst.w, &s.dst.h};
            *slots[member] = bad[i];
            CHECK_EQ(g_api->draw_9slice(g_api->self, &s), MOTECH_ERR_INVALID);
        }
    }
    finish(4, 4);
    CHECK(is_color(px(4, 0, 0), 7, 7, 7, 255));
}

/* A panel whose far column the zoom throws out of the float range draws no part at all. */
static void test_overflowing_9slice(void) {
    uint8_t texels[3 * 3 * 4];
    memset(texels, 255, sizeof(texels));
    MoTechImage image = {3, 3, texels};
    MoTech9Slice s = {.dst = {0, 0, FLT_MAX, 419},
                      .dst_border = {.left = 37, .right = FLT_MAX / 4},
                      .image = &image,
                      .src_border = {.left = 1, .right = 1},
                      .color = {255, 255, 255, 255}};
    MoTechCamera two = {0, 0, 2.0f};
    begin(1337, 777);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){7, 7, 7, 255}), MOTECH_OK);
    CHECK_EQ(g_api->set_camera(g_api->self, &two), MOTECH_OK);
    CHECK_EQ(g_api->draw_9slice(g_api->self, &s), MOTECH_ERR_INVALID);
    big_finish(1337, 777);
    CHECK_EQ(count_red(1337, 777, 7), 1337u * 777u);
}

/* Viewports of weird sizes on a tiny target only clip, wherever their origin lies. */
static void test_weird_viewports(void) {
    MoTechColor red = {200, 0, 0, 255};
    for (unsigned i = 0; i < WEIRD_SURFACES; i++) {
        float fw = 0.0f;
        float fh = 0.0f;
        weird_surface(i, &fw, &fh);
        int32_t w = (int32_t)fw;
        int32_t h = (int32_t)fh;

        /* the far corner of the viewport is the far corner of the target */
        begin(8, 8);
        CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
        CHECK_EQ(g_api->set_viewport(g_api->self, (MoTechViewport){8 - w, 8 - h, w, h}), MOTECH_OK);
        MoTechQuad short_of_it = solid(0, 0, fw - 4.0f, fh, red);
        CHECK_EQ(g_api->draw_quad(g_api->self, &short_of_it), MOTECH_OK);
        finish(8, 8);
        for (uint32_t y = 0; y < 8; y++) {
            for (uint32_t x = 0; x < 8; x++) {
                CHECK_EQ(px(8, x, y)[0], x < 4 ? 200 : 0);
            }
        }

        /* a camera at the far corner of a viewport larger than the target */
        MoTechCamera corner = {fw - 8.0f, fh - 8.0f, 1.0f};
        MoTechQuad dot = solid(fw - 8.0f, fh - 8.0f, 4, 4, red);
        begin(8, 8);
        CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
        CHECK_EQ(g_api->set_viewport(g_api->self, (MoTechViewport){0, 0, w, h}), MOTECH_OK);
        CHECK_EQ(g_api->set_camera(g_api->self, &corner), MOTECH_OK);
        CHECK_EQ(g_api->draw_quad(g_api->self, &dot), MOTECH_OK);
        finish(8, 8);
        CHECK(is_color(px(8, 0, 0), 200, 0, 0, 255));
        CHECK(is_color(px(8, 3, 3), 200, 0, 0, 255));
        CHECK(is_color(px(8, 4, 4), 0, 0, 0, 255));
    }
}

/* The ends of the integer range never wrap a viewport onto or off the target. */
static void test_extreme_viewports(void) {
    static const MoTechColor white = {255, 255, 255, 255};
    static const MoTechVertex tri[3] = {{0, 0, white}, {16, 0, white}, {0, 16, white}};
    MoTechMesh mesh = {tri, 3, nullptr, 0};
    MoTechQuad wide = solid(0, 0, 16, 16, white);
    const MoTechViewport away[] = {{INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX},
                                   {INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX}};
    for (size_t i = 0; i < sizeof(away) / sizeof(away[0]); i++) {
        begin(4, 4);
        CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){7, 7, 7, 255}), MOTECH_OK);
        CHECK_EQ(g_api->set_viewport(g_api->self, away[i]), MOTECH_OK);
        CHECK_EQ(g_api->draw_quad(g_api->self, &wide), MOTECH_OK);
        CHECK_EQ(g_api->draw_mesh(g_api->self, &mesh), MOTECH_ERR_INVALID);
        finish(4, 4);
        CHECK(is_color(px(4, 0, 0), 7, 7, 7, 255));
        CHECK(is_color(px(4, 3, 3), 7, 7, 7, 255));
    }
    begin(4, 4);
    CHECK_EQ(g_api->set_viewport(g_api->self, (MoTechViewport){0, 0, INT32_MAX, INT32_MAX}),
             MOTECH_OK);
    CHECK_EQ(g_api->set_viewport(g_api->self, (MoTechViewport){0, 0, 4, INT32_MIN}),
             MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->draw_mesh(g_api->self, &mesh), MOTECH_OK);
    finish(4, 4);
    CHECK(is_color(px(4, 3, 3), 255, 255, 255, 255));

    /* the longest side the renderer takes, with a capacity far past the frame */
    uint32_t w = 0;
    uint32_t h = 0;
    begin(MOTECH_RENDER_MAX_DIMENSION, 1);
    CHECK_EQ(g_api->clear(g_api->self, white), MOTECH_OK);
    CHECK_EQ(g_api->end_frame(g_api->self), MOTECH_OK);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_big, SIZE_MAX, &w, &h), MOTECH_OK);
    CHECK_EQ(w, MOTECH_RENDER_MAX_DIMENSION);
    CHECK_EQ(h, 1u);
    CHECK_EQ(g_big[(size_t)MOTECH_RENDER_MAX_DIMENSION * 4 - 1], 255);
}

/* Cameras, handles and meshes that are not usable change nothing. */
static void test_hostile_state(void) {
    static const MoTechColor white = {255, 255, 255, 255};
    MoTechQuad dot = solid(0, 0, 1, 1, white);
    const MoTechCamera bad[] = {{0, 0, NAN},       {0, 0, INFINITY}, {0, 0, -INFINITY},
                                {0, 0, -1},        {0, 0, -0.0f},    {INFINITY, 0, 1},
                                {-INFINITY, 0, 1}, {0, NAN, 1},      {0, INFINITY, 1}};
    begin(4, 4);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){0, 0, 0, 255}), MOTECH_OK);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(g_api->set_camera(g_api->self, &bad[i]), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(g_api->draw_quad(g_api->self, &dot), MOTECH_OK);
    CHECK_EQ(g_api->draw_quad(g_api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->draw_9slice(g_api->self, nullptr), MOTECH_ERR_INVALID);

    /* one lost vertex or a ragged list refuses the whole mesh, the good triangle too */
    const float lost[] = {NAN, INFINITY, -INFINITY, FLT_MAX};
    for (size_t i = 0; i < sizeof(lost) / sizeof(lost[0]); i++) {
        MoTechVertex v[6] = {{0, 0, white}, {4, 0, white}, {0, 4, white},
                             {0, 0, white}, {4, 0, white}, {0, lost[i], white}};
        MoTechMesh m = {v, 6, nullptr, 0};
        CHECK_EQ(g_api->draw_mesh(g_api->self, &m), MOTECH_ERR_INVALID);
    }
    static const MoTechVertex tri[3] = {{0, 0, white}, {4, 0, white}, {0, 4, white}};
    static const uint32_t idx[4] = {0, 1, 2, 0};
    static const uint32_t far_idx[3] = {0, 1, UINT32_MAX};
    const uint32_t ragged[] = {1, 2, 4};
    for (size_t i = 0; i < sizeof(ragged) / sizeof(ragged[0]); i++) {
        MoTechMesh m = {tri, 3, idx, ragged[i]};
        CHECK_EQ(g_api->draw_mesh(g_api->self, &m), MOTECH_ERR_INVALID);
    }
    MoTechMesh beyond = {tri, 3, far_idx, 3};
    CHECK_EQ(g_api->draw_mesh(g_api->self, &beyond), MOTECH_ERR_INVALID);
    finish(4, 4);
    CHECK(is_color(px(4, 0, 0), 255, 255, 255, 255));
    CHECK(is_color(px(4, 1, 1), 0, 0, 0, 255));

    uint32_t w = 0;
    CHECK_EQ(g_api->begin_frame(nullptr, 4, 4), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->clear(nullptr, white), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_viewport(nullptr, (MoTechViewport){0, 0, 0, 0}), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_camera(nullptr, &bad[0]), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->draw_quad(nullptr, &dot), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->end_frame(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->readback_rgba(nullptr, g_buf, sizeof(g_buf), &w, &w), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->reload(nullptr), MOTECH_ERR_INVALID);
    CHECK(!motech_renderer_api_complete(nullptr));
    motech_soft_renderer_destroy(nullptr);
}

/* Images that lie about their size are refused unread, and wild source rects stay inside. */
static void test_hostile_images(void) {
    static const uint8_t tex[2 * 2 * 4] = {255, 0, 0,   255, 0,   255, 0,   255,
                                           0,   0, 255, 255, 255, 255, 255, 255};
    static const MoTechColor white = {255, 255, 255, 255};
    const MoTechImage bad[] = {{0, 2, tex},
                               {2, 0, tex},
                               {2, 2, nullptr},
                               {MOTECH_RENDER_MAX_DIMENSION + 1u, 2, tex},
                               {2, UINT32_MAX, tex}};
    begin(4, 4);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        MoTechQuad q = {{0, 0, 4, 4}, {0, 0, 0, 0}, &bad[i], white};
        MoTech9Slice s = {{0, 0, 4, 4}, {1, 1, 1, 1}, &bad[i], {1, 1, 1, 1}, white};
        CHECK_EQ(g_api->draw_quad(g_api->self, &q), MOTECH_ERR_INVALID);
        CHECK_EQ(g_api->draw_9slice(g_api->self, &s), MOTECH_ERR_INVALID);
    }
    finish(4, 4);

    MoTechImage image = {2, 2, tex};
    const MoTechRect sources[] = {{1.0e30f, 1.0e30f, 1, 1},
                                  {-1.0e30f, -1.0e30f, 1, 1},
                                  {-FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX}};
    const uint8_t expected[][3] = {{255, 255, 255}, {255, 0, 0}, {255, 0, 0}};
    for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
        MoTechQuad q = {{0, 0, 4, 4}, sources[i], &image, white};
        begin(4, 4);
        CHECK_EQ(g_api->draw_quad(g_api->self, &q), MOTECH_OK);
        finish(4, 4);
        CHECK(is_color(px(4, 0, 0), expected[i][0], expected[i][1], expected[i][2], 255));
        CHECK(is_color(px(4, 3, 3), expected[i][0], expected[i][1], expected[i][2], 255));
    }

    /* borders that are no number count as none, borders past any float shrink to fit */
    const MoTechInsets none = {NAN, NAN, NAN, NAN};
    MoTech9Slice flat = {{0, 0, 4, 4}, none, &image, none, white};
    begin(4, 4);
    CHECK_EQ(g_api->draw_9slice(g_api->self, &flat), MOTECH_OK);
    finish(4, 4);
    CHECK(is_color(px(4, 0, 0), 255, 0, 0, 255));
    CHECK(is_color(px(4, 3, 3), 255, 255, 255, 255));
    const MoTechInsets endless = {INFINITY, INFINITY, INFINITY, INFINITY};
    MoTech9Slice split = {{0, 0, 4, 4}, endless, &image, {1, 1, 1, 1}, white};
    begin(4, 4);
    CHECK_EQ(g_api->draw_9slice(g_api->self, &split), MOTECH_OK);
    finish(4, 4);
    CHECK(is_color(px(4, 0, 0), 255, 0, 0, 255));
    CHECK(is_color(px(4, 3, 0), 0, 255, 0, 255));
    CHECK(is_color(px(4, 0, 3), 0, 0, 255, 255));
    CHECK(is_color(px(4, 3, 3), 255, 255, 255, 255));
}

static void test_live_reload(void) {
    begin(4, 4);
    CHECK_EQ(g_api->clear(g_api->self, (MoTechColor){1, 2, 3, 255}), MOTECH_OK);
    finish(4, 4);
    CHECK(is_color(px(4, 0, 0), 1, 2, 3, 255));

    /* a reload inside a frame is refused and keeps the frame */
    begin(4, 4);
    CHECK_EQ(motech_renderer_reload(g_api), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->end_frame(g_api->self), MOTECH_OK);

    /* a reload drops the finished frame, and the next frame draws as usual */
    CHECK_EQ(motech_renderer_reload(g_api), MOTECH_OK);
    CHECK_EQ(g_api->readback_rgba(g_api->self, g_buf, sizeof(g_buf), nullptr, nullptr),
             MOTECH_ERR_INVALID); /* the old frame is gone */
    begin(4, 4);
    finish(4, 4);
    /* none of the old pixels come back, at the same size */
    CHECK(is_color(px(4, 0, 0), 0, 0, 0, 0));
    CHECK(is_color(px(4, 3, 3), 0, 0, 0, 0));

    /* a table without the optional hook says so, an incomplete table is a contract error */
    MoTechRendererApi plain = *g_api;
    plain.reload = nullptr;
    CHECK_EQ(motech_renderer_reload(&plain), MOTECH_ERR_UNSUPPORTED);
    plain.draw_quad = nullptr;
    CHECK_EQ(motech_renderer_reload(&plain), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_renderer_reload(nullptr), MOTECH_ERR_CONTRACT);
}

int main(void) {
    test_begin();
    MoTechSoftRenderer *r = motech_soft_renderer_create();
    CHECK(r != nullptr);
    CHECK(motech_soft_renderer_api(nullptr) == nullptr);
    g_api = motech_soft_renderer_api(r);
    test_frame_rules();
    test_live_reload();
    test_clear_and_quad();
    test_blend_and_tint();
    test_texture();
    test_9slice();
    test_mesh();
    test_camera_and_viewport();
    test_determinism();
    test_weird_frames();
    test_weird_mesh();
    test_weird_quads();
    test_far_coordinates();
    test_weird_9slice();
    test_overflowing_9slice();
    test_weird_viewports();
    test_extreme_viewports();
    test_hostile_state();
    test_hostile_images();
    test_conformance();
    motech_soft_renderer_destroy(r);
    return test_finish();
}
