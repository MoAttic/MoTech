#ifndef MOTECH_TEST_ROM_CATALOG_H
#define MOTECH_TEST_ROM_CATALOG_H

#include "motech/rom_screen.h"

/* Made up codes of a made up game. */
static const MoTechRomCode TEST_PLATFORMS[] = {{"PA", "Platform A"}, {"PB", "Platform B"}};
static const MoTechRomCode TEST_GAMES[] = {{"G1", "First title"}, {"G2", "Second title"}};
static const MoTechRomCode TEST_REGIONS[] = {{"R", "Region R"}, {"S", "Region S"}};
static const MoTechRomCode TEST_REVISIONS[] = {{"00", "Revision 1.0"}, {"01", "Revision 1.1"}};
static const MoTechRomCode TEST_FORMATS[] = {{"img", "Raw image"}, {"swp", "Swapped image"}};

static const MoTechRomCatalog TEST_CATALOG = {{
    [MOTECH_ROM_PLATFORM] = {TEST_PLATFORMS, 2},
    [MOTECH_ROM_GAME] = {TEST_GAMES, 2},
    [MOTECH_ROM_REGION] = {TEST_REGIONS, 2},
    [MOTECH_ROM_REVISION] = {TEST_REVISIONS, 2},
    [MOTECH_ROM_FORMAT] = {TEST_FORMATS, 2},
}};

#endif
