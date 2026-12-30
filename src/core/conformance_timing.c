/* motech:cartridge-boundary
 * This file owns the reference render cadences, reference surface ratios and reference frames of
 * the conformance suite, so they are declared here once and nowhere else. */
#include "motech/conformance.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "conformance_toy.h"
#include "motech/interp.h"
#include "motech/render.h"
#include "motech/scene.h"
#include "motech/viewport.h"

/**
 * @module Checks what reaches the screen: the fixed loop at derived render cadences, the viewport
 * math at generated sizes, Renderer frames and Scene lighting. The engine alpha MUST stay from 0
 * to 1.
 */

#define EXPECT(r, cond) motech_toy_expect((r), (cond), #cond, __LINE__)

/*
 * Render cadences are derived from the engine's own fixed rate, never listed: cadence k is the
 * fixed rate times CADENCE_SPREAD to the power k. The spread is irrational so the cadences never
 * line up with the step, whatever the fixed rate is.
 */
constexpr double CADENCE_SPREAD = 1.6180339887498949;
constexpr int CADENCE_POWER_MAX = 2;
/* A cadence that would need more ticks per frame than this is left to the spiral guard. */
constexpr double MAX_TICKS_PER_FRAME = 4.0;
constexpr double SECONDS_PER_CADENCE = 1.0;

constexpr double CLOCK_EPS_SECONDS = 1e-9;
/* The fixed step times the fixed rate is this close to one. */
constexpr double STEP_RATE_EPS = 1e-9;
constexpr double INTERP_EPS = 1e-6;

/** The running state of one render cadence: counters and whether every frame so far held. */
typedef struct CadenceRun {
    double fixed_hz;
    double cadence;
    uint64_t summed;
    uint64_t shown;
    double clock;
    bool alpha_ok;
    bool interp_ok;
    bool cadence_ok;
    bool window_ok;
} CadenceRun;

/** The fixed step of the engine as it was before any cadence ran. */
typedef struct FixedStep {
    double dt;
    double hz;
    MoTechTickRate rate;
} FixedStep;

/** Checks the picture window of one frame against the clock readings and the engine alpha. */
static bool frame_window_ok(CadenceRun *run, double frame_dt, double alpha) {
    double fixed_dt = 1.0 / run->fixed_hz;
    MoTechInterpPictureWindow window = {0.0, 0.0};
    int status = motech_interp_picture_window(run->clock, run->clock + frame_dt, alpha * fixed_dt,
                                              fixed_dt, &window);
    run->clock += frame_dt;
    return status == MOTECH_OK && fabs(window.dt - frame_dt) < CLOCK_EPS_SECONDS &&
           fabs(window.alpha - alpha) < CLOCK_EPS_SECONDS;
}

/** Advances the engine one frame of the cadence and folds the checks. False on an engine error. */
static bool run_frame(CadenceRun *run, MoTechEngine *engine) {
    double frame_dt = 1.0 / run->cadence;
    int ticks = motech_engine_advance(engine, frame_dt);
    if (ticks < 0) {
        run->summed = UINT64_MAX;
        return false;
    }
    run->summed += (uint64_t)ticks;
    double alpha = motech_engine_alpha(engine);
    uint64_t due = 0;
    run->cadence_ok =
        run->cadence_ok && motech_interp_cadence_due(run->fixed_hz, run->cadence, run->summed,
                                                     run->shown, &due) == MOTECH_OK;
    run->shown += due;
    run->window_ok = frame_window_ok(run, frame_dt, alpha) && run->window_ok;
    float blended = -1.0f;
    run->alpha_ok = run->alpha_ok && motech_interp_alpha_valid(alpha) && alpha < 1.0;
    run->interp_ok = run->interp_ok &&
                     motech_interp_scalar(0.0f, 1.0f, alpha, &blended) == MOTECH_OK &&
                     fabs((double)blended - alpha) < INTERP_EPS;
    return true;
}

/** Runs the engine for one second at one cadence and checks what came out. */
static void check_cadence(MoTechConformance *r, MoTechEngine *engine, const FixedStep *step,
                          double cadence) {
    double frame_dt = 1.0 / cadence;
    double whole_frames = ceil(cadence * SECONDS_PER_CADENCE);
    uint64_t frames = (uint64_t)whole_frames;
    uint64_t before = motech_engine_tick_count(engine);
    double carried = motech_engine_alpha(engine) * step->dt;
    CadenceRun run = {step->hz, cadence, 0, 0, 0.0, true, true, true, true};
    for (uint64_t f = 0; f < frames; f++) {
        if (!run_frame(&run, engine)) {
            break;
        }
    }
    double expected = floor((carried + (double)frames * frame_dt) / step->dt);
    uint64_t delta = motech_engine_tick_count(engine) - before;
    EXPECT(r, run.summed == delta);
    EXPECT(r, fabs((double)delta - expected) <= 1.0);
    EXPECT(r, run.alpha_ok);
    EXPECT(r, run.interp_ok);
    EXPECT(r, run.cadence_ok && run.window_ok);
    /* the authored frames shown match the frames rendered, within the carried partial tick */
    EXPECT(r, fabs((double)run.shown - (double)frames) <= cadence / step->hz + 2.0);
    EXPECT(r, motech_engine_fixed_dt(engine) == step->dt);
    EXPECT(r, motech_tick_rate_equal(motech_engine_tick_rate(engine), step->rate));
}

int motech_conformance_timing(MoTechConformance *r, MoTechEngine *engine) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    EXPECT(r, engine != nullptr);
    if (!engine) {
        return MOTECH_ERR_CONTRACT;
    }
    double fixed_dt = motech_engine_fixed_dt(engine);
    MoTechTickRate rate = motech_engine_tick_rate(engine);
    EXPECT(r, motech_tick_rate_valid(rate));
    if (!motech_tick_rate_valid(rate)) {
        return MOTECH_ERR_CONTRACT;
    }
    const FixedStep step = {fixed_dt, motech_tick_rate_hz(rate), rate};
    EXPECT(r, step.dt > 0.0 && fabs(step.dt * step.hz - 1.0) < STEP_RATE_EPS);

    for (int power = -CADENCE_POWER_MAX; power <= CADENCE_POWER_MAX; power++) {
        double cadence = step.hz * pow(CADENCE_SPREAD, (double)power);
        if (step.hz > cadence * MAX_TICKS_PER_FRAME) {
            continue;
        }
        check_cadence(r, engine, &step, cadence);
    }
    return motech_toy_verdict(r);
}

