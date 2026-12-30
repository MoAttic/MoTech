#include "conformance_lighting.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "conformance_toy.h"

/**
 * @module Checks the lighting toggles of a Scene plugin on a probe scene in which every light
 * source owns one color channel. A toggle MUST change its own channel and no other one. A hidden
 * mesh MUST leave the baked light of the others alone.
 */

/** The sizes of the probe scene and of its frames. */
enum {
    CORNERS = 4,
    INDICES = 6,
    MESHES = 2,
    PIXEL_BYTES = 4,
    SIDE = 4,     /* the frame of the check of every combination */
    SIDE_MIN = 2, /* a lower frame would put the blocker in front of the probe */
    MARGIN = 8,   /* byte steps that a toggle must move its channel by */
    TOGGLE_BITS = 5
};

/** The color channels, one for each light source. */
enum { BAKED_CHANNEL, DYNAMIC_CHANNEL, EFFECT_CHANNEL, CHANNELS };

static constexpr uint32_t MASKS = (uint32_t)MOTECH_LIGHTING_ALL + 1u;
static constexpr uint32_t ALL = MOTECH_LIGHTING_ALL;
static constexpr uint32_t WORD_BITS = 32;
static constexpr uint64_t MAP_ID = UINT64_C(0x4c49474854);
static constexpr float CAMERA_HEIGHT = 4.0f;
static constexpr float FIELD_OF_VIEW = 1.5707964f; /* the frame spans twice the height */
static constexpr float NEAR_PLANE = 0.1f;
static constexpr float FAR_PLANE = 100.0f;
static constexpr float AMBIENT = 0.1f;
static constexpr float BAKED_RED = 0.4f;

