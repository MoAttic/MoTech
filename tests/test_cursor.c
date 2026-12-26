#include <float.h>
#include <limits.h>
#include <stdlib.h>

#include "check.h"
#include "matrix.h"
#include "motech/cursor.h"

/* A fake pack of two files, and a fake decoder that reads the image size from the first two bytes.
 * Nothing touches the disk, and the counters prove that every buffer and image is freed once. */
constexpr unsigned char FAKE_NORMAL_W = 16;
constexpr unsigned char FAKE_NORMAL_H = 24;
constexpr unsigned char FAKE_HOVER_W = 20;
constexpr unsigned char FAKE_HOVER_H = 28;

typedef struct FakePack {
    bool has_normal;
    bool has_hover;
    unsigned char normal[8];
    unsigned char hover[8];
    int reads;
    int live_buffers;
    int read_status;
    int decode_status;
    int decoded;
    int live_images;
    bool bad_image;
    int decode_fail_at; /* the 1 based decode call that fails, 0 for none */
    uint32_t claim_w;   /* a width the image claims instead of its real one, 0 for none */
    uint32_t claim_h;
    bool empty_read; /* a read that hands out a buffer of no bytes */
    bool null_read;  /* a read that succeeds with no buffer */
} FakePack;

static int fake_exists(void *self, const char *path) {
    const FakePack *p = self;
    if (strcmp(path, MOTECH_CURSOR_PATH_NORMAL) == 0) {
        return p->has_normal ? 1 : 0;
    }
    if (strcmp(path, MOTECH_CURSOR_PATH_HOVER) == 0) {
        return p->has_hover ? 1 : 0;
    }
    return 0;
}

static int fake_read(void *self, const char *path, void **data, size_t *size) {
    FakePack *p = self;
    if (p->read_status != MOTECH_OK) {
        return p->read_status;
    }
    p->reads++;
    if (strcmp(path, MOTECH_CURSOR_PATH_NORMAL) == 0) {
        *data = p->normal;
    } else if (strcmp(path, MOTECH_CURSOR_PATH_HOVER) == 0) {
        *data = p->hover;
    } else {
        return MOTECH_ERR_NOT_FOUND;
    }
    *size = p->empty_read ? 0 : 8;
    if (p->null_read) {
        *data = nullptr;
        return MOTECH_OK;
    }
    p->live_buffers++;
    return MOTECH_OK;
}

static void fake_release(void *self, void *data) {
    FakePack *p = self;
    CHECK(data == p->normal || data == p->hover);
    p->live_buffers--;
}

