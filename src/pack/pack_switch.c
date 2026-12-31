/* The switches of the installed packs, one archived cvar each. */
#include "motech/pack_switch.h"

#include <string.h>

#include "motech/pack.h"

static const char kOn[] = "1";
static const char kOff[] = "0";

/** Takes 0 and 1 alone, as a MoTechCvarValidateFn. */
static bool is_switch(void *user, const char *value) {
    (void)user;
    return strcmp(value, kOn) == 0 || strcmp(value, kOff) == 0;
}

int motech_pack_switch_name(const char *id, char *out, size_t cap) {
    constexpr size_t prefix = sizeof(MOTECH_PACK_SWITCH_PREFIX) - 1;
    if (!out || !motech_pack_name_valid(id)) {
        return MOTECH_ERR_INVALID;
    }
    const size_t length = strlen(id);
    if (cap <= prefix + length) {
        return MOTECH_ERR_FULL;
    }
    memcpy(out, MOTECH_PACK_SWITCH_PREFIX, prefix);
    for (size_t i = 0; i <= length; i++) {
        out[prefix + i] = id[i] == '-' ? '.' : id[i];
    }
    return MOTECH_OK;
}

int motech_pack_switch_register(MoTechCvarRegistry *cvars, const char *id) {
    char name[MOTECH_PACK_SWITCH_NAME_MAX];
    const int named = motech_pack_switch_name(id, name, sizeof name);
    if (named != MOTECH_OK) {
        return named;
    }
    if (!cvars) {
        return MOTECH_ERR_INVALID;
    }
    if (!motech_cvar_register(cvars, name, kOn, MOTECH_CVAR_ARCHIVE)) {
        return MOTECH_ERR_NOMEM;
    }
    /* The registry refuses the check while the saved value fails it. */
    if (motech_cvar_set_validator(cvars, name, is_switch, nullptr) == MOTECH_OK) {
        return MOTECH_OK;
    }
    int status = motech_cvar_reset(cvars, name);
    if (status == MOTECH_OK) {
        status = motech_cvar_set_validator(cvars, name, is_switch, nullptr);
    }
    return status == MOTECH_OK ? MOTECH_ERR_FORMAT : status;
}

bool motech_pack_switch_on(const MoTechCvarRegistry *cvars, const char *id) {
    char name[MOTECH_PACK_SWITCH_NAME_MAX];
    if (!cvars || motech_pack_switch_name(id, name, sizeof name) != MOTECH_OK) {
        return true;
    }
    const MoTechCvar *cvar = motech_cvar_find(cvars, name);
    return !cvar || strcmp(cvar->string, kOff) != 0;
}

int motech_pack_switch_set(MoTechCvarRegistry *cvars, const char *id, bool on) {
    char name[MOTECH_PACK_SWITCH_NAME_MAX];
    const int named = motech_pack_switch_name(id, name, sizeof name);
    if (named != MOTECH_OK) {
        return named;
    }
    return motech_cvar_set(cvars, name, on ? kOn : kOff);
}
