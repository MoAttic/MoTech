#ifndef MOTECH_CONFORMANCE_LIGHTING_H
#define MOTECH_CONFORMANCE_LIGHTING_H

#include "motech/conformance.h"

/*
 * Private seam of the lighting check at one frame size. The public check runs every part with five
 * frames. The largest strips are too long for one test, so a test there runs each part alone. No
 * game includes this file.
 */

/** The parts of the check, each with the frames it compares. */
typedef enum MoTechLightingPart : uint32_t {
    MOTECH_LIGHTING_PART_LOOKS = 1,   /* each light and the normal map, without shadows */
    MOTECH_LIGHTING_PART_SHADOWS = 2, /* the shadow takes one light and no other */
    MOTECH_LIGHTING_PART_REPEAT = 4,  /* the same frame again gives the same pixels */
    MOTECH_LIGHTING_PART_ALL = 7
} MoTechLightingPart;

/** Runs parts of motech_conformance_lighting_size, with its refusals. */
int motech_lighting_check_size(MoTechConformance *report, const MoTechSceneApi *api, uint32_t width,
                               uint32_t height, uint32_t parts);

#endif