/*
 * Reference surfaces are generated, never listed. Surface 0 is the largest supported surface and
 * surface 1 is its portrait turn. Every other side is mixed from the surface number, so the
 * sizes are arbitrary and none of them is a friendly ratio.
 */
constexpr unsigned SURFACE_COUNT = 14;
constexpr uint64_t SURFACE_MAX_ACROSS = 20000;
constexpr uint64_t SURFACE_MAX_DOWN = 10984;
constexpr float DESIGN_ACROSS = 16.0f;
constexpr float DESIGN_DOWN = 9.0f;
/* Float precision grows with the size, so a result is judged relative to its own magnitude. */
constexpr float REL_EPS = 2e-5f;
/* The safe zone asked of every surface, in percent and as the fraction it must give. */
constexpr float SAFE_PERCENT = 5.0f;
constexpr float SAFE_FRACTION = 0.05f;
/* A value that a refused call must leave alone. */
constexpr float UNTOUCHED = 7.0f;

/* The splitmix64 steps: an increment, two odd multipliers and three shifts. */
constexpr uint64_t MIX_INCREMENT = 0x9e3779b97f4a7c15ULL;
constexpr uint64_t MIX_MULTIPLY_A = 0xbf58476d1ce4e5b9ULL;
constexpr uint64_t MIX_MULTIPLY_B = 0x94d049bb133111ebULL;
constexpr unsigned MIX_SHIFT_A = 30;
constexpr unsigned MIX_SHIFT_B = 27;
constexpr unsigned MIX_SHIFT_C = 31;
constexpr unsigned HIGH_HALF = 32;
constexpr unsigned FIRST_MIXED_SURFACE = 2;

/** Scrambles a number into 64 well spread bits, the same way every time. */
static uint64_t mix64(uint64_t x) {
    x += MIX_INCREMENT;
    x = (x ^ (x >> MIX_SHIFT_A)) * MIX_MULTIPLY_A;
    x = (x ^ (x >> MIX_SHIFT_B)) * MIX_MULTIPLY_B;
    return x ^ (x >> MIX_SHIFT_C);
}

/** Generates reference surface number index: the largest surface, its turn, then mixed sizes. */
static void surface_size(unsigned index, float *w, float *h) {
    if (index < FIRST_MIXED_SURFACE) {
        *w = (float)(index == 0 ? SURFACE_MAX_ACROSS : SURFACE_MAX_DOWN);
        *h = (float)(index == 0 ? SURFACE_MAX_DOWN : SURFACE_MAX_ACROSS);
        return;
    }
    uint64_t m = mix64(index);
    *w = (float)(1 + m % SURFACE_MAX_ACROSS);
    *h = (float)(1 + (m >> HIGH_HALF) % SURFACE_MAX_DOWN);
}

/** Tells whether two sizes are equal relative to the magnitude of the second. */
static bool near_eq(float a, float b) {
    return fabsf(a - b) <= REL_EPS * fmaxf(1.0f, fabsf(b));
}

/** Tells whether a viewport rectangle equals the given one, relative to its size. */
static bool rect_eq(MoTechViewportRect a, float x, float y, float w, float h) {
    float tol = REL_EPS * fmaxf(1.0f, fmaxf(w, h));
    bool placed = fabsf(a.x - x) <= tol && fabsf(a.y - y) <= tol;
    return placed && fabsf(a.w - w) <= tol && fabsf(a.h - h) <= tol;
}

/** Checks aspect derivation, orientation and unit of one surface. Returns its aspect. */
static float surface_shape(MoTechConformance *r, float w, float h) {
    float want = (float)((double)w / (double)h);
    float aspect = 0.0f;
    EXPECT(r, motech_viewport_aspect(w, h, &aspect) == MOTECH_OK);
    EXPECT(r, near_eq(aspect, want));
    float derived = 0.0f;
    EXPECT(r, motech_viewport_width_for(h, aspect, &derived) == MOTECH_OK);
    EXPECT(r, near_eq(derived, w));
    EXPECT(r, motech_viewport_height_for(w, aspect, &derived) == MOTECH_OK);
    EXPECT(r, near_eq(derived, h));
    MoTechViewportOrientation orient = MOTECH_VIEWPORT_SQUARE;
    EXPECT(r, motech_viewport_orientation(w, h, &orient) == MOTECH_OK);
    MoTechViewportOrientation shape = MOTECH_VIEWPORT_SQUARE;
    if (w > h) {
        shape = MOTECH_VIEWPORT_LANDSCAPE;
    } else if (w < h) {
        shape = MOTECH_VIEWPORT_PORTRAIT;
    }
    EXPECT(r, orient == shape);
    float unit = 0.0f;
    EXPECT(r, motech_viewport_unit(w, h, &unit) == MOTECH_OK);
    EXPECT(r, near_eq(unit, w < h ? w : h));
    return aspect;
}