static int fake_decode(void *user, const void *data, size_t size, MoTechImage *out) {
    FakePack *p = user;
    p->decoded++;
    if (p->decode_status != MOTECH_OK || p->decoded == p->decode_fail_at) {
        return p->decode_status != MOTECH_OK ? p->decode_status : MOTECH_ERR_FORMAT;
    }
    const unsigned char *bytes = data;
    CHECK(size == 8);
    uint32_t w = p->bad_image ? 0 : bytes[0];
    uint32_t h = p->bad_image ? 0 : bytes[1];
    out->width = p->claim_w != 0 ? p->claim_w : w;
    out->height = p->claim_h != 0 ? p->claim_h : h;
    out->rgba = calloc((size_t)bytes[0] * bytes[1] * 4U, 1);
    if (out->rgba == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    p->live_images++;
    return MOTECH_OK;
}

static void fake_free_image(void *user, MoTechImage *image) {
    FakePack *p = user;
    void *pixels = nullptr;
    memcpy((void *)&pixels, (const void *)&image->rgba, sizeof(pixels));
    free(pixels);
    image->rgba = nullptr;
    p->live_images--;
}

static void fake_init(FakePack *p) {
    memset(p, 0, sizeof(*p));
    p->has_normal = true;
    p->has_hover = true;
    p->normal[0] = FAKE_NORMAL_W;
    p->normal[1] = FAKE_NORMAL_H;
    p->hover[0] = FAKE_HOVER_W;
    p->hover[1] = FAKE_HOVER_H;
}

static MoTechCursorHotspot hs(float x, float y) {
    MoTechCursorHotspot h = {x, y};
    return h;
}

static MoTechCursorPlace at(float x, float y, int scale) {
    MoTechCursorPlace p = {x, y, scale};
    return p;
}

static int draw(const MoTechCursorSet *set, MoTechCursorKind kind, float x, float y, int scale,
                MoTechQuad *out) {
    MoTechCursorPlace place = at(x, y, scale);
    return motech_cursor_quad(set, kind, &place, out);
}

static MoTechPackApi fake_api(FakePack *p) {
    MoTechPackApi api = {p, fake_exists, fake_read, fake_release};
    return api;
}

static MoTechCursorDecoder fake_decoder(FakePack *p) {
    MoTechCursorDecoder d = {p, fake_decode, fake_free_image};
    return d;
}

static void test_paths(void) {
    CHECK_STR(MOTECH_CURSOR_PATH_NORMAL, "textures/ui/cursor.png");
    CHECK_STR(MOTECH_CURSOR_PATH_HOVER, "textures/ui/cursor_hover.png");
}

static void test_load(void) {
    FakePack p;
    fake_init(&p);
    MoTechPackApi api = fake_api(&p);
    MoTechCursorDecoder dec = fake_decoder(&p);
    MoTechCursorSet set;
    memset(&set, 0, sizeof(set));

    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 7, hs(0.25f, 0.5f)), MOTECH_OK);
    CHECK(set.loaded);
    CHECK_EQ(set.generation, 7U);
    CHECK_EQ(set.normal.width, (uint32_t)FAKE_NORMAL_W);
    CHECK_EQ(set.normal.height, (uint32_t)FAKE_NORMAL_H);
    CHECK_EQ(set.hover.width, (uint32_t)FAKE_HOVER_W);
    CHECK_EQ(set.hover.height, (uint32_t)FAKE_HOVER_H);
    CHECK_NEAR(set.hotspot_x, 0.25, 0.0);
    CHECK_NEAR(set.hotspot_y, 0.5, 0.0);
    CHECK_EQ(p.live_buffers, 0);
    CHECK_EQ(p.live_images, 2);
    motech_cursor_unload(&set);
    CHECK(!set.loaded);
    CHECK_EQ(p.live_images, 0);
    motech_cursor_unload(&set);
    motech_cursor_unload(nullptr);
    CHECK_EQ(p.live_images, 0);
}

static void test_load_refusals(void) {
    FakePack p;
    fake_init(&p);
    MoTechPackApi api = fake_api(&p);
    MoTechCursorDecoder dec = fake_decoder(&p);
    MoTechCursorSet set;
    memset(&set, 0, sizeof(set));

    p.has_normal = false;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_NOT_FOUND);
    p.has_normal = true;
    p.has_hover = false;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_NOT_FOUND);
    p.has_hover = true;
    CHECK_EQ(p.decoded, 0);
    CHECK_EQ(p.reads, 0);
    CHECK(!set.loaded);

    CHECK_EQ(motech_cursor_load(nullptr, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(-0.1f, 0)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 1.1f)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(NAN, 0)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cursor_load(&set, nullptr, &dec, 1, hs(0, 0)), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_cursor_load(&set, &api, nullptr, 1, hs(0, 0)), MOTECH_ERR_CONTRACT);
    MoTechPackApi no_read = api;
    no_read.read = nullptr;
    CHECK_EQ(motech_cursor_load(&set, &no_read, &dec, 1, hs(0, 0)), MOTECH_ERR_CONTRACT);
    MoTechCursorDecoder no_release = dec;
    no_release.release = nullptr;
    CHECK_EQ(motech_cursor_load(&set, &api, &no_release, 1, hs(0, 0)), MOTECH_ERR_CONTRACT);

    p.read_status = MOTECH_ERR_IO;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_IO);
    p.read_status = MOTECH_OK;
    p.decode_status = MOTECH_ERR_UNSUPPORTED;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_UNSUPPORTED);
    p.decode_status = MOTECH_OK;
    CHECK_EQ(p.live_buffers, 0);

    /* the hover decode fails after the normal image decoded: nothing leaks and nothing is set */
    p.decoded = 0;
    p.decode_fail_at = 2;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_FORMAT);
    CHECK_EQ(p.live_images, 0);
    CHECK_EQ(p.live_buffers, 0);
    p.decode_fail_at = 0;

    p.bad_image = true;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_FORMAT);
    CHECK_EQ(p.live_images, 0);
    p.bad_image = false;
    CHECK(!set.loaded);
}