/** Off center, so that the probe at the origin lies on no diagonal. */
static const MoTechSceneVertex FLOOR[CORNERS] = {
    {{-3.7f, 0.0f, -4.2f}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
    {{-3.7f, 0.0f, 3.8f}, {0, 1, 0}, 0, 1, {1, 1, 1, 1}},
    {{4.3f, 0.0f, 3.8f}, {0, 1, 0}, 1, 1, {1, 1, 1, 1}},
    {{4.3f, 0.0f, -4.2f}, {0, 1, 0}, 1, 0, {1, 1, 1, 1}},
};

/** Hides the probe from the dynamic light and stays clear of the view onto it. */
static const MoTechSceneVertex BLOCKER[CORNERS] = {
    {{-1.25f, 1.0f, -0.15f}, {0, 1, 0}, 0, 0, {1, 1, 1, 1}},
    {{-1.25f, 1.0f, 0.35f}, {0, 1, 0}, 0, 1, {1, 1, 1, 1}},
    {{-0.75f, 1.0f, 0.35f}, {0, 1, 0}, 1, 1, {1, 1, 1, 1}},
    {{-0.75f, 1.0f, -0.15f}, {0, 1, 0}, 1, 0, {1, 1, 1, 1}},
};

static const uint32_t QUAD[INDICES] = {0, 1, 2, 0, 2, 3};

/** A normal tilted toward the dynamic light, which comes from -x. */
static const uint8_t TILT_TEXEL[PIXEL_BYTES] = {38, 128, 218, 255};
static const MoTechImage TILT_IMAGE = {1, 1, TILT_TEXEL};
static const MoTechSceneTexture TILT_MAP = {.image = &TILT_IMAGE, .id = MAP_ID};

/** The probe scene and the frame it is drawn into. The renderer borrows the meshes. */
typedef struct Stage {
    MoTechConformance *report;
    const MoTechSceneApi *api;
    uint8_t *frame;
    uint32_t width;
    uint32_t height;
    MoTechSceneMesh meshes[MESHES];
} Stage;

/** The probe pixel of one frame and the hash of the whole frame. */
typedef struct Probe {
    int channel[CHANNELS];
    uint64_t hash;
} Probe;

/** A light along (dx, -1, 0) that owns one channel. */
static MoTechLight probe_light(float dx, int channel, uint32_t flags) {
    float color[CHANNELS] = {0.0f, 0.0f, 0.0f};
    color[channel] = 1.0f;
    MoTechLight light = {0};
    light.type = MOTECH_LIGHT_DIRECTIONAL;
    light.flags = flags;
    light.direction = (MoTechVec3){dx, -1.0f, 0.0f};
    light.color = (MoTechVec3){color[BAKED_CHANNEL], color[DYNAMIC_CHANNEL], color[EFFECT_CHANNEL]};
    light.intensity = 1.0f;
    return light;
}

/** Looks straight down so that the center of the middle pixel sees the origin at any size. */
static MoTechSceneCamera probe_camera(uint32_t width, uint32_t height) {
    float pixel = 2.0f * CAMERA_HEIGHT / (float)height;
    float x = width % 2 == 0 ? 0.5f * pixel : 0.0f;
    float z = height % 2 == 0 ? 0.5f * pixel : 0.0f;
    return (MoTechSceneCamera){{-x, CAMERA_HEIGHT, -z}, {0, -1, 0}, {0, 0, -1},
                               FIELD_OF_VIEW,           NEAR_PLANE, FAR_PLANE};
}

/** The bytes of one whole frame of the stage. */
static size_t frame_bytes(const Stage *stage) {
    return (size_t)stage->width * stage->height * PIXEL_BYTES;
}

/** Submits the camera, the environment and both lights of an open scene. */
static void submit_frame(const Stage *stage) {
    const MoTechSceneApi *api = stage->api;
    MoTechConformance *r = stage->report;
    MoTechSceneCamera camera = probe_camera(stage->width, stage->height);
    MoTechSceneEnvironment env = {{AMBIENT, AMBIENT, AMBIENT}, {0, 0, 0}};
    MoTechLight dynamic = probe_light(1.0f, DYNAMIC_CHANNEL, 0);
    MoTechLight effect = probe_light(0.0f, EFFECT_CHANNEL, MOTECH_LIGHT_EFFECT);
    MOTECH_TOY_EXPECT(r, api->set_camera(api->self, &camera) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, api->set_environment(api->self, &env) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, api->submit_light(api->self, &dynamic) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, api->submit_light(api->self, &effect) == MOTECH_OK);
}

/** Reads the finished frame back and takes the probe. */
static Probe read_probe(const Stage *stage) {
    const MoTechSceneApi *api = stage->api;
    size_t bytes = frame_bytes(stage);
    uint32_t w = 0, h = 0;
    memset(stage->frame, 0, bytes);
    MOTECH_TOY_EXPECT(stage->report,
                      api->readback_rgba(api->self, stage->frame, bytes, &w, &h) == MOTECH_OK);
    MOTECH_TOY_EXPECT(stage->report, w == stage->width && h == stage->height);
    size_t middle =
        ((size_t)(stage->height / 2) * stage->width + stage->width / 2) * (size_t)PIXEL_BYTES;
    Probe probe = {.hash = motech_render_hash(stage->frame, bytes)};
    for (size_t i = 0; i < CHANNELS; i++) {
        probe.channel[i] = stage->frame[middle + i];
    }
    return probe;
}

/** Draws one frame with the toggles that are set. */
static Probe draw(const Stage *stage) {
    const MoTechSceneApi *api = stage->api;
    MOTECH_TOY_EXPECT(stage->report,
                      api->begin_scene(api->self, stage->width, stage->height) == MOTECH_OK);
    submit_frame(stage);
    MOTECH_TOY_EXPECT(stage->report, api->end_scene(api->self) == MOTECH_OK);
    return read_probe(stage);
}

/** Sets the toggles and draws one frame with them. */
static Probe shoot(const Stage *stage, uint32_t toggles) {
    MOTECH_TOY_EXPECT(stage->report,
                      stage->api->set_lighting(stage->api->self, toggles) == MOTECH_OK);
    return draw(stage);
}

/** Gives the renderer the first meshes of the stage and their baked light. */
static void submit_level(const Stage *stage, uint32_t meshes) {
    static const MoTechVec3 red[CORNERS] = {
        {BAKED_RED, 0, 0}, {BAKED_RED, 0, 0}, {BAKED_RED, 0, 0}, {BAKED_RED, 0, 0}};
    static const MoTechVec3 *const mesh_light[MESHES] = {red, nullptr};
    const MoTechSceneBake bake = {mesh_light, meshes};
    const MoTechSceneGeometry geometry = {stage->meshes, meshes};
    const MoTechSceneApi *api = stage->api;
    MOTECH_TOY_EXPECT(stage->report, api->set_geometry(api->self, &geometry) == MOTECH_OK);
    MOTECH_TOY_EXPECT(stage->report, api->set_baked_light(api->self, &bake) == MOTECH_OK);
}

/** Builds the floor and the blocker and gives them to the renderer. */
static void set_scene(Stage *stage) {
    MoTechMaterial mapped = motech_material_default();
    mapped.normal_map = &TILT_MAP;
    stage->meshes[0] = (MoTechSceneMesh){FLOOR, QUAD, CORNERS, INDICES, mapped};
    stage->meshes[1] =
        (MoTechSceneMesh){BLOCKER, QUAD, CORNERS, INDICES, motech_material_default()};
    submit_level(stage, MESHES);
}

/** Leaves the renderer with every toggle on and without the borrowed meshes. */
static void clear_scene(const Stage *stage) {
    const MoTechSceneApi *api = stage->api;
    MOTECH_TOY_EXPECT(stage->report, api->set_lighting(api->self, ALL) == MOTECH_OK);
    MOTECH_TOY_EXPECT(stage->report, api->set_geometry(api->self, nullptr) == MOTECH_OK);
}

/** Each channel follows its own toggles and no other one. */
static void check_isolation(MoTechConformance *r, const Probe seen[]) {
    const uint32_t uses[CHANNELS] = {MOTECH_LIGHTING_BAKED,
                                     MOTECH_LIGHTING_DYNAMIC | MOTECH_LIGHTING_SHADOWS |
                                         MOTECH_LIGHTING_BUMP,
                                     MOTECH_LIGHTING_EFFECT | MOTECH_LIGHTING_BUMP};
    for (uint32_t mask = 0; mask < MASKS; mask++) {
        for (size_t i = 0; i < CHANNELS; i++) {
            MOTECH_TOY_EXPECT(r, seen[mask].channel[i] == seen[mask & uses[i]].channel[i]);
        }
    }
}

/** Every toggle moves its channel, seen against the same frame without it. */
static void check_effects(MoTechConformance *r, const Probe seen[]) {
    const uint32_t baked = MOTECH_LIGHTING_BAKED;
    const uint32_t dynamic = MOTECH_LIGHTING_DYNAMIC;
    const uint32_t shadows = MOTECH_LIGHTING_SHADOWS;
    const uint32_t bump = MOTECH_LIGHTING_BUMP;
    const uint32_t effect = MOTECH_LIGHTING_EFFECT;
    const int none_green = seen[0].channel[DYNAMIC_CHANNEL];
    MOTECH_TOY_EXPECT(r,
                      seen[baked].channel[BAKED_CHANNEL] > seen[0].channel[BAKED_CHANNEL] + MARGIN);
    MOTECH_TOY_EXPECT(r, seen[dynamic].channel[DYNAMIC_CHANNEL] > none_green + MARGIN);
    MOTECH_TOY_EXPECT(r, seen[effect].channel[EFFECT_CHANNEL] >
                             seen[0].channel[EFFECT_CHANNEL] + MARGIN);
    /* the blocker takes the whole dynamic light, with and without the normal map */
    MOTECH_TOY_EXPECT(r, seen[dynamic | shadows].channel[DYNAMIC_CHANNEL] == none_green);
    MOTECH_TOY_EXPECT(r, seen[dynamic | shadows | bump].channel[DYNAMIC_CHANNEL] == none_green);
    /* shadows and bump mapping light nothing on their own */
    MOTECH_TOY_EXPECT(r, seen[shadows].channel[DYNAMIC_CHANNEL] == none_green);
    MOTECH_TOY_EXPECT(r, seen[bump].channel[DYNAMIC_CHANNEL] == none_green);
    MOTECH_TOY_EXPECT(r, seen[bump].channel[EFFECT_CHANNEL] == seen[0].channel[EFFECT_CHANNEL]);
    /* the map turns the floor toward the dynamic light and away from the effect light */
    MOTECH_TOY_EXPECT(r, seen[dynamic | bump].channel[DYNAMIC_CHANNEL] >
                             seen[dynamic].channel[DYNAMIC_CHANNEL] + MARGIN);
    MOTECH_TOY_EXPECT(r, seen[effect | bump].channel[EFFECT_CHANNEL] + MARGIN <
                             seen[effect].channel[EFFECT_CHANNEL]);
}

/** All combinations, each drawn twice with the others in between. */
static void check_combinations(const Stage *stage) {
    Probe seen[MASKS];
    for (uint32_t mask = 0; mask < MASKS; mask++) {
        seen[mask] = shoot(stage, mask);
    }
    for (uint32_t mask = 0; mask < MASKS; mask++) {
        MOTECH_TOY_EXPECT(stage->report, shoot(stage, mask).hash == seen[mask].hash);
    }
    check_isolation(stage->report, seen);
    check_effects(stage->report, seen);
}

/** A bit outside the toggles is refused, alone and among valid ones. */
static void check_bad_toggles(const Stage *stage) {
    const MoTechSceneApi *api = stage->api;
    MoTechConformance *r = stage->report;
    for (uint32_t bit = TOGGLE_BITS; bit < WORD_BITS; bit++) {
        uint32_t stray = UINT32_C(1) << bit;
        MOTECH_TOY_EXPECT(r, api->set_lighting(api->self, stray) == MOTECH_ERR_INVALID);
        MOTECH_TOY_EXPECT(r, api->set_lighting(api->self, stray | ALL) == MOTECH_ERR_INVALID);
    }
    MOTECH_TOY_EXPECT(r, api->set_lighting(api->self, UINT32_MAX) == MOTECH_ERR_INVALID);
}

/** A bake that misses a mesh or its table, or holds a value below 0 or without end, is refused. */
static void check_bad_bakes(const Stage *stage) {
    const MoTechSceneApi *api = stage->api;
    MoTechConformance *r = stage->report;
    const float bad[] = {-1.0f, NAN, INFINITY};
    MoTechVec3 poisoned[CORNERS] = {0};
    const MoTechVec3 *const table[MESHES] = {poisoned, nullptr};
    const MoTechSceneBake short_count = {table, 1};
    const MoTechSceneBake no_table = {nullptr, MESHES};
    const MoTechSceneBake poison = {table, MESHES};
    MOTECH_TOY_EXPECT(r, api->set_baked_light(api->self, &short_count) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, api->set_baked_light(api->self, &no_table) == MOTECH_ERR_INVALID);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        poisoned[CORNERS - 1] = (MoTechVec3){0, 0, bad[i]};
        MOTECH_TOY_EXPECT(r, api->set_baked_light(api->self, &poison) == MOTECH_ERR_INVALID);
    }
}

