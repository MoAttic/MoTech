#include "motech/weapon.h"

#include <math.h>
#include <string.h>

/** A new shared pool with fewer weapons than this leaves its pickups without a use. */
constexpr size_t SHARED_USERS_MIN = 2;
/** Half of a cone that points everywhere. */
constexpr float SPREAD_MAX_RADIANS = 3.14159265f;

/** The numbers of a weapon that only some archetypes read. */
typedef enum WeaponNumber : uint32_t {
    NUMBER_RANGE = 1,
    NUMBER_RADIUS = 2,
    NUMBER_SPEED = 4,
    NUMBER_SPREAD = 8,
    NUMBER_COUNT = 16
} WeaponNumber;

/** What one archetype reads. */
typedef struct ArchetypeRule {
    const char *name;
    uint32_t needs; /* above 0 */
    uint32_t may;   /* 0 or above, every other number is 0 */
} ArchetypeRule;

/* By archetype. The first one is no archetype. */
static const ArchetypeRule ARCHETYPES[] = {
    [MOTECH_WEAPON_MELEE_SWING] = {"melee_swing", NUMBER_RANGE | NUMBER_RADIUS, 0},
    [MOTECH_WEAPON_BOOMERANG] = {"boomerang", NUMBER_RANGE | NUMBER_RADIUS | NUMBER_SPEED, 0},
    [MOTECH_WEAPON_HITSCAN] = {"hitscan", NUMBER_RANGE | NUMBER_COUNT,
                               NUMBER_RADIUS | NUMBER_SPREAD},
    [MOTECH_WEAPON_PROJECTILE] = {"projectile", NUMBER_RANGE | NUMBER_SPEED | NUMBER_COUNT,
                                  NUMBER_RADIUS | NUMBER_SPREAD},
    [MOTECH_WEAPON_BEAM] = {"beam", NUMBER_RANGE, NUMBER_RADIUS},
};
constexpr uint32_t ARCHETYPE_END = sizeof(ARCHETYPES) / sizeof(ARCHETYPES[0]);

/* By kind. */
static const char *const KINDS[] = {
    [MOTECH_AMMO_POOL_SHARED] = "shared",
    [MOTECH_AMMO_POOL_POWER_PICKUP] = "power_pickup",
};
constexpr uint32_t KIND_END = sizeof(KINDS) / sizeof(KINDS[0]);

/* ---- names ---- */

/** True for a character of a name other than the colon. */
static bool name_character(char c) {
    bool lower = c >= 'a' && c <= 'z';
    bool digit = c >= '0' && c <= '9';
    bool alnum = lower || digit;
    return alnum || c == '-' || c == '_';
}

/** True for a name of the allowed characters with at most one colon between two of them. */
static bool id_ok(const char *id) {
    if (id == nullptr || !name_character(id[0])) {
        return false;
    }
    bool colon = false;
    for (size_t i = 1; i < MOTECH_WEAPON_ID_BYTES; i++) {
        if (id[i] == 0) {
            return id[i - 1] != ':';
        }
        if (id[i] == ':' && !colon) {
            colon = true;
        } else if (!name_character(id[i])) {
            return false;
        }
    }
    return false;
}

/** True for the name of a weapon that needs no ammo. */
static bool is_none(const char *pool) {
    return strcmp(pool, MOTECH_AMMO_NONE) == 0;
}

