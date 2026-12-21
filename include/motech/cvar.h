#ifndef MOTECH_CVAR_H
#define MOTECH_CVAR_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"

MOTECH_EXTERN_C_BEGIN

typedef enum MoTechCvarFlags {
    MOTECH_CVAR_ARCHIVE = 1u << 0, /* meant to be saved by the host */
    MOTECH_CVAR_READONLY = 1u << 1 /* ordinary set is refused */
} MoTechCvarFlags;

/* Read only view. The registry owns the storage and keeps the pointer stable. */
typedef struct MoTechCvar {
    const char *name;
    const char *string;
    const char *reset; /* default value */
    int32_t integer;
    float value;
    uint32_t flags;
    int modified; /* set on change, cleared by motech_cvar_clear_modified */
} MoTechCvar;

typedef struct MoTechCvarRegistry MoTechCvarRegistry;
typedef void (*MoTechCvarVisitFn)(void *user, const MoTechCvar *cvar);

MoTechCvarRegistry *motech_cvar_registry_create(void);
void motech_cvar_registry_destroy(MoTechCvarRegistry *registry);

/* Names use letters, digits, '_' and '.'. Lookup ignores case. */
int motech_cvar_name_valid(const char *name);

/*
 * Registers a cvar. An existing cvar keeps its value, gains the new flags and
 * takes the new default as its reset value. Returns NULL on invalid input.
 */
const MoTechCvar *motech_cvar_register(MoTechCvarRegistry *registry, const char *name,
                                       const char *def, uint32_t flags);
const MoTechCvar *motech_cvar_find(const MoTechCvarRegistry *registry, const char *name);

int motech_cvar_set(MoTechCvarRegistry *registry, const char *name, const char *value);
int motech_cvar_set_force(MoTechCvarRegistry *registry, const char *name, const char *value);
int motech_cvar_reset(MoTechCvarRegistry *registry, const char *name);
void motech_cvar_clear_modified(MoTechCvarRegistry *registry, const char *name);

size_t motech_cvar_count(const MoTechCvarRegistry *registry);
/* Visits in registration order. */
void motech_cvar_each(const MoTechCvarRegistry *registry, MoTechCvarVisitFn fn, void *user);

MOTECH_EXTERN_C_END

#endif
