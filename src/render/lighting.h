#ifndef MOTECH_RENDER_LIGHTING_H
#define MOTECH_RENDER_LIGHTING_H

#include "motech/scene.h"

/*
 * Private seam of the scene renderer: the lighting toggles, the baked light and the tangent frame
 * of the normal maps. No game includes this file.
 */

/** The world directions across a triangle that a normal map is read against. */
typedef struct MoTechTangentFrame {
    MoTechVec3 tangent;   /* along u, zero without a frame */
    MoTechVec3 bitangent; /* toward the top of the image, zero without a frame */
} MoTechTangentFrame;

/** True when the toggle of this kind of light, dynamic or effect, is on. */
bool motech_lighting_reaches(uint32_t toggles, const MoTechLight *light);
/** True for a bake that fits the geometry mesh by mesh with finite values of 0 or more. */
bool motech_lighting_bake_valid(const MoTechSceneBake *bake, const MoTechSceneGeometry *geometry);
/** Finds the frame of a triangle. It is zero when the coordinates span no area. */
MoTechTangentFrame motech_lighting_frame(const MoTechVec3 position[3],
                                         const MoTechSceneVertex *const vertex[3]);
/**
 * Turns a unit normal by a tangent space normal. The frame is made square to the normal first.
 * Without a usable frame or result the normal stays.
 */
MoTechVec3 motech_lighting_bump(const MoTechTangentFrame *frame, MoTechVec3 normal, MoTechVec3 map);

#endif
