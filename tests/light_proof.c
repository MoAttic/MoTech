#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "light_figure.h"
#include "motech/scene.h"

/*
 * One room, one figure with a weapon and one projectile, drawn in every built in style with the
 * software scene renderer. The geometry, the sun, the lamps and the camera never change. Only the
 * level light does. Without an argument it draws small frames twice and compares them. With a
 * folder it writes large ones there as PPM files, and with a style after it only those of the
 * style, so that several of them can run at once.
 */

constexpr float PI = 3.14159265f;
constexpr uint32_t SMALL_W = 48;
constexpr uint32_t SMALL_H = 27;
constexpr uint32_t LARGE_W = 480;
constexpr uint32_t LARGE_H = 270;

/* What happens in the room. */
typedef enum Shot { SHOT_CALM, SHOT_FLASH, SHOT_ROCKET, SHOT_COUNT } Shot;
constexpr size_t PICTURES = (size_t)MOTECH_LIGHT_STYLE_COUNT * (size_t)SHOT_COUNT;

static const char *const SHOT_NAMES[SHOT_COUNT] = {"calm", "flash", "rocket"};

/* The parts of the scene, each with one material. */
typedef struct Room {
    MoTechSceneVertex floor[4];
    FigureMesh walls;
    FigureMesh figure;
    FigureMesh weapon;
    FigureMesh rocket;
} Room;

static Room g_room;

static const MoTechVec3 MUZZLE = {1.0f, 1.38f, 0.75f};
static const MoTechVec3 ROCKET = {-0.55f, 1.1f, 1.35f};

static void build_room(void) {
    FigureMesh *w = &g_room.walls;
    static const float corner[4][2] = {{-1, -1}, {-1, 1}, {1, 1}, {1, -1}};
    for (uint32_t i = 0; i < 4; i++) {
        g_room.floor[i] = (MoTechSceneVertex){{corner[i][0] * 8.0f, 0, corner[i][1] * 6.0f},
                                              {0, 1, 0},
                                              corner[i][0] * 4.0f,
                                              corner[i][1] * 3.0f,
                                              {1, 1, 1, 1}};
    }
    figure_box(w, (MoTechVec3){0, 2.5f, -3.5f}, (MoTechVec3){8, 2.5f, 0.25f});
    figure_box(w, (MoTechVec3){-3.2f, 1.6f, -1.6f}, (MoTechVec3){0.35f, 1.6f, 0.35f});
    figure_box(w, (MoTechVec3){3.0f, 1.6f, -1.9f}, (MoTechVec3){0.35f, 1.6f, 0.35f});
    figure_box(w, (MoTechVec3){2.3f, 0.35f, 0.5f}, (MoTechVec3){0.35f, 0.35f, 0.35f});

    FigureMesh *f = &g_room.figure;
    figure_ball(f, (MoTechVec3){0, 1.75f, 0}, (MoTechVec3){0.17f, 0.21f, 0.19f}, 12);
    figure_ball(f, (MoTechVec3){0, 1.22f, 0}, (MoTechVec3){0.29f, 0.38f, 0.2f}, 12);
    figure_ball(f, (MoTechVec3){-0.16f, 0.46f, 0}, (MoTechVec3){0.12f, 0.48f, 0.14f}, 10);
    figure_ball(f, (MoTechVec3){0.16f, 0.46f, 0.08f}, (MoTechVec3){0.12f, 0.48f, 0.14f}, 10);
    figure_ball(f, (MoTechVec3){-0.31f, 1.17f, 0.05f}, (MoTechVec3){0.09f, 0.34f, 0.1f}, 8);
    figure_ball(f, (MoTechVec3){0.4f, 1.35f, 0.14f}, (MoTechVec3){0.24f, 0.1f, 0.18f}, 8);

    figure_box(&g_room.weapon, (MoTechVec3){0.68f, 1.38f, 0.42f}, (MoTechVec3){0.08f, 0.07f, 0.3f});
    figure_box(&g_room.weapon, (MoTechVec3){0.68f, 1.28f, 0.3f}, (MoTechVec3){0.05f, 0.1f, 0.06f});
    /* A shell with a nose and two crossed fins, so its shadow shows its shape. */
    figure_box(&g_room.rocket, ROCKET, (MoTechVec3){0.24f, 0.05f, 0.05f});
    figure_ball(&g_room.rocket, (MoTechVec3){ROCKET.x + 0.24f, ROCKET.y, ROCKET.z},
                (MoTechVec3){0.14f, 0.07f, 0.07f}, 8);
    figure_box(&g_room.rocket, (MoTechVec3){ROCKET.x - 0.2f, ROCKET.y, ROCKET.z},
               (MoTechVec3){0.07f, 0.17f, 0.015f});
    figure_box(&g_room.rocket, (MoTechVec3){ROCKET.x - 0.2f, ROCKET.y, ROCKET.z},
               (MoTechVec3){0.07f, 0.015f, 0.17f});
}

