#ifndef MOTECH_TEST_CVARS_H
#define MOTECH_TEST_CVARS_H

#include "check.h"
#include "motech/cvar.h"

/*
 * Finds a cvar that the test expects to be there. A missing one fails the test and reads as an
 * empty cvar, so the test goes on to its other checks.
 */
static inline const MoTechCvar *test_cvar(const MoTechCvarRegistry *registry, const char *name) {
    static const MoTechCvar missing = {.name = "", .string = "", .reset = ""};
    const MoTechCvar *found = motech_cvar_find(registry, name);
    CHECK(found != nullptr);
    return found != nullptr ? found : &missing;
}

#endif
