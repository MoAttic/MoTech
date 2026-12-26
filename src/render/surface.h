#ifndef MOTECH_RENDER_SURFACE_H
#define MOTECH_RENDER_SURFACE_H

#include "motech/material.h"

/*
 * Private seam of the scene renderer: the color of a surface at one point. No game includes this
 * file.
 */

/** The values of one byte and the channels of a color. */
enum { MOTECH_SURFACE_BYTES = 256, MOTECH_SURFACE_CHANNELS = 4 };

/** The linear value of every sRGB byte. */
typedef struct MoTechSrgbTable {
    float linear[MOTECH_SURFACE_BYTES];
} MoTechSrgbTable;

/** What a vertex or a point of a triangle carries for its surface. */
typedef struct MoTechSurfacePoint {
    float u, v;
    float color[MOTECH_SURFACE_CHANNELS];
} MoTechSurfacePoint;

/** The color and the opacity of a point, before any light. */
typedef struct MoTechSurfaceColor {
    MoTechVec3 color;
    float opacity; /* 0 for a masked pixel that is dropped, 1 for one that is kept */
} MoTechSurfaceColor;

/** Turns an sRGB byte into linear light of 0 to 1. */
float motech_surface_linear(uint8_t level);
/** Fills the table of sRGB bytes. */
void motech_surface_srgb(MoTechSrgbTable *table);
/** Multiplies the material, the texel and the vertex color and applies the alpha mode. */
MoTechSurfaceColor motech_surface_color(const MoTechMaterial *material,
                                        const MoTechSrgbTable *table,
                                        const MoTechSurfacePoint *point);
/** Reads the tangent space normal of the material, which has a normal map. Not normalized. */
MoTechVec3 motech_surface_normal(const MoTechMaterial *material, const MoTechSrgbTable *table,
                                 const MoTechSurfacePoint *point);

#endif