/* The light that stays the same in every picture. */
static uint32_t scene_lights(MoTechLight out[4], Shot shot) {
    MoTechLight sun = {.type = MOTECH_LIGHT_DIRECTIONAL,
                       .flags = MOTECH_LIGHT_CAST_SHADOW,
                       .direction = {0.62f, -0.95f, -0.55f},
                       .color = {1.0f, 0.95f, 0.86f},
                       .intensity = 0.75f * PI,
                       .source_radius = 0.01f};
    MoTechLight torch = {.type = MOTECH_LIGHT_POINT,
                         .flags = MOTECH_LIGHT_CAST_SHADOW,
                         .position = {-1.7f, 2.9f, -0.2f},
                         .color = {1.0f, 0.62f, 0.3f},
                         .intensity = 2.4f * PI,
                         .attenuation = motech_attenuation_inverse_square(8.0f),
                         .source_radius = 0.12f};
    MoTechLight glow = torch;
    glow.position = (MoTechVec3){1.5f, 2.4f, -1.5f};
    glow.color = (MoTechVec3){0.2f, 0.72f, 0.8f};
    glow.intensity = 1.2f * PI;
    out[0] = sun;
    out[1] = torch;
    out[2] = glow;
    if (shot == SHOT_CALM) {
        return 3;
    }
    MoTechLight effect = torch;
    effect.flags = MOTECH_LIGHT_CAST_SHADOW | MOTECH_LIGHT_EFFECT;
    effect.position = shot == SHOT_FLASH ? MUZZLE : ROCKET;
    effect.color =
        shot == SHOT_FLASH ? (MoTechVec3){1.0f, 0.8f, 0.45f} : (MoTechVec3){1.0f, 0.36f, 0.12f};
    effect.intensity = shot == SHOT_FLASH ? 3.0f * PI : 1.1f * PI;
    effect.source_radius = 0.24f;
    out[3] = effect;
    return 4;
}

/* The palette that a level could have with each style. */
static MoTechLevelLight level_of(MoTechLightStyleId id) {
    static const MoTechLevelLight looks[MOTECH_LIGHT_STYLE_COUNT] = {
        [MOTECH_LIGHT_STYLE_CLEAN_DIRECTIONAL] = {.sky = {0.16f, 0.2f, 0.27f},
                                                  .ground = {0.1f, 0.09f, 0.07f},
                                                  .shadow_tint = {0.02f, 0.04f, 0.09f},
                                                  .rim = {0.35f, 0.4f, 0.5f},
                                                  .rim_direction = {-0.4f, -0.3f, 1.0f},
                                                  .exposure = 1.0f,
                                                  .ceiling = 1.0f},
        [MOTECH_LIGHT_STYLE_AUTHENTIC_DARK] = {.sky = {0.05f, 0.07f, 0.06f},
                                               .ground = {0.03f, 0.04f, 0.03f},
                                               .shadow_tint = {0.0f, 0.02f, 0.01f},
                                               .rim = {0.24f, 0.36f, 0.5f},
                                               .rim_direction = {-0.4f, -0.3f, 1.0f},
                                               .exposure = 0.5f,
                                               .ceiling = 0.75f},
        [MOTECH_LIGHT_STYLE_HIGH_CONTRAST] = {.sky = {0.05f, 0.06f, 0.16f},
                                              .ground = {0.08f, 0.02f, 0.1f},
                                              .shadow_tint = {0.05f, 0.01f, 0.16f},
                                              .rim = {0.45f, 0.35f, 1.0f},
                                              .rim_direction = {-0.4f, -0.3f, 1.0f},
                                              .exposure = 0.5f,
                                              .ceiling = 0.95f},
        [MOTECH_LIGHT_STYLE_WARM_TORCHLIGHT] = {.sky = {0.03f, 0.05f, 0.1f},
                                                .ground = {0.09f, 0.05f, 0.04f},
                                                .shadow_tint = {0.0f, 0.03f, 0.1f},
                                                .rim = {0.9f, 0.45f, 0.15f},
                                                .rim_direction = {-0.4f, -0.3f, 1.0f},
                                                .exposure = 0.7f,
                                                .ceiling = 0.9f},
    };
    MoTechLevelLight level = looks[id];
    if (!motech_light_style_get(id, &level.style) || !motech_level_light_valid(&level)) {
        (void)fprintf(stderr, "light_proof: style %d is broken\n", (int)id);
        exit(1);
    }
    return level;
}