/** Checks that the design aspect fits inside a surface, centered, and the own aspect fills it. */
static void surface_fit(MoTechConformance *r, float w, float h, float aspect) {
    float design = DESIGN_ACROSS / DESIGN_DOWN;
    MoTechViewportRect fit = {0, 0, 0, 0};
    EXPECT(r, motech_viewport_fit(w, h, design, &fit) == MOTECH_OK);
    bool fit_on_screen = fit.w > 0.0f && fit.h > 0.0f && fit.x >= 0.0f;
    fit_on_screen = fit_on_screen && fit.y >= 0.0f;
    EXPECT(r, fit_on_screen);
    EXPECT(r, fit.x + fit.w <= w * (1.0f + REL_EPS) && fit.y + fit.h <= h * (1.0f + REL_EPS));
    EXPECT(r, near_eq(fit.x * 2.0f + fit.w, w) && near_eq(fit.y * 2.0f + fit.h, h));
    EXPECT(r, fabsf(fit.w / fit.h - design) <= REL_EPS * design);
    EXPECT(r, motech_viewport_fit(w, h, aspect, &fit) == MOTECH_OK);
    EXPECT(r, rect_eq(fit, 0, 0, w, h));
}

/** Checks that normalized layout resolves to the whole surface and round trips. */
static void surface_layout(MoTechConformance *r, float w, float h) {
    MoTechViewportRect px = {0, 0, 0, 0};
    EXPECT(r, motech_viewport_resolve(w, h, (MoTechNormRect){0, 0, 1, 1}, &px) == MOTECH_OK);
    EXPECT(r, rect_eq(px, 0, 0, w, h));
    const MoTechNormRect part = {0.1f, 0.2f, 0.5f, 0.25f};
    MoTechNormRect back = {0, 0, 0, 0};
    EXPECT(r, motech_viewport_resolve(w, h, part, &px) == MOTECH_OK);
    EXPECT(r, motech_viewport_normalize(w, h, px, &back) == MOTECH_OK);
    bool round_trip = near_eq(back.x, part.x) && near_eq(back.y, part.y) && near_eq(back.w, part.w);
    round_trip = round_trip && near_eq(back.h, part.h);
    EXPECT(r, round_trip);
}

/** Checks that the safe zone of a surface is symmetric and inside it. */
static void surface_safe_zone(MoTechConformance *r, float w, float h) {
    MoTechNormInsets ins = {0, 0, 0, 0};
    MoTechViewportRect safe = {0, 0, 0, 0};
    EXPECT(r, motech_viewport_safe_insets(SAFE_PERCENT, &ins) == MOTECH_OK);
    EXPECT(r, motech_viewport_inset(w, h, ins, &safe) == MOTECH_OK);
    EXPECT(r, near_eq(safe.x, w * SAFE_FRACTION) && near_eq(safe.y, h * SAFE_FRACTION));
    EXPECT(r, near_eq(safe.x * 2.0f + safe.w, w) && near_eq(safe.y * 2.0f + safe.h, h));
}

int motech_conformance_viewport(MoTechConformance *r) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    for (unsigned i = 0; i < SURFACE_COUNT; i++) {
        float w = 0.0f;
        float h = 0.0f;
        surface_size(i, &w, &h);
        float aspect = surface_shape(r, w, h);
        surface_fit(r, w, h, aspect);
        surface_layout(r, w, h);
        surface_safe_zone(r, w, h);
    }

    /* bad input is refused and never fixed silently */
    float scratch = UNTOUCHED;
    EXPECT(r, motech_viewport_aspect(0.0f, 1.0f, &scratch) == MOTECH_ERR_INVALID);
    EXPECT(r, motech_viewport_aspect((float)NAN, 1.0f, &scratch) == MOTECH_ERR_INVALID);
    EXPECT(r, scratch == UNTOUCHED);
    MoTechNormInsets ins = {0, 0, 0, 0};
    EXPECT(r, motech_viewport_safe_insets(MOTECH_VIEWPORT_MAX_SAFE_PERCENT + 1.0f, &ins) ==
                  MOTECH_ERR_INVALID);
    EXPECT(r, motech_viewport_safe_insets(-1.0f, &ins) == MOTECH_ERR_INVALID);
    return motech_toy_verdict(r);
}

/* Renderer. */

/* Float tolerances of values that are exact up to rounding. */
static constexpr float TIGHT_EPS = 1e-6f;
static constexpr float LOOSE_EPS = 1e-5f;

/** Tells whether two floats differ by at most eps. */
static bool within(float a, float b, float eps) {
    return fabsf(a - b) <= eps;
}

/** The side of the probed frames, of a small frame and of the 9 slice texture, in pixels. */
enum { RENDER_SIZE = 32, SMALL_FRAME = 8, TEX_SIDE = 3, TEX_CENTER = 4, RGBA_BYTES = 4 };
static constexpr size_t RENDER_BYTES = (size_t)RENDER_SIZE * RENDER_SIZE * RGBA_BYTES;

static const MoTechColor CLEAR_COLOR = {10, 20, 30, 255};

/** One pixel of the conformance frame with the color it must have. */
typedef struct PixelProbe {
    uint8_t x;
    uint8_t y;
    MoTechColor color;
    uint8_t tol;
    int line;
    const char *what;
} PixelProbe;

static const PixelProbe RENDER_PROBES[] = {
    {0, 0, {10, 20, 30, 255}, 2, __LINE__, "clear"},
    {3, 3, {255, 0, 0, 255}, 2, __LINE__, "quad"},
    {8, 3, {10, 20, 30, 255}, 2, __LINE__, "outside the quad"},
    {30, 14, {0, 0, 255, 255}, 2, __LINE__, "viewport quad"},
    {10, 5, {10, 20, 30, 255}, 2, __LINE__, "clipped to viewport"},
    {20, 4, {255, 0, 255, 255}, 2, __LINE__, "either winding"},
    {29, 11, {0, 0, 255, 255}, 2, __LINE__, "outside the triangle"},
    {4, 20, {0, 255, 0, 255}, 2, __LINE__, "camera zoom"},
    {7, 20, {10, 20, 30, 255}, 2, __LINE__, "zoomed size"},
    {9, 17, {255, 255, 0, 255}, 2, __LINE__, "9 slice corner"},
    {16, 17, {0, 255, 255, 255}, 2, __LINE__, "9 slice edge"},
    {16, 24, {255, 0, 255, 255}, 2, __LINE__, "9 slice center"},
    {22, 30, {255, 255, 0, 255}, 2, __LINE__, "9 slice corner"},
    {4, 11, {255, 255, 0, 255}, 2, __LINE__, "flat triangle"},
    {13, 13, {10, 20, 30, 255}, 2, __LINE__, "outside the flat triangle"},
    {27, 21, {132, 137, 142, 255}, 4, __LINE__, "alpha blend"}};