int motech_weapon_archetype_read(const char *name, uint32_t *out) {
    if (name == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    for (uint32_t i = MOTECH_WEAPON_MELEE_SWING; i < ARCHETYPE_END; i++) {
        if (strcmp(ARCHETYPES[i].name, name) == 0) {
            *out = i;
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

int motech_ammo_pool_kind_read(const char *name, uint32_t *out) {
    if (name == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    for (uint32_t i = 0; i < KIND_END; i++) {
        if (strcmp(KINDS[i], name) == 0) {
            *out = i;
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

/* ---- the roster ---- */

const MoTechWeapon *motech_weapon_find(const MoTechWeaponRoster *roster, const char *id) {
    if (roster == nullptr || id == nullptr) {
        return nullptr;
    }
    for (size_t p = 0; p < roster->pack_count; p++) {
        const MoTechWeaponPack *pack = &roster->packs[p];
        for (size_t i = 0; i < pack->weapon_count; i++) {
            if (strcmp(pack->weapons[i].id, id) == 0) {
                return &pack->weapons[i];
            }
        }
    }
    return nullptr;
}

const MoTechAmmoPool *motech_ammo_pool_find(const MoTechWeaponRoster *roster, const char *id) {
    if (roster == nullptr || id == nullptr) {
        return nullptr;
    }
    for (size_t p = 0; p < roster->pack_count; p++) {
        const MoTechWeaponPack *pack = &roster->packs[p];
        for (size_t i = 0; i < pack->ammo_pool_count; i++) {
            if (strcmp(pack->ammo_pools[i].id, id) == 0) {
                return &pack->ammo_pools[i];
            }
        }
    }
    return nullptr;
}

const char *motech_weapon_slot_group(const MoTechWeapon *weapon) {
    if (weapon == nullptr) {
        return MOTECH_AMMO_NONE;
    }
    return weapon->slot_group != nullptr ? weapon->slot_group : weapon->ammo_pool;
}

/* ---- the check ---- */

/** The roster under check, the pack at hand and the place for its first fault. */
typedef struct Check {
    const MoTechWeaponRoster *roster;
    size_t pack;
    MoTechWeaponRefusal *refusal;
} Check;

/** Writes a refusal and passes its status on. */
static int refuse(const Check *check, uint32_t fault, const char *id, int status) {
    *check->refusal =
        (MoTechWeaponRefusal){.fault = fault, .pack = check->pack, .id = id != nullptr ? id : ""};
    return status;
}

/** True for a number of units from 1 to the limit. */
static bool units_ok(uint32_t units) {
    return units >= 1 && units <= MOTECH_AMMO_UNITS_MAX;
}

/** Checks the schema and the arrays of every pack and the sums of their counts. */
static int check_shape(Check *check) {
    const MoTechWeaponRoster *roster = check->roster;
    size_t pools = 0;
    size_t weapons = 0;
    for (check->pack = 0; check->pack < roster->pack_count; check->pack++) {
        const MoTechWeaponPack *pack = &roster->packs[check->pack];
        if (pack->schema == nullptr || strcmp(pack->schema, MOTECH_WEAPON_SCHEMA) != 0) {
            return refuse(check, MOTECH_WEAPON_FAULT_SCHEMA, "", MOTECH_ERR_VERSION);
        }
        bool pools_missing = pack->ammo_pool_count > 0 && pack->ammo_pools == nullptr;
        bool weapons_missing = pack->weapon_count > 0 && pack->weapons == nullptr;
        if (pools_missing || weapons_missing) {
            return refuse(check, MOTECH_WEAPON_FAULT_SCHEMA, "", MOTECH_ERR_CONTRACT);
        }
        if (pack->ammo_pool_count > MOTECH_AMMO_POOLS_MAX - pools ||
            pack->weapon_count > MOTECH_WEAPONS_MAX - weapons) {
            return refuse(check, MOTECH_WEAPON_FAULT_LIMIT, "", MOTECH_ERR_FULL);
        }
        pools += pack->ammo_pool_count;
        weapons += pack->weapon_count;
    }
    return MOTECH_OK;
}

/** True when a pool and the pool it falls back to carry good names. */
static bool pool_named(const MoTechAmmoPool *pool) {
    if (!id_ok(pool->id) || is_none(pool->id)) {
        return false;
    }
    return pool->fallback_pool == nullptr || id_ok(pool->fallback_pool);
}

/** True when a weapon, its pool and its slot group carry good names. */
static bool weapon_named(const MoTechWeapon *weapon) {
    if (!id_ok(weapon->id) || !id_ok(weapon->ammo_pool)) {
        return false;
    }
    return weapon->slot_group == nullptr || id_ok(weapon->slot_group);
}

/** Checks every name, so that each later look up reads a good one. */
static int check_names(Check *check) {
    const MoTechWeaponRoster *roster = check->roster;
    for (check->pack = 0; check->pack < roster->pack_count; check->pack++) {
        const MoTechWeaponPack *pack = &roster->packs[check->pack];
        for (size_t i = 0; i < pack->ammo_pool_count; i++) {
            const MoTechAmmoPool *pool = &pack->ammo_pools[i];
            if (!pool_named(pool)) {
                return refuse(check, MOTECH_WEAPON_FAULT_ID, pool->id, MOTECH_ERR_CONTRACT);
            }
        }
        for (size_t i = 0; i < pack->weapon_count; i++) {
            const MoTechWeapon *weapon = &pack->weapons[i];
            if (!weapon_named(weapon)) {
                return refuse(check, MOTECH_WEAPON_FAULT_ID, weapon->id, MOTECH_ERR_CONTRACT);
            }
        }
    }
    return MOTECH_OK;
}

/** Gives the next pool of a fallback chain and multiplies the units, or nullptr past the limit. */
static const MoTechAmmoPool *fall_back(const MoTechWeaponRoster *roster, const MoTechAmmoPool *pool,
                                       uint64_t *units) {
    *units *= pool->fallback_units;
    if (pool->fallback_pool == nullptr || *units > MOTECH_AMMO_UNITS_MAX) {
        return nullptr;
    }
    return motech_ammo_pool_find(roster, pool->fallback_pool);
}

/** Walks the fallbacks of a pool to the end. A walk longer than all pools is a circle. */
static int check_chain(const Check *check, const MoTechAmmoPool *start) {
    const MoTechAmmoPool *pool = start;
    uint64_t units = 1;
    for (uint32_t steps = 0; steps < MOTECH_AMMO_POOLS_MAX; steps++) {
        if (pool->fallback_pool == nullptr) {
            return MOTECH_OK;
        }
        if (motech_ammo_pool_find(check->roster, pool->fallback_pool) == nullptr) {
            return refuse(check, MOTECH_WEAPON_FAULT_UNKNOWN_FALLBACK, start->id,
                          MOTECH_ERR_NOT_FOUND);
        }
        pool = fall_back(check->roster, pool, &units);
        if (pool == nullptr) {
            break;
        }
    }
    return refuse(check, MOTECH_WEAPON_FAULT_FALLBACK_CHAIN, start->id, MOTECH_ERR_CONTRACT);
}

/** Counts the weapons of every pack that name a pool. */
static size_t count_users(const MoTechWeaponRoster *roster, const char *pool) {
    size_t users = 0;
    for (size_t p = 0; p < roster->pack_count; p++) {
        const MoTechWeaponPack *pack = &roster->packs[p];
        for (size_t i = 0; i < pack->weapon_count; i++) {
            users += strcmp(pack->weapons[i].ammo_pool, pool) == 0 ? 1u : 0u;
        }
    }
    return users;
}

/** Checks one pool. Only a mod adds a pool that is new, so the pools of the title may stand alone.
 */
static int check_pool(const Check *check, const MoTechAmmoPool *pool) {
    if (motech_ammo_pool_find(check->roster, pool->id) != pool) {
        return refuse(check, MOTECH_WEAPON_FAULT_TAKEN, pool->id, MOTECH_ERR_EXISTS);
    }
    bool fallback_ok =
        pool->fallback_pool != nullptr ? units_ok(pool->fallback_units) : pool->fallback_units == 0;
    bool refused = pool->kind >= KIND_END || !units_ok(pool->capacity) || !units_ok(pool->pickup);
    if (refused || !fallback_ok) {
        return refuse(check, MOTECH_WEAPON_FAULT_POOL, pool->id, MOTECH_ERR_CONTRACT);
    }
    if (check->pack > 0 && pool->kind == MOTECH_AMMO_POOL_SHARED &&
        count_users(check->roster, pool->id) < SHARED_USERS_MIN) {
        return refuse(check, MOTECH_WEAPON_FAULT_FEW_USERS, pool->id, MOTECH_ERR_CONTRACT);
    }
    return MOTECH_OK;
}

/** True when every number is finite, 0 or more and inside its range. */
static bool in_range(const MoTechWeapon *weapon) {
    const float numbers[] = {weapon->damage, weapon->range, weapon->radius, weapon->speed,
                             weapon->spread};
    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++) {
        if (!isfinite(numbers[i]) || numbers[i] < 0.0f) {
            return false;
        }
    }
    return weapon->spread <= SPREAD_MAX_RADIANS && weapon->interval_us > 0;
}

/** The numbers of a weapon that are above 0. */
static uint32_t numbers_of(const MoTechWeapon *weapon) {
    uint32_t has = weapon->range > 0.0f ? (uint32_t)NUMBER_RANGE : 0u;
    has |= weapon->radius > 0.0f ? (uint32_t)NUMBER_RADIUS : 0u;
    has |= weapon->speed > 0.0f ? (uint32_t)NUMBER_SPEED : 0u;
    has |= weapon->spread > 0.0f ? (uint32_t)NUMBER_SPREAD : 0u;
    has |= weapon->count > 0 ? (uint32_t)NUMBER_COUNT : 0u;
    return has;
}

/** True when the weapon has the numbers that its archetype reads and no other. */
static bool numbers_ok(const MoTechWeapon *weapon) {
    if (weapon->archetype == 0 || weapon->archetype >= ARCHETYPE_END || !in_range(weapon)) {
        return false;
    }
    const ArchetypeRule *rule = &ARCHETYPES[weapon->archetype];
    uint32_t has = numbers_of(weapon);
    return (has & rule->needs) == rule->needs && (has & ~(rule->needs | rule->may)) == 0;
}

/** Checks one weapon. The units that a use takes stay in the limit along every fallback. */
static int check_weapon(const Check *check, const MoTechWeapon *weapon) {
    if (motech_weapon_find(check->roster, weapon->id) != weapon) {
        return refuse(check, MOTECH_WEAPON_FAULT_TAKEN, weapon->id, MOTECH_ERR_EXISTS);
    }
    bool free_use = is_none(weapon->ammo_pool);
    const MoTechAmmoPool *pool = motech_ammo_pool_find(check->roster, weapon->ammo_pool);
    if (!free_use && pool == nullptr) {
        return refuse(check, MOTECH_WEAPON_FAULT_UNKNOWN_POOL, weapon->id, MOTECH_ERR_NOT_FOUND);
    }
    bool cost_ok = free_use ? weapon->ammo_cost == 0 : units_ok(weapon->ammo_cost);
    if (!cost_ok || !numbers_ok(weapon)) {
        return refuse(check, MOTECH_WEAPON_FAULT_WEAPON, weapon->id, MOTECH_ERR_CONTRACT);
    }
    uint64_t units = weapon->ammo_cost;
    while (pool != nullptr && pool->fallback_pool != nullptr) {
        pool = fall_back(check->roster, pool, &units);
    }
    if (units > MOTECH_AMMO_UNITS_MAX) {
        return refuse(check, MOTECH_WEAPON_FAULT_FALLBACK_CHAIN, weapon->id, MOTECH_ERR_CONTRACT);
    }
    return MOTECH_OK;
}

/** Checks every pool, then the chain of every pool. */
static int check_pools(Check *check) {
    const MoTechWeaponRoster *roster = check->roster;
    int rc = MOTECH_OK;
    for (check->pack = 0; check->pack < roster->pack_count; check->pack++) {
        const MoTechWeaponPack *pack = &roster->packs[check->pack];
        for (size_t i = 0; i < pack->ammo_pool_count; i++) {
            rc = check_pool(check, &pack->ammo_pools[i]);
            if (rc != MOTECH_OK) {
                return rc;
            }
        }
    }
    for (check->pack = 0; check->pack < roster->pack_count; check->pack++) {
        const MoTechWeaponPack *pack = &roster->packs[check->pack];
        for (size_t i = 0; i < pack->ammo_pool_count; i++) {
            rc = check_chain(check, &pack->ammo_pools[i]);
            if (rc != MOTECH_OK) {
                return rc;
            }
        }
    }
    return MOTECH_OK;
}

/** Checks every weapon. */
static int check_weapons(Check *check) {
    const MoTechWeaponRoster *roster = check->roster;
    for (check->pack = 0; check->pack < roster->pack_count; check->pack++) {
        const MoTechWeaponPack *pack = &roster->packs[check->pack];
        for (size_t i = 0; i < pack->weapon_count; i++) {
            int rc = check_weapon(check, &pack->weapons[i]);
            if (rc != MOTECH_OK) {
                return rc;
            }
        }
    }
    return MOTECH_OK;
}

int motech_weapon_roster_check(const MoTechWeaponRoster *roster, MoTechWeaponRefusal *refusal) {
    bool absent = roster == nullptr || refusal == nullptr || roster->pack_count == 0;
    if (absent || roster->packs == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    *refusal = (MoTechWeaponRefusal){.id = ""};
    Check check = {.roster = roster, .refusal = refusal};
    int rc = check_shape(&check);
    rc = rc == MOTECH_OK ? check_names(&check) : rc;
    rc = rc == MOTECH_OK ? check_pools(&check) : rc;
    return rc == MOTECH_OK ? check_weapons(&check) : rc;
}

/* ---- a match ---- */

/** True when a match gives out the pool. */
static bool offered(const MoTechAmmoOffer *offer, const char *pool) {
    for (size_t i = 0; i < offer->count; i++) {
        if (strcmp(offer->pools[i], pool) == 0) {
            return true;
        }
    }
    return false;
}

int motech_weapon_supply(const MoTechWeaponRoster *roster, const MoTechAmmoOffer *offer,
                         const MoTechWeapon *weapon, MoTechAmmoSupply *out) {
    bool absent = roster == nullptr || offer == nullptr || weapon == nullptr;
    if (absent || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (is_none(weapon->ammo_pool)) {
        *out = (MoTechAmmoSupply){0};
        return MOTECH_OK;
    }
    const MoTechAmmoPool *pool = motech_ammo_pool_find(roster, weapon->ammo_pool);
    if (pool == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    uint64_t units = weapon->ammo_cost;
    for (uint32_t steps = 0; pool != nullptr && steps < MOTECH_AMMO_POOLS_MAX; steps++) {
        if (offered(offer, pool->id)) {
            *out = (MoTechAmmoSupply){.pool = pool, .units = (uint32_t)units};
            return MOTECH_OK;
        }
        pool = fall_back(roster, pool, &units);
    }
    return MOTECH_ERR_UNSUPPORTED;
}