/* Draws one picture. Returns the first status that is no success. */
static int draw(const MoTechSceneApi *api, MoTechLightStyleId id, Shot shot, uint32_t w,
                uint32_t h) {
    MoTechMaterial stone = motech_material_default();
    stone.base_color = (MoTechVec3){0.62f, 0.6f, 0.57f};
    stone.roughness = 0.85f;
    MoTechMaterial skin = motech_material_default();
    skin.base_color = (MoTechVec3){0.5f, 0.55f, 0.42f};
    skin.roughness = 0.55f;
    skin.flags |= MOTECH_SURFACE_RIM;
    MoTechMaterial steel = skin;
    steel.base_color = (MoTechVec3){0.6f, 0.6f, 0.64f};
    steel.metallic = 0.7f;
    steel.roughness = 0.35f;
    MoTechMaterial shell = steel;
    shell.emissive = shot == SHOT_ROCKET ? (MoTechVec3){0.5f, 0.16f, 0.04f} : (MoTechVec3){0};
    /* Dark and light tiles show that a light never adds itself without the surface. */
    static const uint8_t tile_texels[16] = {150, 146, 138, 255, 60,  58,  56,  255,
                                            60,  58,  56,  255, 150, 146, 138, 255};
    static const MoTechImage tile_image = {2, 2, tile_texels};
    static const MoTechSceneTexture tiles = {
        .image = &tile_image, .id = 1, .color_space = MOTECH_SCENE_SRGB};
    static const uint32_t quad[6] = {0, 1, 2, 0, 2, 3};
    MoTechMaterial paving = stone;
    paving.base_color = (MoTechVec3){1, 1, 1};
    paving.roughness = 0.7f;
    paving.texture = &tiles;
    const MoTechSceneMesh still[2] = {{g_room.floor, quad, 4, 6, paving},
                                      figure_mesh(&g_room.walls, stone)};
    const MoTechSceneMesh moving[3] = {figure_mesh(&g_room.figure, skin),
                                       figure_mesh(&g_room.weapon, steel),
                                       figure_mesh(&g_room.rocket, shell)};
    const MoTechSceneGeometry geometry = {still, 2};
    const MoTechSceneCamera camera = {
        {1.3f, 2.0f, 4.6f}, {-0.27f, -0.2f, -1.0f}, {0, 1, 0}, 0.85f, 0.1f, 60.0f};
    const MoTechSceneEnvironment night = {{0, 0, 0}, {0.004f, 0.005f, 0.008f}};
    const MoTechLevelLight level = level_of(id);
    MoTechLight lights[4];
    uint32_t light_count = scene_lights(lights, shot);
    int rc = api->set_geometry(api->self, &geometry);
    rc = rc ? rc : api->set_level_light(api->self, &level);
    rc = rc ? rc : api->begin_scene(api->self, w, h);
    rc = rc ? rc : api->set_camera(api->self, &camera);
    rc = rc ? rc : api->set_environment(api->self, &night);
    for (uint32_t i = 0; i < light_count && rc == MOTECH_OK; i++) {
        rc = api->submit_light(api->self, &lights[i]);
    }
    for (uint32_t i = 0; i < 3 && rc == MOTECH_OK; i++) {
        const MoTechSceneInstance instance = {&moving[i], motech_mat4_identity(), nullptr};
        rc = api->submit_instance(api->self, &instance);
    }
    return rc ? rc : api->end_scene(api->self);
}

