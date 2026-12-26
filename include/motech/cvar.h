#ifndef MOTECH_CVAR_H
#define MOTECH_CVAR_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module Console variables: named values with defaults, flags and change tracking. A validator
 * MUST NOT change the registry.
 */

/**
 * Cvar behavior flags.
 * @behavior Selects whether the host saves a cvar, whether an ordinary set is refused and whether
 * the simulation reads the value.
 * @invariant Each flag is one distinct bit, so flags combine with bitwise or.
 */
typedef enum MoTechCvarFlags : uint32_t {
    MOTECH_CVAR_ARCHIVE = 1u << 0,  /* meant to be saved by the host */
    MOTECH_CVAR_READONLY = 1u << 1, /* ordinary set is refused */
    /* A tick reads the value, so a change is a tick input and the value is tick state. */
    MOTECH_CVAR_SIMULATION = 1u << 2
} MoTechCvarFlags;

/**
 * Read only view of one cvar. The registry owns the storage and keeps the pointer stable.
 * @behavior Exposes the name, the string, the default, the integer and float values and the flags.
 * @invariant The pointer stays valid until the registry is destroyed. The value is always finite:
 * text that is not a number gives 0 and a number past the float range gives the nearest limit.
 */
typedef struct MoTechCvar {
    const char *name;
    const char *string;
    const char *reset; /* default value */
    int32_t integer;
    float value;
    uint32_t flags;
    int modified; /* set on change, cleared by motech_cvar_clear_modified */
} MoTechCvar;

/**
 * The cvar registry.
 * @behavior Owns every cvar and finds them by name.
 * @invariant Lookup ignores case and the order of registration is kept.
 */
typedef struct MoTechCvarRegistry MoTechCvarRegistry;
typedef void (*MoTechCvarVisitFn)(void *user, const MoTechCvar *cvar);
/**
 * Decides whether a cvar accepts a value.
 * @behavior Returns true to accept the value and false to refuse it.
 * @invariant The callback must not change the registry.
 */
typedef bool (*MoTechCvarValidateFn)(void *user, const char *value);

/**
 * Creates an empty registry.
 * @behavior Returns a registry with no cvar, or nullptr on failure.
 * @invariant The caller destroys the registry exactly once.
 */
MOTECH_NULLABLE(MoTechCvarRegistry *) motech_cvar_registry_create(void);
/**
 * Destroys a registry.
 * @behavior Frees the registry and every cvar it owns.
 * @invariant Every MoTechCvar pointer of the registry is invalid afterwards.
 */
void motech_cvar_registry_destroy(MoTechCvarRegistry *registry);

/**
 * Checks a cvar name.
 * @behavior Returns true when the name is made of letters, digits, '_' and '.'.
 * @invariant An empty name is never valid.
 */
bool motech_cvar_name_valid(const char *name);

/**
 * Registers a cvar. An existing cvar keeps its value, gains the new flags and
 * takes the new default as its reset value. Returns nullptr on invalid input.
 * @behavior Creates the cvar with the default as its value, or updates an existing one.
 * @invariant An existing cvar never loses its current value through registration.
 */
MOTECH_NULLABLE(const MoTechCvar *)
motech_cvar_register(MoTechCvarRegistry *registry MOTECH_BORROWED, const char *name,
                     const char *def, uint32_t flags);
/**
 * Finds a cvar.
 * @behavior Returns the cvar of the name, ignoring case, or nullptr when it is unknown.
 * @invariant The registry is not changed.
 */
MOTECH_NULLABLE(const MoTechCvar *)
motech_cvar_find(const MoTechCvarRegistry *registry MOTECH_BORROWED, const char *name);

/**
 * Sets a cvar.
 * @behavior Stores the value and marks the cvar modified. A read only cvar is refused with
 * MOTECH_ERR_READONLY and a value the validator refuses gives MOTECH_ERR_INVALID.
 * @invariant A refused call leaves the value unchanged. An unknown name returns
 * MOTECH_ERR_NOT_FOUND, a null value MOTECH_ERR_INVALID and no memory MOTECH_ERR_NOMEM. A
 * deferral may keep or refuse the change of a simulation cvar, see motech_cvar_set_deferral.
 */