/** Tells whether a frame pixel is within tol of a color in every channel. */
static bool pixel_is(const uint8_t *buf, uint32_t x, uint32_t y, MoTechColor c, int tol) {
    const uint8_t *p = buf + ((size_t)y * RENDER_SIZE + x) * RGBA_BYTES;
    bool colour = abs(p[0] - c.r) <= tol && abs(p[1] - c.g) <= tol && abs(p[2] - c.b) <= tol;
    return colour && abs(p[RGBA_BYTES - 1] - c.a) <= tol;
}

/** Turns a call status into a failure count of 0 or 1. */
static int failed(int status) {
    return status != MOTECH_OK ? 1 : 0;
}

/** Fills the 9 slice texture with one color for corners, edges and the center. */
static void render_texture(uint8_t *tex) {
    static const MoTechColor corner = {255, 255, 0, 255};
    static const MoTechColor edge = {0, 255, 255, 255};
    static const MoTechColor center = {255, 0, 255, 255};
    for (size_t i = 0; i < (size_t)TEX_SIDE * TEX_SIDE; i++) {
        bool is_corner = (i % TEX_SIDE != 1) && (i / TEX_SIDE != 1);
        MoTechColor c = is_corner ? corner : edge;
        if (i == TEX_CENTER) {
            c = center;
        }
        const uint8_t texel[RGBA_BYTES] = {c.r, c.g, c.b, c.a};
        memcpy(tex + i * RGBA_BYTES, texel, sizeof(texel));
    }
}

/** Draws the quads and the mesh that probe clear, viewport clipping and winding. */
static int render_viewport_shapes(const MoTechRendererApi *api) {
    static const MoTechQuad red = {{2, 2, 4, 4}, {0, 0, 0, 0}, nullptr, {255, 0, 0, 255}};
    static const MoTechQuad blue = {{0, 0, 100, 100}, {0, 0, 0, 0}, nullptr, {0, 0, 255, 255}};
    static const MoTechViewport quarter = {16, 0, 16, 16};
    /* world units count from the viewport corner, so this lands on 18..30 by 2..12 */
    static const MoTechVertex tri[3] = {
        {2, 2, {255, 0, 255, 255}}, {14, 2, {255, 0, 255, 255}}, {2, 12, {255, 0, 255, 255}}};
    static const uint32_t order[3] = {0, 2, 1};
    static const MoTechMesh flipped = {tri, 3, order, 3};
    int bad = 0;
    bad += failed(api->clear(api->self, CLEAR_COLOR));
    bad += failed(api->draw_quad(api->self, &red));
    bad += failed(api->set_viewport(api->self, quarter));
    bad += failed(api->draw_quad(api->self, &blue));
    bad += failed(api->draw_mesh(api->self, &flipped));
    bad += failed(api->set_viewport(api->self, (MoTechViewport){0, 0, 0, 0}));
    return bad;
}

/** Draws the camera zoom, 9 slice, flat triangle and blending shapes. */
static int render_overlays(const MoTechRendererApi *api, const MoTechImage *image) {
    static const MoTechCamera zoom = {0, 0, 2};
    static const MoTechCamera plain = {0, 0, 1};
    static const MoTechQuad green = {{1, 9, 2, 2}, {0, 0, 0, 0}, nullptr, {0, 255, 0, 255}};
    const MoTech9Slice panel = {
        {8, 16, 16, 16}, {4, 4, 4, 4}, image, {1, 1, 1, 1}, {255, 255, 255, 255}};
    static const MoTechVertex flat[3] = {
        {2, 10, {255, 255, 0, 255}}, {14, 10, {0, 0, 0, 255}}, {2, 14, {0, 0, 0, 255}}};
    static const MoTechMesh yellow = {flat, 3, nullptr, 0};
    static const MoTechQuad glass = {{26, 20, 4, 4}, {0, 0, 0, 0}, nullptr, {255, 255, 255, 128}};
    int bad = 0;
    bad += failed(api->set_camera(api->self, &zoom));
    bad += failed(api->draw_quad(api->self, &green));
    bad += failed(api->set_camera(api->self, &plain));
    bad += failed(api->draw_9slice(api->self, &panel));
    bad += failed(api->draw_mesh(api->self, &yellow));
    bad += failed(api->draw_quad(api->self, &glass));
    return bad;
}

/** Draws the conformance scene. Returns the number of failed calls, 0 when every call passed. */
static int render_scene(const MoTechRendererApi *api, uint8_t *out) {
    uint8_t tex[TEX_SIDE * TEX_SIDE * RGBA_BYTES];
    render_texture(tex);
    MoTechImage image = {TEX_SIDE, TEX_SIDE, tex};
    int bad = 0;
    bad += failed(api->begin_frame(api->self, RENDER_SIZE, RENDER_SIZE));
    bad += render_viewport_shapes(api);
    bad += render_overlays(api, &image);
    bad += failed(api->end_frame(api->self));
    uint32_t w = 0, h = 0;
    bad += failed(api->readback_rgba(api->self, out, RENDER_BYTES, &w, &h));
    return bad + (w != RENDER_SIZE || h != RENDER_SIZE ? 1 : 0);
}

/** Checks frame rules: state and draw calls need a frame, readback needs a finished one. */
static void render_frame_rules(MoTechConformance *r, const MoTechRendererApi *api) {
    static const MoTechQuad dot = {{0, 0, 1, 1}, {0, 0, 0, 0}, nullptr, {1, 2, 3, 255}};
    static const MoTechColor black = {0, 0, 0, 255};
    EXPECT(r, api->draw_quad(api->self, &dot) != MOTECH_OK);
    EXPECT(r, api->clear(api->self, black) != MOTECH_OK);
    EXPECT(r, api->end_frame(api->self) != MOTECH_OK);
    EXPECT(r, api->begin_frame(api->self, 0, SMALL_FRAME) != MOTECH_OK);
}