static void test_reload(void) {
    FakePack p;
    fake_init(&p);
    MoTechPackApi api = fake_api(&p);
    MoTechCursorDecoder dec = fake_decoder(&p);
    MoTechCursorSet set;
    memset(&set, 0, sizeof(set));
    bool reloaded = true;

    CHECK_EQ(motech_cursor_reload_if(&set, &api, &dec, 1, &reloaded), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0.1f, 0.9f)), MOTECH_OK);
    CHECK_EQ(motech_cursor_reload_if(&set, &api, &dec, 1, &reloaded), MOTECH_OK);
    CHECK(!reloaded);
    CHECK_EQ(p.decoded, 2);

    p.normal[0] = 32;
    p.normal[1] = 48;
    CHECK_EQ(motech_cursor_reload_if(&set, &api, &dec, 2, &reloaded), MOTECH_OK);
    CHECK(reloaded);
    CHECK_EQ(set.generation, 2U);
    CHECK_EQ(set.normal.width, 32U);
    CHECK_EQ(set.normal.height, 48U);
    CHECK_NEAR(set.hotspot_x, 0.1, 1e-6);
    CHECK_NEAR(set.hotspot_y, 0.9, 1e-6);
    CHECK_EQ(p.live_images, 2);

    /* a refused reload keeps the old images and the old generation */
    p.has_hover = false;
    reloaded = true;
    CHECK_EQ(motech_cursor_reload_if(&set, &api, &dec, 3, &reloaded), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(set.generation, 2U);
    CHECK_EQ(set.normal.width, 32U);
    CHECK_EQ(p.live_images, 2);
    CHECK_EQ(motech_cursor_reload_if(&set, &api, &dec, 3, nullptr), MOTECH_ERR_INVALID);
    motech_cursor_unload(&set);
    CHECK_EQ(p.live_images, 0);
}

/* A caller may hand the set its own stored decoder. It must survive the unload of the old pair. */
static void test_reload_with_stored_decoder(void) {
    FakePack p;
    fake_init(&p);
    MoTechPackApi api = fake_api(&p);
    MoTechCursorDecoder dec = fake_decoder(&p);
    MoTechCursorSet set;
    memset(&set, 0, sizeof(set));
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_OK);
    bool reloaded = false;
    CHECK_EQ(motech_cursor_reload_if(&set, &api, &set.decoder, 2, &reloaded), MOTECH_OK);
    CHECK(reloaded);
    CHECK(set.decoder.decode == dec.decode);
    CHECK(set.decoder.release == dec.release);
    CHECK(set.decoder.user == dec.user);
    CHECK_EQ(motech_cursor_load(&set, &api, &set.decoder, 3, hs(1, 1)), MOTECH_OK);
    CHECK_EQ(p.live_images, 2);
    motech_cursor_unload(&set);
    CHECK_EQ(p.live_images, 0);
}

/* The scale is derived with integer math, floor((2h + ref) / (2 ref)), never read from a table. */
static int expected_scale(int height, int reference) {
    int v = (2 * height + reference) / (2 * reference);
    return v < 1 ? 1 : v;
}