/** A mesh that the geometry does not have is refused. */
static void check_bad_meshes(const Stage *stage) {
    const MoTechSceneApi *api = stage->api;
    MoTechConformance *r = stage->report;
    MOTECH_TOY_EXPECT(r, api->set_mesh_shown(api->self, MESHES, false) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, api->set_mesh_shown(api->self, UINT32_MAX, false) == MOTECH_ERR_INVALID);
}

/** The lighting configuration and the shown meshes cannot change while a scene is open. */
static void check_open_scene(const Stage *stage, uint64_t want) {
    const MoTechSceneApi *api = stage->api;
    MoTechConformance *r = stage->report;
    MOTECH_TOY_EXPECT(r, api->begin_scene(api->self, stage->width, stage->height) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, api->set_lighting(api->self, 0) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, api->set_baked_light(api->self, nullptr) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, api->set_mesh_shown(api->self, 0, false) == MOTECH_ERR_INVALID);
    submit_frame(stage);
    MOTECH_TOY_EXPECT(r, api->end_scene(api->self) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, read_probe(stage).hash == want);
}

/** No refused call changes what the next frame shows. */
static void check_refusals(const Stage *stage) {
    uint64_t before = shoot(stage, ALL).hash;
    check_bad_toggles(stage);
    check_bad_bakes(stage);
    check_bad_meshes(stage);
    MOTECH_TOY_EXPECT(stage->report, draw(stage).hash == before);
    check_open_scene(stage, before);
}

