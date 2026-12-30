#ifndef MOTECH_RENDER_SCENE_CONST_H
#define MOTECH_RENDER_SCENE_CONST_H

#include "motech/scene.h"

/*
 * Private constants of the scene renderer. One declarator for each constexpr, as GCC requires. No
 * game includes this file.
 */

constexpr float PI_F = 3.14159265358979f;
constexpr float FAR_DISTANCE = 1.0e30f;
constexpr float MIN_ROUGHNESS = 0.04f;
constexpr float SHADOW_BIAS = 2.0e-3f;
constexpr float SHADOW_EPSILON = 1.0e-4f;
constexpr float MIN_ATTENUATION_DENOM = 1.0e-4f;
/* The least sine of the angle between two axes that span a plane. Rounding noise lies below it. */
constexpr float MIN_AXIS_SINE = 1.0e-5f;
constexpr uint32_t MAX_DIMENSION = MOTECH_RENDER_MAX_DIMENSION;
constexpr uint64_t MAX_PIXELS = MOTECH_RENDER_MAX_PIXELS;
constexpr size_t RGB_CHANNELS = 3;
constexpr size_t RGBA_BYTES_PER_PIXEL = 4;
constexpr size_t CLIP_CAPACITY_VERTICES = 6;
/* The budget keeps the largest of the three buffers, the float colors, inside a 32 bit size. */
static_assert(MAX_PIXELS <= UINT32_MAX / (RGB_CHANNELS * sizeof(float)));
constexpr size_t MAX_MESHES = (size_t)1 << 16;
constexpr uint32_t MAX_SCENE_LIGHTS = 64;
constexpr uint32_t MAX_SCENE_INSTANCES = 1024;
constexpr size_t MAX_TRIANGLES = (size_t)1 << 20;
constexpr size_t CORNERS = 3;
constexpr size_t ALPHA = 3; /* alpha is the last channel of a color */
constexpr uint8_t MAX_CHANNEL_LEVEL = 255;
constexpr MoTechColor OPAQUE_WHITE = {255, 255, 255, 255};

/* A matrix is column major. CELL_XY is the cell of row x and column y, T is the translation. */
constexpr size_t MAT4_SIDE_CELLS = 4;
constexpr size_t MAT4_CELLS = 16;
constexpr size_t CELL_XX = 0;
constexpr size_t CELL_YX = 1;
constexpr size_t CELL_ZX = 2;
constexpr size_t CELL_XY = 4;
constexpr size_t CELL_YY = 5;
constexpr size_t CELL_ZY = 6;
constexpr size_t CELL_XZ = 8;
constexpr size_t CELL_YZ = 9;
constexpr size_t CELL_ZZ = 10;
constexpr size_t CELL_XT = 12;
constexpr size_t CELL_YT = 13;
constexpr size_t CELL_ZT = 14;
constexpr size_t CELL_WT = 15;

/* Below these a vector gives no direction, a light no distance and a cone no soft edge. */
constexpr float MIN_DIRECTION_LENGTH_UNITS = 1.0e-6f;
constexpr float MIN_LIGHT_DISTANCE_UNITS = 1.0e-6f;
constexpr float MIN_CONE_SPAN_COSINE = 1.0e-6f;
constexpr float MIN_VIEW_COSINE = 1.0e-4f;
constexpr float SMOOTHSTEP_SLOPE_RATIO = 3.0f;
constexpr float SPECULAR_DENOM_RATIO = 4.0f;
/* The Schlick k of direct light over (roughness + 1) squared, and a dielectric seen head on. */
constexpr float SCHLICK_K_RATIO = 0.125f;
constexpr float DIELECTRIC_REFLECTANCE_RATIO = 0.04f;
constexpr float MIN_DETERMINANT_UNITS3 = 1.0e-12f;
constexpr float MIN_TRIANGLE_AREA_PIXELS2 = 1.0e-6f;
constexpr float MIN_VISIBLE_RATIO = 0.001f;
/* Rays toward a source with a size. The golden angle spreads them evenly over its disc. */
constexpr uint32_t SOURCE_RAYS = 16;
constexpr uint32_t HALF_SHADE_RAYS = 64;
constexpr float GOLDEN_ANGLE_RADIANS = 2.39996323f;
/* An axis whose upright part is past this takes another one as its side reference. */
constexpr float UPRIGHT_COSINE = 0.9f;

#endif