static void test_scale(void) {
    static const int REFS[] = {1, 360, 777, 1080};
    for (size_t r = 0; r < sizeof(REFS) / sizeof(REFS[0]); r++) {
        for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
            int h = MATRIX_SIZES[i].height;
            CHECK_EQ(motech_cursor_scale((float)h, (float)REFS[r]), expected_scale(h, REFS[r]));
            CHECK(motech_cursor_scale((float)h, (float)REFS[r]) >= 1);
        }
    }
    for (unsigned s = 0; s < 60; s++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(s, &w, &h);
        CHECK_EQ(motech_cursor_scale(h, 1080.0f), expected_scale((int)h, 1080));
    }
    /* halves round up and a step below a half rounds down, with an exact reference of 64 */
    for (int k = 1; k <= 40; k++) {
        CHECK_EQ(motech_cursor_scale((float)(64 * k + 32), 64.0f), k + 1);
        CHECK_EQ(motech_cursor_scale((float)(64 * k + 31), 64.0f), k);
    }
    CHECK_EQ(motech_cursor_scale(10.0f, 1080.0f), 1);
    CHECK_EQ(motech_cursor_scale(0.0f, 1080.0f), 0);
    CHECK_EQ(motech_cursor_scale(-5.0f, 1080.0f), 0);
    CHECK_EQ(motech_cursor_scale(1080.0f, 0.0f), 0);
    CHECK_EQ(motech_cursor_scale(1080.0f, NAN), 0);
    CHECK_EQ(motech_cursor_scale(INFINITY, 1080.0f), 0);
    CHECK_EQ(motech_cursor_scale(1e9f, 1.0f), 0);
}

static void test_decide(void) {
    for (unsigned bits = 0; bits < 16; bits++) {
        bool present = (bits & 1U) != 0;
        bool hovering = (bits & 2U) != 0;
        bool custom = (bits & 4U) != 0;
        bool captured = (bits & 8U) != 0;
        MoTechCursorKind want = MOTECH_CURSOR_HIDDEN;
        if (present && custom && !captured) {
            want = hovering ? MOTECH_CURSOR_HOVER : MOTECH_CURSOR_NORMAL;
        }
        CHECK_EQ(motech_cursor_decide(present, hovering, custom, captured), want);
    }
    CHECK_EQ(MOTECH_CURSOR_HIDDEN, 0);
}

