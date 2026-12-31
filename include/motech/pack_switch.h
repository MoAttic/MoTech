#ifndef MOTECH_PACK_SWITCH_H
#define MOTECH_PACK_SWITCH_H

#include <stddef.h>

#include "motech/character_pack.h"
#include "motech/cvar.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module Which installed packs a player turned on and off. Each pack has one archived cvar of its
 * own, so the choice lives in the config of the player. Nothing here reads, moves or deletes a file
 * of a pack. A game asks for each pack it finds and leaves out what is off.
 */

/* What the cvar name of every pack starts with, before the id. */
#define MOTECH_PACK_SWITCH_PREFIX "pack."
/* The bytes of such a name, the NUL included. */
constexpr size_t MOTECH_PACK_SWITCH_NAME_MAX =
    sizeof(MOTECH_PACK_SWITCH_PREFIX) - 1 + MOTECH_PACK_ID_MAX;

/**
 * Writes the cvar name of a pack.
 * @behavior Joins the prefix and the id. A dot stands for a minus, which no cvar name takes. Gives
 * MOTECH_ERR_INVALID for an id that is no pack name and MOTECH_ERR_FULL for a short buffer.
 * @invariant No id holds a dot, so two packs never share a name. A refused call writes nothing.
 */
int motech_pack_switch_name(const char *id, char *out, size_t cap);
/**
 * Registers the switch of a pack over the value that the config may hold for it.
 * @behavior A pack that the config does not name is on. Gives MOTECH_ERR_FORMAT for a saved value
 * that is neither 0 nor 1, and the pack is on again then. A second call changes nothing.
 * @invariant The cvar is archived and takes 0 and 1 alone. Every other refusal is that of
 * motech_pack_switch_name or of the registry.
 */
int motech_pack_switch_register(MoTechCvarRegistry *cvars, const char *id);
/**
 * Tells whether a pack is on.
 * @behavior Returns false only for a pack whose switch is off. A pack with no switch is on.
 * @invariant The registry is not changed.
 */
bool motech_pack_switch_on(const MoTechCvarRegistry *cvars, const char *id);
/**
 * Turns a pack on or off.
 * @behavior Stores the choice and marks the cvar modified, so a game that watches it reloads live.
 * MOTECH_ERR_NOT_FOUND tells that the pack has no switch.
 * @invariant The config keeps the choice, also while the pack is not installed. A refused call
 * changes nothing.
 */
int motech_pack_switch_set(MoTechCvarRegistry *cvars, const char *id, bool on);

#endif