/** Shows or hides one mesh of the probe scene. */
static void show_mesh(const Stage *stage, uint32_t mesh, bool shown) {
    const MoTechSceneApi *api = stage->api;
    MOTECH_TOY_EXPECT(stage->report, api->set_mesh_shown(api->self, mesh, shown) == MOTECH_OK);
}

/** A hidden mesh is as good as absent, and all baked light stays for the frames after it. */
static void check_hidden_meshes(const Stage *stage) {
    MoTechConformance *r = stage->report;
    submit_level(stage, 1);
    const Probe alone = shoot(stage, ALL);
    submit_level(stage, MESHES);
    const Probe both = shoot(stage, ALL);
    /* the blocker leaves with its shadow, and the floor keeps its baked light */
    show_mesh(stage, 1, false);
    const Probe open = draw(stage);
    MOTECH_TOY_EXPECT(r, open.hash == alone.hash);
    MOTECH_TOY_EXPECT(r, open.channel[BAKED_CHANNEL] == both.channel[BAKED_CHANNEL]);
    MOTECH_TOY_EXPECT(r, open.channel[DYNAMIC_CHANNEL] > both.channel[DYNAMIC_CHANNEL] + MARGIN);
    /* the floor leaves the background at the probe and brings its baked light back */
    show_mesh(stage, 1, true);
    show_mesh(stage, 0, false);
    const Probe gone = draw(stage);
    for (size_t i = 0; i < CHANNELS; i++) {
        MOTECH_TOY_EXPECT(r, gone.channel[i] == 0);
    }
    show_mesh(stage, 0, true);
    MOTECH_TOY_EXPECT(r, draw(stage).hash == both.hash);
    /* new geometry shows every mesh */
    show_mesh(stage, 1, false);
    submit_level(stage, MESHES);
    MOTECH_TOY_EXPECT(r, draw(stage).hash == both.hash);
}