/** Checks the pixels of the conformance scene and that the same calls give the same frame. */
static void render_pixels(MoTechConformance *r, const MoTechRendererApi *api) {
    uint8_t first[RENDER_BYTES] = {0};
    uint8_t second[RENDER_BYTES] = {0};
    EXPECT(r, render_scene(api, first) == 0);
    for (size_t i = 0; i < sizeof(RENDER_PROBES) / sizeof(RENDER_PROBES[0]); i++) {
        const PixelProbe *p = &RENDER_PROBES[i];
        motech_toy_expect(r, pixel_is(first, p->x, p->y, p->color, p->tol), p->what, p->line);
    }
    EXPECT(r, render_scene(api, second) == 0);
    EXPECT(r,
           motech_render_hash(first, sizeof(first)) == motech_render_hash(second, sizeof(second)));
}

/** Checks that readback reports the size first, and refuses a small buffer. */
static void render_readback(MoTechConformance *r, const MoTechRendererApi *api) {
    uint32_t w = 0, h = 0;
    uint8_t tiny[RGBA_BYTES];
    EXPECT(r, api->readback_rgba(api->self, nullptr, 0, &w, &h) == MOTECH_ERR_FULL);
    EXPECT(r, w == RENDER_SIZE && h == RENDER_SIZE);
    EXPECT(r, api->readback_rgba(api->self, tiny, sizeof(tiny), &w, &h) == MOTECH_ERR_FULL);
}

/** Checks that bad input is refused inside a frame and that the frame still finishes. */
static void render_refusals(MoTechConformance *r, const MoTechRendererApi *api) {
    static const MoTech9Slice no_image = {
        {0, 0, 8, 8}, {1, 1, 1, 1}, nullptr, {1, 1, 1, 1}, {255, 255, 255, 255}};
    static const MoTechCamera bad_cameras[] = {
        {0, 0, 0}, {0, 0, NAN}, {0, 0, INFINITY}, {NAN, 0, 1}, {0, INFINITY, 1}};
    static const MoTechVertex pair[2] = {{0, 0, {1, 1, 1, 255}}, {1, 0, {1, 1, 1, 255}}};
    static const MoTechMesh odd = {pair, 2, nullptr, 0};
    EXPECT(r, api->begin_frame(api->self, SMALL_FRAME, SMALL_FRAME) == MOTECH_OK);
    EXPECT(r, api->begin_frame(api->self, SMALL_FRAME, SMALL_FRAME) != MOTECH_OK);
    EXPECT(r, api->draw_9slice(api->self, &no_image) != MOTECH_OK);
    for (size_t i = 0; i < sizeof(bad_cameras) / sizeof(bad_cameras[0]); i++) {
        EXPECT(r, api->set_camera(api->self, &bad_cameras[i]) != MOTECH_OK);
    }
    EXPECT(r, api->draw_mesh(api->self, &odd) != MOTECH_OK);
    EXPECT(r, api->end_frame(api->self) == MOTECH_OK);
    uint32_t w = 0, h = 0;
    EXPECT(r, api->readback_rgba(api->self, nullptr, 0, &w, &h) == MOTECH_ERR_FULL);
    EXPECT(r, w == SMALL_FRAME && h == SMALL_FRAME);
}

int motech_conformance_render(MoTechConformance *r, const MoTechRendererApi *api) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    EXPECT(r, api != nullptr);
    EXPECT(r, motech_renderer_api_complete(api));
    if (!api || !motech_renderer_api_complete(api)) {
        return motech_toy_verdict(r);
    }
    render_frame_rules(r, api);
    render_pixels(r, api);
    render_readback(r, api);
    render_refusals(r, api);
    return motech_toy_verdict(r);
}

/* Scene. */