static bool write_ppm(const char *folder, const char *style, const char *shot, const uint8_t *rgba,
                      uint32_t w, uint32_t h) {
    char path[1024];
    int n = snprintf(path, sizeof(path), "%s/%s-%s.ppm", folder, style, shot);
    if (n < 0 || (size_t)n >= sizeof(path)) {
        return false;
    }
    FILE *file = fopen(path, "wb");
    if (!file) {
        return false;
    }
    bool ok = fprintf(file, "P6\n%" PRIu32 " %" PRIu32 "\n255\n", w, h) > 0;
    for (size_t i = 0; ok && i < (size_t)w * h; i++) {
        ok = fwrite(rgba + i * 4u, 1, 3, file) == 3;
    }
    return fclose(file) == 0 && ok;
}

int main(int argc, char **argv) {
    const char *folder = argc > 1 ? argv[1] : nullptr;
    const char *only = argc > 2 ? argv[2] : nullptr;
    MoTechLightStyle known;
    if (only && !motech_light_style_find(only, &known)) {
        (void)fprintf(stderr, "light_proof: no style is named %s\n", only);
        return 1;
    }
    const uint32_t w = folder ? LARGE_W : SMALL_W;
    const uint32_t h = folder ? LARGE_H : SMALL_H;
    const size_t bytes = (size_t)w * h * 4u;
    uint64_t seen[PICTURES];
    size_t count = 0;
    int failures = 0;
    build_room();
    MoTechSoftScene *scene = motech_soft_scene_create();
    uint8_t *rgba = (uint8_t *)malloc(bytes);
    if (!scene || !rgba) {
        (void)fprintf(stderr, "light_proof: no memory\n");
        free(rgba);
        motech_soft_scene_destroy(scene);
        return 1;
    }
    const MoTechSceneApi *api = motech_soft_scene_api(scene);
    for (uint32_t style = 0; style < MOTECH_LIGHT_STYLE_COUNT; style++) {
        for (uint32_t shot = 0; shot < SHOT_COUNT; shot++) {
            const MoTechLightStyleId id = (MoTechLightStyleId)style;
            const char *name = motech_light_style_name(id);
            if (!name || (only && strcmp(only, name) != 0)) {
                continue;
            }
            uint64_t hash[2] = {0, 1};
            uint32_t passes = folder ? 1 : 2;
            for (uint32_t pass = 0; pass < passes; pass++) {
                uint32_t got_w = 0, got_h = 0;
                if (draw(api, id, (Shot)shot, w, h) != MOTECH_OK ||
                    api->readback_rgba(api->self, rgba, bytes, &got_w, &got_h) != MOTECH_OK) {
                    (void)fprintf(stderr, "light_proof: a picture was refused\n");
                    failures++;
                }
                hash[pass] = motech_render_hash(rgba, bytes);
            }
            if (!folder && hash[0] != hash[1]) {
                (void)fprintf(stderr, "light_proof: two runs differ\n");
                failures++;
            }
            for (size_t i = 0; i < count; i++) {
                failures += seen[i] == hash[0] ? 1 : 0;
            }
            seen[count++] = hash[0];
            (void)printf("%s %s %016" PRIx64 "\n", name, SHOT_NAMES[shot], hash[0]);
            if (folder && !write_ppm(folder, name, SHOT_NAMES[shot], rgba, w, h)) {
                (void)fprintf(stderr, "light_proof: cannot write into %s\n", folder);
                failures++;
            }
        }
    }
    failures += g_room.walls.full || g_room.figure.full ? 1 : 0;
    free(rgba);
    motech_soft_scene_destroy(scene);
    return failures ? 1 : 0;
}
