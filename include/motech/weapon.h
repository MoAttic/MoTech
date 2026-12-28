#ifndef MOTECH_WEAPON_H
#define MOTECH_WEAPON_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The weapons and ammo pools of a title and of its mod packs. A pool is known by its name,
 * so a pack may bring a pool that the title never heard of. The names and tables of a roster MUST
 * outlive every use of it.
 */

#define MOTECH_WEAPON_SCHEMA "motech.weapon/1"
#define MOTECH_WEAPON_ID_BYTES 64u /* the end included */
#define MOTECH_WEAPONS_MAX 512u    /* over all packs of a roster */
#define MOTECH_AMMO_POOLS_MAX 64u  /* over all packs of a roster */
#define MOTECH_AMMO_UNITS_MAX 1000000u
#define MOTECH_AMMO_NONE "none" /* the ammo_pool of a weapon that needs no ammo */

/**
 * Who a pool is for.
 * @behavior A shared pool feeds several weapons. A power pickup comes with one weapon on its own
 * pedestal.
 * @invariant A pack that adds a shared pool needs at least two weapons of the roster for it.
 */
typedef enum MoTechAmmoPoolKind : uint32_t {
    MOTECH_AMMO_POOL_SHARED = 0,
    MOTECH_AMMO_POOL_POWER_PICKUP
} MoTechAmmoPoolKind;

/**
 * How a weapon acts.
 * @behavior Tells the title which of its weapon routines runs, with the numbers of the weapon.
 * @invariant 0 is no archetype and is refused.
 */
typedef enum MoTechWeaponArchetype : uint32_t {
    MOTECH_WEAPON_MELEE_SWING = 1, /* hits what stands in an arc before the user */
    MOTECH_WEAPON_BOOMERANG,       /* flies out to its range and returns */
    MOTECH_WEAPON_HITSCAN,         /* hits at once along rays */
    MOTECH_WEAPON_PROJECTILE,      /* sends bodies that travel */
    MOTECH_WEAPON_BEAM             /* hits along one line while it is held */
} MoTechWeaponArchetype;

/**
 * One ammo pool.
 * @behavior States what a seat can hold and which pool stands in where this one is not offered.
 * @invariant capacity and pickup are 1 to MOTECH_AMMO_UNITS_MAX. fallback_units is in that range
 * with a fallback_pool, and 0 without one.
 */
typedef struct MoTechAmmoPool {
    const char *id;
    MOTECH_NULLABLE(const char *) fallback_pool;
    uint32_t kind; /* MoTechAmmoPoolKind */
    uint32_t capacity;
    uint32_t pickup;         /* units of one pickup, which may pass the capacity */
    uint32_t fallback_units; /* units of the fallback pool for one unit of this pool */
} MoTechAmmoPool;

/**
 * One weapon of a title.
 * @behavior Holds the numbers of its archetype. Lengths are in units of the title.
 * @invariant ammo_cost is 0 with MOTECH_AMMO_NONE and at least 1 with a pool. Every number is
 * finite and not negative. A melee swing needs range and radius. A boomerang needs range, radius
 * and speed. Hitscan needs range and count, and may have radius and spread. A projectile needs
 * range, speed and count, and may have radius and spread. A beam needs range and may have radius.
 * A number that the archetype does not read is 0.
 */
typedef struct MoTechWeapon {
    const char *id;
    const char *ammo_pool;
    MOTECH_NULLABLE(const char *) slot_group; /* nullptr takes the name of ammo_pool */
    uint32_t archetype;                       /* MoTechWeaponArchetype */
    uint32_t ammo_cost;                       /* units of the pool for one use */
    uint32_t interval_us;                     /* between two uses, or two hits of a beam */
    uint32_t count;                           /* rays or bodies of one use */
    float damage;                             /* of one hit */
    float range;
    float radius;
    float speed;  /* per second */
    float spread; /* half of the cone in radians, up to pi */
} MoTechWeapon;

/**
 * The weapons and pools of one pack.
 * @behavior Mirrors one file of the pack schema.
 * @invariant schema is MOTECH_WEAPON_SCHEMA. A zero count may have no array.
 */
typedef struct MoTechWeaponPack {
    const char *schema;
    const MoTechAmmoPool *ammo_pools MOTECH_COUNTED_BY(ammo_pool_count);
    size_t ammo_pool_count;
    const MoTechWeapon *weapons MOTECH_COUNTED_BY(weapon_count);
    size_t weapon_count;
} MoTechWeaponPack;

/**
 * The packs of a title in load order.
 * @behavior Pack 0 is the title itself and every later one is a mod.
 * @invariant There is at least one pack. A pack may name the pools of any other pack.
 */
typedef struct MoTechWeaponRoster {
    const MoTechWeaponPack *packs MOTECH_COUNTED_BY(pack_count);
    size_t pack_count;
} MoTechWeaponRoster;

/**
 * Why a roster is refused.
 * @behavior Names the rule that the first bad entry breaks.
 * @invariant MOTECH_WEAPON_FAULT_NONE is 0.
 */