int motech_cvar_set(MoTechCvarRegistry *registry, const char *name, const char *value);
/**
 * Installs the validator of a cvar. A null function removes the validator.
 * @behavior Makes every later set and forced set ask the validator first.
 * @invariant Returns MOTECH_ERR_NOT_FOUND for an unknown name and MOTECH_ERR_INVALID when the
 * registry is null or the current value is refused. A refused call changes nothing.
 */
int motech_cvar_set_validator(MoTechCvarRegistry *registry, const char *name,
                              MoTechCvarValidateFn fn, void *user);
/**
 * Sets a cvar and ignores the read only flag.
 * @behavior Stores the value and marks the cvar modified. The validator still applies.
 * @invariant The flags of the cvar are not changed. The other refusals are those of
 * motech_cvar_set.
 */
int motech_cvar_set_force(MoTechCvarRegistry *registry, const char *name, const char *value);
/**
 * Resets a cvar.
 * @behavior Restores the default value of the cvar. The validator still applies.
 * @invariant The default value is not changed. A refused default leaves the value unchanged. A
 * read only cvar returns MOTECH_ERR_READONLY and the other refusals are those of
 * motech_cvar_set.
 */
int motech_cvar_reset(MoTechCvarRegistry *registry, const char *name);
/**
 * Clears the modified mark.
 * @behavior Sets the modified field of the cvar to 0.
 * @invariant The value is not changed.
 */
void motech_cvar_clear_modified(MoTechCvarRegistry *registry, const char *name);

/**
 * Decides when a change to a simulation cvar applies.
 * @behavior Returns 1 to apply the change now, MOTECH_OK when it kept the change for the next tick
 * and a negative status to refuse it.
 * @invariant The callback runs after the flags and the validator let the value pass.
 */
typedef int (*MoTechCvarDeferFn)(void *user, const char *name, const char *value);
/**
 * Sends every change of a MOTECH_CVAR_SIMULATION cvar to a callback. A null function ends that.
 * @behavior Makes every set, forced set and reset of such a cvar ask the callback first.
 * @invariant A change that was kept leaves the value as it is until the owner of the callback sets
 * it. The engine owns the deferral of its registry.
 */
void motech_cvar_set_deferral(MoTechCvarRegistry *registry, MoTechCvarDeferFn fn, void *user);

/**
 * Counts cvars.
 * @behavior Returns the number of registered cvars.
 * @invariant The count never decreases while the registry lives.
 */
size_t motech_cvar_count(const MoTechCvarRegistry *registry);
/**
 * Visits every cvar.
 * @behavior Calls the visitor once per cvar in registration order.
 * @invariant The order of the visits is the order of registration.
 */
void motech_cvar_each(const MoTechCvarRegistry *registry, MoTechCvarVisitFn fn, void *user);

/**
 * Reacts to a cvar change while the process runs.
 * @behavior Is called after the value changed, with the new cvar view and the previous string.
 * @invariant The previous string is valid during the call only. The callback may set other
 * cvars and may add or remove observers.
 */
typedef void (*MoTechCvarObserverFn)(void *user, const MoTechCvar *cvar, const char *old_value);

/**
 * Adds a change observer. A null name observes every cvar.
 * @behavior Makes every later change of the named cvar call the observer, so a subsystem
 * reacts live without a restart. Set, forced set and reset all notify.
 * @invariant Returns MOTECH_ERR_INVALID for a null registry or function, MOTECH_ERR_NOT_FOUND
 * for an unknown name and MOTECH_ERR_EXISTS for the same name, function and user twice.
 * A set to the value the cvar already holds notifies nobody.
 */
int motech_cvar_observe(MoTechCvarRegistry *registry, const char *name, MoTechCvarObserverFn fn,
                        void *user);
/**
 * Removes a change observer.
 * @behavior Stops the calls of the observer added with the same name, function and user.
 * @invariant Returns MOTECH_ERR_NOT_FOUND when no such observer exists. Removal during a
 * notification is safe.
 */
int motech_cvar_unobserve(MoTechCvarRegistry *registry, const char *name, MoTechCvarObserverFn fn,
                          void *user);

#endif
