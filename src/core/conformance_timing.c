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

/* Render cadences in hertz that a fixed step must survive. */
static const uint32_t CADENCES_HZ[] = {30, 60, 144, 240};
/* A cadence that would need more ticks per frame than this is left to the spiral guard. */
constexpr double MAX_TICKS_PER_FRAME = 4.0;
constexpr double SECONDS_PER_CADENCE = 1.0;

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

    for (size_t i = 0; i < sizeof(CADENCES_HZ) / sizeof(CADENCES_HZ[0]); i++) {
        double cadence = (double)CADENCES_HZ[i];
        if (fixed_hz > cadence * MAX_TICKS_PER_FRAME) {
            continue;
        }
        double frame_dt = 1.0 / cadence;
        uint32_t frames = (uint32_t)(cadence * SECONDS_PER_CADENCE);
        uint64_t before = motech_engine_tick_count(engine);
        double carried = motech_engine_alpha(engine) * fixed_dt;
        uint64_t summed = 0;
        bool alpha_ok = true;
        bool interp_ok = true;
        for (uint32_t f = 0; f < frames; f++) {
            int ticks = motech_engine_advance(engine, frame_dt);
            if (ticks < 0) {
                summed = UINT64_MAX;
                break;
            }
            summed += (uint64_t)ticks;
            double alpha = motech_engine_alpha(engine);
            float blended = -1.0f;
            alpha_ok = alpha_ok && motech_interp_alpha_valid(alpha) && alpha < 1.0;
            interp_ok = interp_ok &&
                        motech_interp_scalar(0.0f, 1.0f, alpha, &blended) == MOTECH_OK &&
                        fabs((double)blended - alpha) < 1e-6;
        }
        double expected = floor((carried + (double)frames * frame_dt) / fixed_dt);
        uint64_t delta = motech_engine_tick_count(engine) - before;
        EXPECT_TIMING(r, summed == delta);
        EXPECT_TIMING(r, fabs((double)delta - expected) <= 1.0);
        EXPECT_TIMING(r, alpha_ok);
        EXPECT_TIMING(r, interp_ok);
        EXPECT_TIMING(r, motech_engine_fixed_dt(engine) == fixed_dt);
    }
    return r->failed == 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

typedef struct Ratio {
    float across;
    float down;
} Ratio;

/* Reference surface ratios: 4:3, 16:9, 21:9 and a portrait 9:16. */
static const Ratio RATIOS[] = {{4.0f, 3.0f}, {16.0f, 9.0f}, {21.0f, 9.0f}, {9.0f, 16.0f}};
constexpr float DESIGN_ACROSS = 16.0f;
constexpr float DESIGN_DOWN = 9.0f;
constexpr float SURFACE_UNIT = 100.0f;
constexpr float EPS = 1e-3f;

static bool near_eq(float a, float b) {
    return fabsf(a - b) <= EPS;
}

static bool rect_eq(MoTechViewportRect a, float x, float y, float w, float h) {
    return near_eq(a.x, x) && near_eq(a.y, y) && near_eq(a.w, w) && near_eq(a.h, h);
}

int motech_conformance_viewport(MoTechConformance *r) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    float design = DESIGN_ACROSS / DESIGN_DOWN;
    for (size_t i = 0; i < sizeof(RATIOS) / sizeof(RATIOS[0]); i++) {
        float w = RATIOS[i].across * SURFACE_UNIT;
        float h = RATIOS[i].down * SURFACE_UNIT;
        float want = RATIOS[i].across / RATIOS[i].down;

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
        EXPECT_TIMING(r, orient == (w > h ? MOTECH_VIEWPORT_LANDSCAPE : MOTECH_VIEWPORT_PORTRAIT));
        float unit = 0.0f;
        EXPECT_TIMING(r, motech_viewport_unit(w, h, &unit) == MOTECH_OK);
        EXPECT_TIMING(r, near_eq(unit, w < h ? w : h));

        /* the design aspect fits inside every surface, centered, and the own aspect fills it */
        MoTechViewportRect fit = {0, 0, 0, 0};
        EXPECT_TIMING(r, motech_viewport_fit(w, h, design, &fit) == MOTECH_OK);
        EXPECT_TIMING(r, fit.w > 0.0f && fit.h > 0.0f && fit.x >= -EPS && fit.y >= -EPS);
        EXPECT_TIMING(r, fit.x + fit.w <= w + EPS && fit.y + fit.h <= h + EPS);
        EXPECT_TIMING(r, near_eq(fit.x * 2.0f + fit.w, w) && near_eq(fit.y * 2.0f + fit.h, h));
        EXPECT_TIMING(r, fabsf(fit.w / fit.h - design) < 1e-4f);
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
