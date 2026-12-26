# Weapons

One contract for the weapons and the ammo of every title and its mod packs.

`motech/weapon.h` groups weapons by ammo pools that are known by name. A pack may use the pools of the title or bring its own. MoTech checks the tables and answers what feeds a weapon. The title draws, moves and hits, and it counts the ammo of each seat.

## The Pack Schema

A pack states its weapons in one JSON file in its data folder. The loader of the title fills a `MoTechWeaponPack` from it. It refuses a member that it does not know, and it never fills in a number that is missing. MoTech itself reads no JSON here.

```json
{
  "schema": "motech.weapon/1",
  "ammo_pools": [
    { "id": "relics:star", "kind": "shared", "capacity": 3, "pickup": 1,
      "fallback_pool": "heavy", "fallback_units": 2 }
  ],
  "weapons": [
    { "id": "relics:blade", "ammo_pool": "none", "slot_group": "melee",
      "archetype": "melee_swing", "interval_us": 400000,
      "damage": 25, "range": 2, "radius": 1 },
    { "id": "relics:staff", "ammo_pool": "relics:star", "ammo_cost": 1,
      "archetype": "beam", "interval_us": 100000, "damage": 80, "range": 120 },
    { "id": "relics:cannon", "ammo_pool": "relics:star", "ammo_cost": 3,
      "archetype": "projectile", "interval_us": 1500000, "count": 1,
      "damage": 100, "range": 300, "radius": 8, "speed": 25 }
  ]
}
```

- `schema`, `weapons`, and `id`, `ammo_pool`, `archetype`, `interval_us` and `damage` of a weapon are required.
- `ammo_pools` may be absent when the pack brings no pool. A pool requires `id`, `kind`, `capacity` and `pickup`.
- A weapon with a pool requires `ammo_cost`. With the pool `none` it is absent.
- `slot_group` may be absent. The group is then the name of the ammo pool.
- `fallback_pool` and `fallback_units` stand together or are both absent.
- A number that the archetype does not read is absent, and its member in the table is 0.
- `motech_weapon_archetype_read` and `motech_ammo_pool_kind_read` read the words of `archetype` and `kind`.

## Names

A name has 1 to 63 lower case letters, digits, hyphens and underscores, with at most one colon between two of them. A mod puts its own name before the colon, so two mods never clash by accident. A second weapon or pool of one name is refused, also when a mod names one of the title.

The pool `none` is for a weapon without ammo. Its cost is 0.

## Archetypes

| Name | Needs | May have |
|---|---|---|
| `melee_swing` | range, radius | |
| `boomerang` | range, radius, speed | |
| `hitscan` | range, count | radius, spread |
| `projectile` | range, speed, count | radius, spread |
| `beam` | range | radius |

## Pools

- A `shared` pool feeds several weapons. A pool that a mod adds as shared needs at least two weapons of the whole roster, so no pickup lies there for a single weapon.
- A `power_pickup` pool belongs to a weapon on its own pedestal and may have one user.
- The pools of the title are not new, so this rule leaves them alone.

An arena may leave out a pool that a mod brings. `motech_weapon_supply` then follows the fallbacks to the first pool that the match offers. In the example one shot of the cannon costs 3 units of `relics:star`, or 6 of `heavy`. A match that offers no pool of the chain gets `MOTECH_ERR_UNSUPPORTED`, and the title leaves the weapon out.

## Loading

1. Fill pack 0 with the title and one pack for each mod in load order.
2. Call `motech_weapon_roster_check` once. On a refusal print the pack, the name and the fault, and do not start with this set of mods.
3. At the start of a match ask `motech_weapon_supply` for each weapon.
4. Group the selection by `motech_weapon_slot_group`.