/* A floor from -4 to 4 at y = 0, seen from above at height 6 with a 90 degree field of view. */
static const MoTechSceneVertex scene_floor[4] = {{{-4, 0, -4}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
                                                 {{-4, 0, 4}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
                                                 {{4, 0, 4}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
                                                 {{4, 0, -4}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}}};
/* A thin shadow caster at y = 2 over the middle. */
static const MoTechSceneVertex scene_blocker[4] = {{{-0.5f, 2, -1}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
                                                   {{-0.5f, 2, 1}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
                                                   {{0.5f, 2, 1}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
                                                   {{0.5f, 2, -1}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}}};
/* An emissive patch over the upper left corner of the floor. */
static const MoTechSceneVertex scene_patch[4] = {
    {{-3.5f, 0.5f, -3.5f}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
    {{-3.5f, 0.5f, -2.5f}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
    {{-2.5f, 0.5f, -2.5f}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
    {{-2.5f, 0.5f, -3.5f}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}}};
static const uint32_t scene_quad[6] = {0, 1, 2, 0, 2, 3};

/** The size of every scene mesh. */
enum { QUAD_VERTICES = 4, QUAD_INDICES = 6 };
/** Probed pixels of the lit frames, and how far apart their green channels must or may be. */
enum {
    MIDDLE_PIXEL = 16,
    PATCH_PIXEL = 7,
    SHADOWED_COLUMN = 21,
    OPEN_COLUMN = 10,
    LIGHT_GAIN = 20,
    POINT_GAIN = 40,
    FALLOFF_GAIN = 30,
    BACKGROUND_TOL = 3
};

static constexpr float AMBIENT = 0.1f;
static constexpr float BULB_INTENSITY = 4.0f;
static constexpr float SUN_INTENSITY = 3.0f;
static constexpr float BULB_HEIGHT = 2.0f;
static constexpr float QUARTER_RADIANCE = 0.25f;
static constexpr float SPOT_INNER_RADIANS = 0.2f;
static constexpr float LIT_FLOOR = 0.3f;
static constexpr float METAL_TINT_RATIO = 4.0f;

static const MoTechLight SCENE_SUN = {.type = MOTECH_LIGHT_DIRECTIONAL,
                                      .direction = {0, -1, 0},
                                      .color = {1, 1, 1},
                                      .intensity = SUN_INTENSITY};

/** What one probe frame holds. */
typedef struct SceneCase {
    float ambient;
    const MoTechLight *light; /* may be nullptr */
    bool blocker;
    bool patch;
} SceneCase;

/** The four light types under test. */
typedef struct SceneLights {
    MoTechLight sun;
    MoTechLight bulb;
    MoTechLight spot;
    MoTechLight panel;
} SceneLights;

/** Submits the light and the meshes of one probe frame. Returns the number of failed calls. */
static int scene_submit(const MoTechSceneApi *api, const SceneCase *c,
                        const MoTechSceneMesh *blocker, const MoTechSceneMesh *patch) {
    int bad = 0;
    if (c->light) {
        bad += failed(api->submit_light(api->self, c->light));
    }
    MoTechSceneInstance inst = {blocker, motech_mat4_identity(), nullptr};
    if (c->blocker) {
        bad += failed(api->submit_instance(api->self, &inst));
    }
    if (c->patch) {
        inst.mesh = patch;
        bad += failed(api->submit_instance(api->self, &inst));
    }
    return bad;
}

/** Renders one probe frame and returns the number of failed calls. */
static int scene_render(const MoTechSceneApi *api, const SceneCase *c, uint8_t *out) {
    MoTechSceneMesh floor = {scene_floor, scene_quad, QUAD_VERTICES, QUAD_INDICES,
                             motech_material_default()};
    MoTechSceneMesh blocker = {scene_blocker, scene_quad, QUAD_VERTICES, QUAD_INDICES,
                               motech_material_default()};
    MoTechSceneMesh patch = {scene_patch, scene_quad, QUAD_VERTICES, QUAD_INDICES,
                             motech_material_default()};
    patch.material.base_color = (MoTechVec3){0.0f, 0.0f, 0.0f};
    patch.material.emissive = (MoTechVec3){1.0f, 0.0f, 0.0f};
    MoTechSceneGeometry geometry = {&floor, 1};
    const MoTechSceneCamera camera = {{0, 6, 0}, {0, -1, 0}, {0, 0, -1}, 1.5707964f, 0.1f, 100.0f};
    const MoTechSceneEnvironment env = {{c->ambient, c->ambient, c->ambient},
                                        {0.25f, 0.25f, 0.25f}};
    int bad = 0;
    bad += failed(api->set_geometry(api->self, &geometry));
    bad += failed(api->begin_scene(api->self, RENDER_SIZE, RENDER_SIZE));
    bad += failed(api->set_camera(api->self, &camera));
    bad += failed(api->set_environment(api->self, &env));
    bad += scene_submit(api, c, &blocker, &patch);
    bad += failed(api->end_scene(api->self));
    uint32_t w = 0, h = 0;
    bad += failed(api->readback_rgba(api->self, out, RENDER_BYTES, &w, &h));
    /* the meshes above live on this stack, so the borrowed map must not outlive them */
    bad += failed(api->set_geometry(api->self, nullptr));
    return bad + (w != RENDER_SIZE || h != RENDER_SIZE ? 1 : 0);
}

/** The green channel stands for the brightness, every probed surface is white or gray. */
static int shade_at(const uint8_t *buf, uint32_t x, uint32_t y) {
    return buf[((size_t)y * RENDER_SIZE + x) * RGBA_BYTES + 1u];
}

/** Builds one light of every type from the sun. */
static SceneLights scene_lights(void) {
    SceneLights l = {.sun = SCENE_SUN};
    l.bulb = l.sun;
    l.bulb.type = MOTECH_LIGHT_POINT;
    l.bulb.position = (MoTechVec3){0, BULB_HEIGHT, 0};
    l.bulb.intensity = BULB_INTENSITY;
    l.bulb.attenuation = motech_attenuation_inverse_square(0.0f);
    l.spot = l.bulb;
    l.spot.type = MOTECH_LIGHT_SPOT;
    l.spot.inner_cone = SPOT_INNER_RADIANS;
    l.spot.outer_cone = 0.5f;
    l.panel = l.bulb;
    l.panel.type = MOTECH_LIGHT_AREA;
    l.panel.right = (MoTechVec3){1, 0, 0};
    l.panel.half_width = 0.5f;
    l.panel.half_height = 0.5f;
    return l;
}

/** Checks the light evaluator: every light type, attenuation and cones. */
static void scene_samples(MoTechConformance *r, const SceneLights *l) {
    static const MoTechVec3 beside = {5, 0, 5};
    static const MoTechVec3 outside_cone = {3, 0, 0};
    static const MoTechVec3 behind_panel = {0, 4, 0};
    MoTechLightSample s;
    bool lights_valid =
        motech_light_valid(&l->sun) && motech_light_valid(&l->bulb) && motech_light_valid(&l->spot);
    lights_valid = lights_valid && motech_light_valid(&l->panel);
    EXPECT(r, lights_valid);
    EXPECT(r, motech_light_sample(&l->sun, beside, &s));
    EXPECT(r,
           within(s.to_light.y, 1.0f, TIGHT_EPS) && within(s.radiance.x, SUN_INTENSITY, TIGHT_EPS));
    EXPECT(r, motech_light_sample(&l->bulb, (MoTechVec3){0, 0, 0}, &s));
    EXPECT(r, within(s.distance, BULB_HEIGHT, LOOSE_EPS) && within(s.radiance.x, 1.0f, LOOSE_EPS));
    EXPECT(r, motech_light_sample(&l->bulb, (MoTechVec3){0, -2, 0}, &s));
    EXPECT(r, within(s.radiance.x, QUARTER_RADIANCE, LOOSE_EPS));
    EXPECT(r, motech_light_sample(&l->spot, (MoTechVec3){0, 0, 0}, &s));
    EXPECT(r, within(s.radiance.x, 1.0f, LOOSE_EPS));
    EXPECT(r, !motech_light_sample(&l->spot, outside_cone, &s));
    EXPECT(r, motech_light_sample(&l->panel, (MoTechVec3){0, 0, 0}, &s));
    EXPECT(r, !motech_light_sample(&l->panel, behind_panel, &s));
}

/** Checks a disabled and a negative light, then the shading of a rough and a metal surface. */
static void scene_shading(MoTechConformance *r, const MoTechLight *lamp) {
    MoTechLight bulb = *lamp;
    MoTechLightSample s;
    bulb.flags = MOTECH_LIGHT_DISABLED;
    EXPECT(r, !motech_light_sample(&bulb, (MoTechVec3){0, 0, 0}, &s));
    bulb.flags = 0;
    bulb.intensity = -1.0f;
    EXPECT(r, !motech_light_valid(&bulb));
    MoTechMaterial m = motech_material_default();
    MoTechLightSample overhead = {{0, 1, 0}, 1.0f, {1, 1, 1}};
    MoTechVec3 lit = motech_pbr_shade(&m, (MoTechVec3){0, 1, 0}, (MoTechVec3){0, 1, 0}, &overhead);
    EXPECT(r, lit.x > LIT_FLOOR && within(lit.x, lit.z, TIGHT_EPS));
    m.metallic = 1.0f;
    m.base_color = (MoTechVec3){1, 0, 0};
    lit = motech_pbr_shade(&m, (MoTechVec3){0, 1, 0}, (MoTechVec3){0, 1, 0}, &overhead);
    EXPECT(r, lit.x > lit.y * METAL_TINT_RATIO);
}

/** Checks scene rules: submissions need a scene, a scene needs a camera. */
static void scene_rules(MoTechConformance *r, const MoTechSceneApi *api, const MoTechLight *bulb) {
    EXPECT(r, api->submit_light(api->self, bulb) != MOTECH_OK);
    EXPECT(r, api->end_scene(api->self) != MOTECH_OK);
    EXPECT(r, api->begin_scene(api->self, 0, SMALL_FRAME) != MOTECH_OK);
    EXPECT(r, api->readback_rgba(api->self, nullptr, 0, nullptr, nullptr) != MOTECH_OK);
}

/** Checks the background, ambient only, emission and point light falloff. */
static void scene_brightness(MoTechConformance *r, const uint8_t *base, const uint8_t *emit,
                             const uint8_t *point) {
    static const MoTechColor background = {128, 128, 128, 255};
    static const MoTechColor black = {0, 0, 0, 255};
    static const MoTechColor glow = {255, 0, 0, 255};
    const uint32_t mid = MIDDLE_PIXEL;
    const uint32_t edge = PATCH_PIXEL;
    EXPECT(r, pixel_is(base, 0, 0, background, BACKGROUND_TOL));
    EXPECT(r, shade_at(base, mid, mid) > shade_at(emit, mid, mid) + LIGHT_GAIN);
    EXPECT(r, pixel_is(emit, mid, mid, black, 2));
    EXPECT(r, pixel_is(emit, edge, edge, glow, 2));
    /* a point light falls off with distance and never darkens the ambient */
    EXPECT(r, shade_at(point, mid, mid) > shade_at(base, mid, mid) + POINT_GAIN);
    EXPECT(r, shade_at(point, mid, mid) > shade_at(point, edge, mid) + FALLOFF_GAIN);
    EXPECT(r, shade_at(point, edge, mid) >= shade_at(base, edge, mid));
}

/** Checks that a shadow flag darkens what the blocker hides and nothing else. */
static void scene_shadows(MoTechConformance *r, const uint8_t *base, const uint8_t *on,
                          const uint8_t *off) {
    const uint32_t mid = MIDDLE_PIXEL;
    const uint32_t hid = SHADOWED_COLUMN;
    const uint32_t open = OPEN_COLUMN;
    EXPECT(r, shade_at(off, hid, mid) > shade_at(base, hid, mid) + LIGHT_GAIN);
    EXPECT(r, abs(shade_at(on, hid, mid) - shade_at(base, hid, mid)) <= 2);
    EXPECT(r, abs(shade_at(on, open, mid) - shade_at(off, open, mid)) <= 1);
    EXPECT(r, shade_at(on, open, mid) > shade_at(base, open, mid) + LIGHT_GAIN);
}

/** Checks the probe frames: brightness, shadows and equal pixels for equal submissions. */
static void scene_pictures(MoTechConformance *r, const MoTechSceneApi *api, const SceneLights *l) {
    uint8_t base[RENDER_BYTES] = {0};
    uint8_t point[RENDER_BYTES] = {0};
    uint8_t shadow_on[RENDER_BYTES] = {0};
    uint8_t shadow_off[RENDER_BYTES] = {0};
    uint8_t emit[RENDER_BYTES] = {0};
    uint8_t again[RENDER_BYTES] = {0};
    MoTechLight sun_shadow = l->sun;
    sun_shadow.direction = (MoTechVec3){1, -1, 0};
    MoTechLight sun_open = sun_shadow;
    sun_open.flags = MOTECH_LIGHT_NO_SHADOW;
    SceneCase c_base = {AMBIENT, nullptr, false, false};
    SceneCase c_point = {AMBIENT, &l->bulb, false, false};
    SceneCase c_on = {AMBIENT, &sun_shadow, true, false};
    SceneCase c_off = {AMBIENT, &sun_open, true, false};
    SceneCase c_emit = {0.0f, nullptr, false, true};
    EXPECT(r, scene_render(api, &c_base, base) == 0);
    EXPECT(r, scene_render(api, &c_point, point) == 0);
    EXPECT(r, scene_render(api, &c_on, shadow_on) == 0);
    EXPECT(r, scene_render(api, &c_off, shadow_off) == 0);
    EXPECT(r, scene_render(api, &c_emit, emit) == 0);
    scene_brightness(r, base, emit, point);
    scene_shadows(r, base, shadow_on, shadow_off);
    /* the same submission gives the same pixels */
    EXPECT(r, scene_render(api, &c_point, again) == 0);
    EXPECT(r, motech_render_hash(point, sizeof(point)) == motech_render_hash(again, sizeof(again)));
}

/** A camera that the scene accepts. */
static const MoTechSceneCamera SCENE_GOOD_CAMERA = {{0, 1, 0}, {0, 0, 1}, {0, 1, 0},
                                                    1.0f,      0.1f,      10.0f};

/** Checks that bad input is refused and leaves the open scene able to finish. */
static void scene_refusals(MoTechConformance *r, const MoTechSceneApi *api,
                           const MoTechLight *bulb) {
    static const MoTechSceneCamera flat = {{0, 1, 0}, {0, 0, 0}, {0, 1, 0}, 1.0f, 0.1f, 10.0f};
    EXPECT(r, api->begin_scene(api->self, SMALL_FRAME, SMALL_FRAME) == MOTECH_OK);
    EXPECT(r, api->begin_scene(api->self, SMALL_FRAME, SMALL_FRAME) != MOTECH_OK);
    EXPECT(r, api->end_scene(api->self) != MOTECH_OK);
    MoTechLight negative = *bulb;
    negative.intensity = -1.0f;
    EXPECT(r, api->submit_light(api->self, &negative) != MOTECH_OK);
    static const float lost[] = {NAN, INFINITY};
    for (size_t i = 0; i < sizeof(lost) / sizeof(lost[0]); i++) {
        MoTechLight broken = *bulb;
        broken.intensity = lost[i];
        EXPECT(r, api->submit_light(api->self, &broken) != MOTECH_OK);
    }
    EXPECT(r, api->submit_instance(api->self, nullptr) != MOTECH_OK);
    MoTechSceneInstance no_mesh = {nullptr, motech_mat4_identity(), nullptr};
    EXPECT(r, api->submit_instance(api->self, &no_mesh) != MOTECH_OK);
    EXPECT(r, api->set_camera(api->self, &flat) != MOTECH_OK);
    EXPECT(r, api->set_camera(api->self, &SCENE_GOOD_CAMERA) == MOTECH_OK);
}

/** Checks that every scene needs its own environment and finishes once it has one. */
static void scene_environment(MoTechConformance *r, const MoTechSceneApi *api) {
    static const MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    /* no environment was set in this scene, and nothing is defaulted */
    EXPECT(r, api->end_scene(api->self) == MOTECH_ERR_INVALID);
    EXPECT(r, api->set_environment(api->self, &dark) == MOTECH_OK);
    EXPECT(r, api->end_scene(api->self) == MOTECH_OK);
    /* the environment of the last scene does not carry over */
    EXPECT(r, api->begin_scene(api->self, SMALL_FRAME, SMALL_FRAME) == MOTECH_OK);
    EXPECT(r, api->set_camera(api->self, &SCENE_GOOD_CAMERA) == MOTECH_OK);
    EXPECT(r, api->end_scene(api->self) == MOTECH_ERR_INVALID);
    EXPECT(r, api->set_environment(api->self, &dark) == MOTECH_OK);
    EXPECT(r, api->end_scene(api->self) == MOTECH_OK);
    uint32_t w = 0, h = 0;
    EXPECT(r, api->readback_rgba(api->self, nullptr, 0, &w, &h) == MOTECH_ERR_FULL);
    EXPECT(r, w == SMALL_FRAME && h == SMALL_FRAME);
}

/** Checks that a scene takes as many lights and instances as the table reports and no more. */
static void scene_limits(MoTechConformance *r, const MoTechSceneApi *api, const MoTechLight *bulb) {
    static const MoTechSceneEnvironment dark = {{0, 0, 0}, {0, 0, 0}};
    const MoTechSceneMesh chip = {scene_blocker, scene_quad, QUAD_VERTICES, QUAD_INDICES,
                                  motech_material_default()};
    const MoTechSceneInstance inst = {&chip, motech_mat4_identity(), nullptr};
    int bad = 0;
    EXPECT(r, api->begin_scene(api->self, SMALL_FRAME, SMALL_FRAME) == MOTECH_OK);
    for (uint32_t i = 0; i < api->limits.lights && bad == 0; i++) {
        bad += failed(api->submit_light(api->self, bulb));
    }
    EXPECT(r, bad == 0);
    EXPECT(r, api->submit_light(api->self, bulb) == MOTECH_ERR_FULL);
    for (uint32_t i = 0; i < api->limits.instances && bad == 0; i++) {
        bad += failed(api->submit_instance(api->self, &inst));
    }
    EXPECT(r, bad == 0);
    EXPECT(r, api->submit_instance(api->self, &inst) == MOTECH_ERR_FULL);
    EXPECT(r, api->set_camera(api->self, &SCENE_GOOD_CAMERA) == MOTECH_OK);
    EXPECT(r, api->set_environment(api->self, &dark) == MOTECH_OK);
    /* a renderer may hold fewer triangles than so many instances have */
    const int ended = api->end_scene(api->self);
    EXPECT(r, ended == MOTECH_OK || ended == MOTECH_ERR_FULL);
}

int motech_conformance_scene(MoTechConformance *r, const MoTechSceneApi *api) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    EXPECT(r, api != nullptr);
    EXPECT(r, motech_scene_api_complete(api));
    if (!api || !motech_scene_api_complete(api)) {
        return motech_toy_verdict(r);
    }
    const SceneLights lights = scene_lights();
    scene_samples(r, &lights);
    scene_shading(r, &lights.bulb);
    scene_rules(r, api, &lights.bulb);
    scene_pictures(r, api, &lights);
    scene_refusals(r, api, &lights.bulb);
    scene_environment(r, api);
    scene_limits(r, api, &lights.bulb);
    (void)motech_conformance_lighting(r, api);
    return motech_toy_verdict(r);
}
