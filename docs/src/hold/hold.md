<!-- motech:generated, do not edit by hand -->
[Prev](cache.md) | [Up](../../Home.md) | [Next](map.md)

# hold

Who holds the registrations of a registry that counts them, such as one of textures, and so when each entry is let go. Both holders keep exactly one registration for each thing they know and give it back through the release of the host. No holder locks, so a host that shares one between threads serialises the calls.

- Module: `hold`
- Header: `include/motech/hold.h`
- Source: `src/hold/hold.c`

## Types

- `MoTechHoldRelease`: Ends one registration of the entry the id names.
- `MoTechHoldHost`: Names the release and the value it is handed.
- `MoTechHoldKeys`: Finds an entry by its key and by its id in constant time, whatever it holds.
- `MoTechHoldKeysStats`: Counts the keys and the places of both tables.
- `MoTechHoldCache`: Keeps one registration for each and lets the least recently drawn go first, once those that the last frame did not draw take more bytes than the budget.
- `MoTechHoldCacheStats`: Counts the entries, their bytes, the bytes the open frame drew and the places of the table of ids.

## Functions

- `motech_hold_keys_create`: Copies the host.
- `motech_hold_keys_destroy`: Releases each held entry once.
- `motech_hold_keys_use`: Writes the id and counts the use.
- `motech_hold_keys_add`: Writes the id of the key: the one it names already when it is known, and then the registration is given back.
- `motech_hold_keys_done`: After the last use of a key its registration is given back and the key is forgotten.
- `motech_hold_keys_forget`: Forgets every name.
- `motech_hold_keys_forfeit`: Empties the keys.
- `motech_hold_keys_stats`: Returns the counts.
- `motech_hold_cache_create`: Copies the host.
- `motech_hold_cache_destroy`: Releases each held entry once.
- `motech_hold_cache_draw`: Keeps one registration for the id and gives any further one back.
- `motech_hold_cache_note`: A later find of the same source and shape answers the id.
- `motech_hold_cache_find`: Writes the id noted for the source and shape.
- `motech_hold_cache_unnote`: Later finds answer MOTECH_ERR_NOT_FOUND.
- `motech_hold_cache_next`: Forgets the noted sources and gives back the least recently drawn entries that the closed frame did not draw, until those that stay of them take at most budget bytes.
- `motech_hold_cache_forfeit`: Empties the cache.
- `motech_hold_cache_stats`: Returns the counts.

---

## Related

- Module: `hold`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [cache](cache.md)