typedef enum MoTechWeaponFault : uint32_t {
    MOTECH_WEAPON_FAULT_NONE = 0,
    MOTECH_WEAPON_FAULT_SCHEMA,           /* another schema, or an array is missing */
    MOTECH_WEAPON_FAULT_LIMIT,            /* too many weapons or pools */
    MOTECH_WEAPON_FAULT_ID,               /* a bad name */
    MOTECH_WEAPON_FAULT_TAKEN,            /* a second weapon or pool of one name */
    MOTECH_WEAPON_FAULT_POOL,             /* bad numbers or a bad kind of a pool */
    MOTECH_WEAPON_FAULT_UNKNOWN_FALLBACK, /* a fallback pool that no pack has */
    MOTECH_WEAPON_FAULT_FALLBACK_CHAIN,   /* a circle, or too many units at its end */
    MOTECH_WEAPON_FAULT_FEW_USERS,        /* a new shared pool with fewer than two weapons */
    MOTECH_WEAPON_FAULT_UNKNOWN_POOL,     /* a weapon whose pool no pack has */
    MOTECH_WEAPON_FAULT_WEAPON            /* bad numbers or a bad archetype of a weapon */
} MoTechWeaponFault;

/**
 * The entry that a roster is refused for.
 * @behavior Lets a loader print the pack and the name.
 * @invariant id is the name in the table, or empty for a missing name or a fault of a whole pack.
 */
typedef struct MoTechWeaponRefusal {
    uint32_t fault; /* MoTechWeaponFault */
    size_t pack;
    const char *id;
} MoTechWeaponRefusal;

/**
 * Checks a roster before a match uses it.
 * @behavior Returns MOTECH_OK, or writes the first refusal. The status is MOTECH_ERR_VERSION for
 * another schema, MOTECH_ERR_FULL for a limit, MOTECH_ERR_EXISTS for a taken name,
 * MOTECH_ERR_NOT_FOUND for an unknown pool and MOTECH_ERR_CONTRACT for any other fault.
 * @invariant A name has 1 to 63 lower case letters, digits, hyphens and underscores, with at most
 * one colon between two of them. No pool is named MOTECH_AMMO_NONE. A passed check clears refusal.
 */
int motech_weapon_roster_check(const MoTechWeaponRoster *roster, MoTechWeaponRefusal *refusal);
/**
 * Finds a weapon.
 * @behavior Returns the weapon of the name, or nullptr.
 * @invariant The result belongs to the roster.
 */
MOTECH_NULLABLE(const MoTechWeapon *)
motech_weapon_find(const MoTechWeaponRoster *roster, const char *id);
/**
 * Finds a pool.
 * @behavior Returns the pool of the name, or nullptr, also for MOTECH_AMMO_NONE.
 * @invariant The result belongs to the roster.
 */
MOTECH_NULLABLE(const MoTechAmmoPool *)
motech_ammo_pool_find(const MoTechWeaponRoster *roster, const char *id);
/**
 * Names the slot group of a weapon.
 * @behavior Returns slot_group, or ammo_pool when the weapon names no group.
 * @invariant Weapons of one group share a place in the selection of the title.
 */
const char *motech_weapon_slot_group(const MoTechWeapon *weapon);

/**
 * The pools that a match gives out.
 * @behavior Lists names, since an arena may leave out a pool that a pack brings.
 * @invariant A zero count may have no array.
 */
typedef struct MoTechAmmoOffer {
    const char *const *pools MOTECH_COUNTED_BY(count);
    size_t count;
} MoTechAmmoOffer;

/**
 * What feeds a weapon in a match.
 * @behavior Names the pool to draw from and the units that one use takes from it.
 * @invariant A weapon without ammo has no pool and takes 0 units.
 */
typedef struct MoTechAmmoSupply {
    MOTECH_NULLABLE(const MoTechAmmoPool *) pool;
    uint32_t units;
} MoTechAmmoSupply;

/**
 * Finds what feeds a weapon in a match.
 * @behavior Takes the pool of the weapon when the match offers it, else the first offered pool
 * along its fallbacks, with ammo_cost times the fallback_units on the way. Returns
 * MOTECH_ERR_NOT_FOUND for a pool that the roster lacks and MOTECH_ERR_UNSUPPORTED when the match
 * offers none of them.
 * @invariant The roster has passed its check. A refused call writes nothing.
 */
[[nodiscard]] int motech_weapon_supply(const MoTechWeaponRoster *roster,
                                       const MoTechAmmoOffer *offer, const MoTechWeapon *weapon,
                                       MoTechAmmoSupply *out);

/**
 * Reads an archetype name of the pack schema.
 * @behavior Writes the archetype of melee_swing, boomerang, hitscan, projectile or beam. Returns
 * MOTECH_ERR_NOT_FOUND for any other text.
 * @invariant A refused call writes nothing.
 */
int motech_weapon_archetype_read(const char *name, uint32_t *out);
/**
 * Reads a pool kind name of the pack schema.
 * @behavior Writes the kind of shared or power_pickup. Returns MOTECH_ERR_NOT_FOUND for any other
 * text.
 * @invariant A refused call writes nothing.
 */
int motech_ammo_pool_kind_read(const char *name, uint32_t *out);

#endif