static void test_quad(void) {
    FakePack p;
    fake_init(&p);
    MoTechPackApi api = fake_api(&p);
    MoTechCursorDecoder dec = fake_decoder(&p);
    MoTechCursorSet set;
    memset(&set, 0, sizeof(set));
    MoTechQuad quad;
    memset(&quad, 0, sizeof(quad));

    CHECK_EQ(draw(&set, MOTECH_CURSOR_NORMAL, 0, 0, 1, &quad), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0.25f, 0.5f)), MOTECH_OK);
    CHECK_EQ(draw(&set, MOTECH_CURSOR_HIDDEN, 0, 0, 1, &quad), MOTECH_ERR_INVALID);
    CHECK_EQ(draw(&set, MOTECH_CURSOR_NORMAL, 0, 0, 0, &quad), MOTECH_ERR_INVALID);
    CHECK_EQ(draw(&set, MOTECH_CURSOR_NORMAL, NAN, 0, 1, &quad), MOTECH_ERR_INVALID);
    CHECK_EQ(draw(&set, MOTECH_CURSOR_NORMAL, 0, INFINITY, 1, &quad), MOTECH_ERR_INVALID);
    CHECK_EQ(draw(nullptr, MOTECH_CURSOR_NORMAL, 0, 0, 1, &quad), MOTECH_ERR_INVALID);
    CHECK_EQ(draw(&set, MOTECH_CURSOR_NORMAL, 0, 0, 1, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cursor_quad(&set, MOTECH_CURSOR_NORMAL, nullptr, &quad), MOTECH_ERR_INVALID);
    CHECK(quad.image == nullptr);

    /* every matrix size: the pointer sits at a mixed fraction of the surface and the scale follows
     * the height, then the quad is derived from the hotspot by formula */
    for (size_t i = 0; i < MATRIX_SIZE_COUNT; i++) {
        double w = (double)MATRIX_SIZES[i].width;
        double h = (double)MATRIX_SIZES[i].height;
        double px = w * weird_fraction((unsigned)i);
        double py = h * weird_fraction((unsigned)i + 100U);
        int scale = motech_cursor_scale((float)h, 1080.0f);
        CHECK(scale >= 1);
        for (int hover = 0; hover < 2; hover++) {
            const MoTechImage *img = hover != 0 ? &set.hover : &set.normal;
            MoTechCursorKind kind = hover != 0 ? MOTECH_CURSOR_HOVER : MOTECH_CURSOR_NORMAL;
            CHECK_EQ(draw(&set, kind, (float)px, (float)py, scale, &quad), MOTECH_OK);
            double qw = (double)img->width * scale;
            double qh = (double)img->height * scale;
            double tol = 1e-5 * (fabs(px) + fabs(py) + qw + qh + 1.0);
            CHECK(quad.image == img);
            CHECK_NEAR(quad.dst.w, qw, tol);
            CHECK_NEAR(quad.dst.h, qh, tol);
            CHECK_NEAR(quad.dst.x, px - 0.25 * qw, tol);
            CHECK_NEAR(quad.dst.y, py - 0.5 * qh, tol);
            CHECK_EQ(quad.src.w, 0.0f);
            CHECK_EQ(quad.src.h, 0.0f);
            CHECK(quad.color.r == 255 && quad.color.g == 255 && quad.color.b == 255 &&
                  quad.color.a == 255);
            /* the hotspot lands on the pointer */
            CHECK_NEAR((double)quad.dst.x + 0.25 * (double)quad.dst.w, px, tol);
            CHECK_NEAR((double)quad.dst.y + 0.5 * (double)quad.dst.h, py, tol);
        }
    }
    motech_cursor_unload(&set);
    CHECK_EQ(p.live_images, 0);
}

static void test_limits(void) {
    CHECK_EQ(motech_cursor_scale((float)MOTECH_CURSOR_MAX_SCALE, 1.0f), MOTECH_CURSOR_MAX_SCALE);
    CHECK_EQ(motech_cursor_scale((float)MOTECH_CURSOR_MAX_SCALE + 1.0f, 1.0f), 0);
    CHECK_EQ(motech_cursor_scale(FLT_MAX, FLT_MIN), 0);
    CHECK_EQ(motech_cursor_scale(FLT_MIN, FLT_MAX), 1);

    FakePack p;
    fake_init(&p);
    MoTechPackApi api = fake_api(&p);
    MoTechCursorDecoder dec = fake_decoder(&p);
    MoTechCursorSet set;
    memset(&set, 0, sizeof(set));
    /* one past the largest dimension is refused on either axis and frees the image */
    p.claim_w = MOTECH_RENDER_MAX_DIMENSION + 1U;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_FORMAT);
    p.claim_w = 0;
    p.claim_h = UINT32_MAX;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_FORMAT);
    CHECK_EQ(p.live_images, 0);
    /* the largest image at the largest scale stays finite */
    p.claim_w = MOTECH_RENDER_MAX_DIMENSION;
    p.claim_h = MOTECH_RENDER_MAX_DIMENSION;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, UINT64_MAX, hs(1, 1)), MOTECH_OK);
    MoTechQuad quad;
    memset(&quad, 0, sizeof(quad));
    CHECK_EQ(draw(&set, MOTECH_CURSOR_HOVER, 0, 0, MOTECH_CURSOR_MAX_SCALE, &quad), MOTECH_OK);
    double side = (double)MOTECH_RENDER_MAX_DIMENSION * MOTECH_CURSOR_MAX_SCALE;
    CHECK_EQ((double)quad.dst.w, side);
    CHECK_EQ((double)quad.dst.x, -side);
    CHECK_EQ(draw(&set, MOTECH_CURSOR_HOVER, 0, 0, MOTECH_CURSOR_MAX_SCALE + 1, &quad),
             MOTECH_ERR_INVALID);
    CHECK_EQ(draw(&set, MOTECH_CURSOR_HOVER, 0, 0, INT_MIN, &quad), MOTECH_ERR_INVALID);
    /* a pointer at either end of the float range still gives a finite quad */
    CHECK_EQ(draw(&set, MOTECH_CURSOR_HOVER, -FLT_MAX, FLT_MAX, MOTECH_CURSOR_MAX_SCALE, &quad),
             MOTECH_OK);
    CHECK(isfinite(quad.dst.x) && isfinite(quad.dst.y));
    CHECK_EQ(motech_cursor_scale(NAN, 1080.0f), 0);
    CHECK_EQ(motech_cursor_scale(1080.0f, -INFINITY), 0);
    motech_cursor_unload(&set);
    CHECK_EQ(p.live_images, 0);
}