/** New geometry drops the baked light of the old one, so the baked toggle then lights nothing. */
static void check_dropped_bake(const Stage *stage) {
    const MoTechSceneApi *api = stage->api;
    MoTechConformance *r = stage->report;
    const MoTechSceneGeometry geometry = {stage->meshes, MESHES};
    MOTECH_TOY_EXPECT(r, api->set_geometry(api->self, &geometry) == MOTECH_OK);
    const Probe none = shoot(stage, 0);
    const Probe baked = shoot(stage, MOTECH_LIGHTING_BAKED);
    MOTECH_TOY_EXPECT(r, baked.channel[BAKED_CHANNEL] == none.channel[BAKED_CHANNEL]);
}

int motech_conformance_lighting(MoTechConformance *report, const MoTechSceneApi *api) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    MOTECH_TOY_EXPECT(report, motech_scene_api_complete(api));
    if (!motech_scene_api_complete(api)) {
        return motech_toy_verdict(report);
    }
    uint8_t frame[SIDE * SIDE * PIXEL_BYTES];
    Stage stage = {.report = report, .api = api, .frame = frame, .width = SIDE, .height = SIDE};
    set_scene(&stage);
    check_combinations(&stage);
    check_refusals(&stage);
    check_hidden_meshes(&stage);
    check_dropped_bake(&stage);
    clear_scene(&stage);
    return motech_toy_verdict(report);
}

