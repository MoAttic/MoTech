/* motech:cartridge-boundary
 * This file owns the reference render cadences and reference surface ratios of the conformance
 * suite, so they are declared here once and nowhere else. */
#include "motech/conformance.h"

#include <math.h>
#include <stdio.h>

#include "motech/interp.h"
#include "motech/viewport.h"

static void record_timing(MoTechConformance *r, bool ok, const char *expr, int line) {
    if (ok) {
        r->passed++;
        return;
    }
    r->failed++;
    char text[sizeof(r->first_failure)];
    (void)snprintf(text, sizeof(text), "conformance failed (line %d): %s", line, expr);
    if (!r->first_failure[0]) {
        (void)snprintf(r->first_failure, sizeof(r->first_failure), "%s", text);
    }
    if (r->log) {
        r->log(r->log_user, text);
    }
}

#define EXPECT_TIMING(r, cond) record_timing((r), (cond), #cond, __LINE__)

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
    run->cadence_ok = run->cadence_ok && motech_interp_cadence_due(run->fixed_hz, run->cadence,
                                                                    run->summed, run->shown,
                                                                    &due) == MOTECH_OK;
    run->shown += due;
    run->window_ok = frame_window_ok(run, frame_dt, alpha) && run->window_ok;
    float blended = -1.0f;
    run->alpha_ok = run->alpha_ok && motech_interp_alpha_valid(alpha) && alpha < 1.0;
    run->interp_ok = run->interp_ok &&
                     motech_interp_scalar(0.0f, 1.0f, alpha, &blended) == MOTECH_OK &&
                     fabs((double)blended - alpha) < 1e-6;
    return true;
}

int motech_conformance_timing(MoTechConformance *r, MoTechEngine *engine) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    EXPECT_TIMING(r, engine != nullptr);
    if (!engine) {
        return MOTECH_ERR_CONTRACT;
    }
    double fixed_dt = motech_engine_fixed_dt(engine);
    double fixed_hz = motech_engine_fixed_hz(engine);
    EXPECT_TIMING(r, fixed_dt > 0.0 && fabs(fixed_dt * fixed_hz - 1.0) < 1e-9);

    for (int power = -CADENCE_POWER_MAX; power <= CADENCE_POWER_MAX; power++) {
        double cadence = fixed_hz * pow(CADENCE_SPREAD, (double)power);
        if (fixed_hz > cadence * MAX_TICKS_PER_FRAME) {
            continue;
        }
        double frame_dt = 1.0 / cadence;
        double whole_frames = ceil(cadence * SECONDS_PER_CADENCE);
        uint64_t frames = (uint64_t)whole_frames;
        uint64_t before = motech_engine_tick_count(engine);
        double carried = motech_engine_alpha(engine) * fixed_dt;
        CadenceRun run = {fixed_hz, cadence, 0, 0, 0.0, true, true, true, true};
        for (uint64_t f = 0; f < frames; f++) {
            if (!run_frame(&run, engine)) {
                break;
            }
        }
        uint64_t summed = run.summed;
        bool alpha_ok = run.alpha_ok;
        bool interp_ok = run.interp_ok;
        bool cadence_ok = run.cadence_ok;
        bool window_ok = run.window_ok;
        uint64_t shown = run.shown;
        double expected = floor((carried + (double)frames * frame_dt) / fixed_dt);
        uint64_t delta = motech_engine_tick_count(engine) - before;
        EXPECT_TIMING(r, summed == delta);
        EXPECT_TIMING(r, fabs((double)delta - expected) <= 1.0);
        EXPECT_TIMING(r, alpha_ok);
        EXPECT_TIMING(r, interp_ok);
        EXPECT_TIMING(r, cadence_ok && window_ok);
        /* the authored frames shown match the frames rendered, within the carried partial tick */
        EXPECT_TIMING(r, fabs((double)shown - (double)frames) <= cadence / fixed_hz + 2.0);
        EXPECT_TIMING(r, motech_engine_fixed_dt(engine) == fixed_dt);
    }
    return r->failed == 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT;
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

static bool near_eq(float a, float b) {
    return fabsf(a - b) <= REL_EPS * fmaxf(1.0f, fabsf(b));
}

static bool rect_eq(MoTechViewportRect a, float x, float y, float w, float h) {
    float tol = REL_EPS * fmaxf(1.0f, fmaxf(w, h));
    return fabsf(a.x - x) <= tol && fabsf(a.y - y) <= tol && fabsf(a.w - w) <= tol &&
           fabsf(a.h - h) <= tol;
}