/* One second of frames at a rate: an unchanged pack is never read again and the hotspot tracks. */
static void test_rates(void) {
    static const int RATES[] = {(int)WEIRD_HZ_LOW, (int)WEIRD_HZ_HIGH};
    FakePack p;
    fake_init(&p);
    MoTechPackApi api = fake_api(&p);
    MoTechCursorDecoder dec = fake_decoder(&p);
    MoTechCursorSet set;
    memset(&set, 0, sizeof(set));
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0.5f, 0.25f)), MOTECH_OK);
    for (unsigned s = 0; s < WEIRD_SURFACES; s++) {
        float w = 0.0f;
        float h = 0.0f;
        weird_surface(s, &w, &h);
        int scale = motech_cursor_scale(h, 1080.0f);
        for (size_t r = 0; r < sizeof RATES / sizeof RATES[0]; r++) {
            for (int i = 0; i <= RATES[r]; i++) {
                bool reloaded = true;
                CHECK_EQ(motech_cursor_reload_if(&set, &api, &dec, 1, &reloaded), MOTECH_OK);
                CHECK(!reloaded);
                float t = (float)i / (float)RATES[r];
                MoTechQuad quad;
                CHECK_EQ(draw(&set, MOTECH_CURSOR_NORMAL, w * t, h * t, scale, &quad), MOTECH_OK);
                CHECK_REL(wd(quad.dst.x) + 0.5 * wd(quad.dst.w), w * t, 1e-5);
                CHECK_REL(wd(quad.dst.y) + 0.25 * wd(quad.dst.h), h * t, 1e-5);
            }
        }
    }
    CHECK_EQ(p.reads, 2);
    CHECK_EQ(p.decoded, 2);
    motech_cursor_unload(&set);
    CHECK_EQ(p.live_images, 0);
}

/* A read without bytes is a bad file, and a positive status never passes for success. */
static void test_hostile_reads(void) {
    FakePack p;
    fake_init(&p);
    MoTechPackApi api = fake_api(&p);
    MoTechCursorDecoder dec = fake_decoder(&p);
    MoTechCursorSet set;
    memset(&set, 0, sizeof(set));
    p.empty_read = true;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_FORMAT);
    p.empty_read = false;
    p.null_read = true;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_FORMAT);
    p.null_read = false;
    CHECK_EQ(p.decoded, 0);
    p.read_status = 1;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_IO);
    p.read_status = MOTECH_OK;
    p.decode_status = 1;
    CHECK_EQ(motech_cursor_load(&set, &api, &dec, 1, hs(0, 0)), MOTECH_ERR_FORMAT);
    CHECK(!set.loaded);
    CHECK_EQ(p.live_buffers, 0);
    CHECK_EQ(p.live_images, 0);
}

int main(void) {
    test_begin();
    test_hostile_reads();
    test_limits();
    test_rates();
    test_paths();
    test_load();
    test_load_refusals();
    test_reload();
    test_reload_with_stored_decoder();
    test_scale();
    test_decide();
    test_quad();
    return test_finish();
}