/** Every light moves its channel, and the normal map turns both dynamic ones. */
static void check_looks(const Stage *stage, const Probe *none, const Probe *open) {
    MoTechConformance *r = stage->report;
    Probe flat = shoot(stage, ALL & ~(uint32_t)(MOTECH_LIGHTING_SHADOWS | MOTECH_LIGHTING_BUMP));
    for (size_t i = 0; i < CHANNELS; i++) {
        MOTECH_TOY_EXPECT(r, open->channel[i] > none->channel[i] + MARGIN);
    }
    MOTECH_TOY_EXPECT(r, flat.channel[BAKED_CHANNEL] == open->channel[BAKED_CHANNEL]);
    MOTECH_TOY_EXPECT(r, flat.channel[DYNAMIC_CHANNEL] + MARGIN < open->channel[DYNAMIC_CHANNEL]);
    MOTECH_TOY_EXPECT(r, flat.channel[EFFECT_CHANNEL] > open->channel[EFFECT_CHANNEL] + MARGIN);
}

/** Proves the toggles at the frame size of the stage, with no more frames than the parts need. */
static void check_size(const Stage *stage, uint32_t parts) {
    MoTechConformance *r = stage->report;
    const uint32_t lights = MOTECH_LIGHTING_PART_LOOKS | MOTECH_LIGHTING_PART_SHADOWS;
    const uint32_t whole = MOTECH_LIGHTING_PART_SHADOWS | MOTECH_LIGHTING_PART_REPEAT;
    Probe none = {0};
    Probe open = {0};
    if ((parts & lights) != 0) {
        none = shoot(stage, 0);
        open = shoot(stage, ALL & ~(uint32_t)MOTECH_LIGHTING_SHADOWS);
    }
    if ((parts & MOTECH_LIGHTING_PART_LOOKS) != 0) {
        check_looks(stage, &none, &open);
    }
    if ((parts & whole) == 0) {
        return;
    }
    Probe all = shoot(stage, ALL);
    if ((parts & MOTECH_LIGHTING_PART_SHADOWS) != 0) {
        MOTECH_TOY_EXPECT(r, all.channel[BAKED_CHANNEL] == open.channel[BAKED_CHANNEL]);
        MOTECH_TOY_EXPECT(r, all.channel[DYNAMIC_CHANNEL] == none.channel[DYNAMIC_CHANNEL]);
        MOTECH_TOY_EXPECT(r, all.channel[EFFECT_CHANNEL] == open.channel[EFFECT_CHANNEL]);
    }
    if ((parts & MOTECH_LIGHTING_PART_REPEAT) != 0) {
        MOTECH_TOY_EXPECT(r, draw(stage).hash == all.hash);
    }
}

/** True for a frame side that the size check can draw. */
static bool side_valid(uint32_t side) {
    return side >= SIDE_MIN && side <= MOTECH_RENDER_MAX_DIMENSION;
}

int motech_lighting_check_size(MoTechConformance *report, const MoTechSceneApi *api, uint32_t width,
                               uint32_t height, uint32_t parts) {
    bool refused = !report || !motech_scene_api_complete(api) || !side_valid(width);
    if (refused || !side_valid(height)) {
        return MOTECH_ERR_INVALID;
    }
    Stage stage = {.report = report, .api = api, .width = width, .height = height};
    if ((size_t)width > SIZE_MAX / PIXEL_BYTES / height) {
        return MOTECH_ERR_NOMEM;
    }
    stage.frame = malloc(frame_bytes(&stage));
    if (!stage.frame) {
        return MOTECH_ERR_NOMEM;
    }
    set_scene(&stage);
    check_size(&stage, parts);
    clear_scene(&stage);
    free(stage.frame);
    return motech_toy_verdict(report);
}

int motech_conformance_lighting_size(MoTechConformance *report, const MoTechSceneApi *api,
                                     uint32_t width, uint32_t height) {
    return motech_lighting_check_size(report, api, width, height, MOTECH_LIGHTING_PART_ALL);
}
