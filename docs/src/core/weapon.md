<!-- motech:generated, do not edit by hand -->
[Prev](tick.md) | [Up](../../Home.md) | [Next](../cursor/cursor.md)

# weapon

The weapons and ammo pools of a title and of its mod packs. A pool is known by its name, so a pack may bring a pool that the title never heard of. The names and tables of a roster MUST outlive every use of it.

- Module: `weapon`
- Header: `include/motech/weapon.h`
- Source: `src/core/weapon.c`

## Types

- `MoTechAmmoPoolKind`: A shared pool feeds several weapons. A power pickup comes with one weapon on its own pedestal.
- `MoTechWeaponArchetype`: Tells the title which of its weapon routines runs, with the numbers of the weapon.
- `MoTechAmmoPool`: States what a seat can hold and which pool stands in where this one is not offered.
- `MoTechWeapon`: Holds the numbers of its archetype. Lengths are in units of the title.
- `MoTechWeaponPack`: Mirrors one file of the pack schema.
- `MoTechWeaponRoster`: Pack 0 is the title itself and every later one is a mod.
- `MoTechWeaponFault`: Names the rule that the first bad entry breaks.
- `MoTechWeaponRefusal`: Lets a loader print the pack and the name.
- `MoTechAmmoOffer`: Lists names, since an arena may leave out a pool that a pack brings.
- `MoTechAmmoSupply`: Names the pool to draw from and the units that one use takes from it.

## Functions

- `motech_weapon_roster_check`: Returns MOTECH_OK, or writes the first refusal. The status is MOTECH_ERR_VERSION for another schema, MOTECH_ERR_FULL for a limit, MOTECH_ERR_EXISTS for a taken name, MOTECH_ERR_NOT_FOUND for an unknown pool and MOTECH_ERR_CONTRACT for any other fault.
- `motech_weapon_find`: Returns the weapon of the name, or nullptr.
- `motech_ammo_pool_find`: Returns the pool of the name, or nullptr, also for MOTECH_AMMO_NONE.
- `motech_weapon_slot_group`: Returns slot_group, or ammo_pool when the weapon names no group.
- `motech_weapon_supply`: Takes the pool of the weapon when the match offers it, else the first offered pool along its fallbacks, with ammo_cost times the fallback_units on the way. Returns MOTECH_ERR_NOT_FOUND for a pool that the roster lacks and MOTECH_ERR_UNSUPPORTED when the match offers none of them.
- `motech_weapon_archetype_read`: Writes the archetype of melee_swing, boomerang, hitscan, projectile or beam. Returns MOTECH_ERR_NOT_FOUND for any other text.
- `motech_ammo_pool_kind_read`: Writes the kind of shared or power_pickup. Returns MOTECH_ERR_NOT_FOUND for any other text.

---

## Related

- Module: `weapon`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By: none