int motech_conformance_viewport(MoTechConformance *r) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    float design = DESIGN_ACROSS / DESIGN_DOWN;
    for (unsigned i = 0; i < SURFACE_COUNT; i++) {
        float w = 0.0f;
        float h = 0.0f;
        surface_size(i, &w, &h);
        float want = (float)((double)w / (double)h);

        float aspect = 0.0f;
        EXPECT_TIMING(r, motech_viewport_aspect(w, h, &aspect) == MOTECH_OK);
        EXPECT_TIMING(r, near_eq(aspect, want));
        float derived = 0.0f;
        EXPECT_TIMING(r, motech_viewport_width_for(h, aspect, &derived) == MOTECH_OK);
        EXPECT_TIMING(r, near_eq(derived, w));
        EXPECT_TIMING(r, motech_viewport_height_for(w, aspect, &derived) == MOTECH_OK);
        EXPECT_TIMING(r, near_eq(derived, h));
        MoTechViewportOrientation orient = MOTECH_VIEWPORT_SQUARE;
        EXPECT_TIMING(r, motech_viewport_orientation(w, h, &orient) == MOTECH_OK);
        EXPECT_TIMING(r, orient == (w > h   ? MOTECH_VIEWPORT_LANDSCAPE
                                    : w < h ? MOTECH_VIEWPORT_PORTRAIT
                                            : MOTECH_VIEWPORT_SQUARE));
        float unit = 0.0f;
        EXPECT_TIMING(r, motech_viewport_unit(w, h, &unit) == MOTECH_OK);
        EXPECT_TIMING(r, near_eq(unit, w < h ? w : h));

        /* the design aspect fits inside every surface, centered, and the own aspect fills it */
        MoTechViewportRect fit = {0, 0, 0, 0};
        EXPECT_TIMING(r, motech_viewport_fit(w, h, design, &fit) == MOTECH_OK);
        EXPECT_TIMING(r, fit.w > 0.0f && fit.h > 0.0f && fit.x >= 0.0f && fit.y >= 0.0f);
        EXPECT_TIMING(r, fit.x + fit.w <= w * (1.0f + REL_EPS) &&
                             fit.y + fit.h <= h * (1.0f + REL_EPS));
        EXPECT_TIMING(r, near_eq(fit.x * 2.0f + fit.w, w) && near_eq(fit.y * 2.0f + fit.h, h));
        EXPECT_TIMING(r, fabsf(fit.w / fit.h - design) <= REL_EPS * design);
        EXPECT_TIMING(r, motech_viewport_fit(w, h, aspect, &fit) == MOTECH_OK);
        EXPECT_TIMING(r, rect_eq(fit, 0, 0, w, h));

        /* normalized layout resolves to the whole surface and round trips */
        MoTechViewportRect px = {0, 0, 0, 0};
        EXPECT_TIMING(r, motech_viewport_resolve(w, h, (MoTechNormRect){0, 0, 1, 1}, &px) ==
                             MOTECH_OK);
        EXPECT_TIMING(r, rect_eq(px, 0, 0, w, h));
        MoTechNormRect part = {0.1f, 0.2f, 0.5f, 0.25f};
        MoTechNormRect back = {0, 0, 0, 0};
        EXPECT_TIMING(r, motech_viewport_resolve(w, h, part, &px) == MOTECH_OK);
        EXPECT_TIMING(r, motech_viewport_normalize(w, h, px, &back) == MOTECH_OK);
        EXPECT_TIMING(r, near_eq(back.x, part.x) && near_eq(back.y, part.y) &&
                             near_eq(back.w, part.w) && near_eq(back.h, part.h));

        /* the safe zone is symmetric and inside the surface */
        MoTechNormInsets ins = {0, 0, 0, 0};
        MoTechViewportRect safe = {0, 0, 0, 0};
        EXPECT_TIMING(r, motech_viewport_safe_insets(5.0f, &ins) == MOTECH_OK);
        EXPECT_TIMING(r, motech_viewport_inset(w, h, ins, &safe) == MOTECH_OK);
        EXPECT_TIMING(r, near_eq(safe.x, w * 0.05f) && near_eq(safe.y, h * 0.05f));
        EXPECT_TIMING(r, near_eq(safe.x * 2.0f + safe.w, w) && near_eq(safe.y * 2.0f + safe.h, h));
    }

    /* bad input is refused and never fixed silently */
    float scratch = 7.0f;
    EXPECT_TIMING(r, motech_viewport_aspect(0.0f, 1.0f, &scratch) == MOTECH_ERR_INVALID);
    EXPECT_TIMING(r, motech_viewport_aspect((float)NAN, 1.0f, &scratch) == MOTECH_ERR_INVALID);
    EXPECT_TIMING(r, scratch == 7.0f);
    MoTechNormInsets ins = {0, 0, 0, 0};
    EXPECT_TIMING(r, motech_viewport_safe_insets(MOTECH_VIEWPORT_MAX_SAFE_PERCENT + 1.0f, &ins) ==
                         MOTECH_ERR_INVALID);
    EXPECT_TIMING(r, motech_viewport_safe_insets(-1.0f, &ins) == MOTECH_ERR_INVALID);
    return r->failed == 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}
