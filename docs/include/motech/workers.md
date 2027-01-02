<!-- motech:generated, do not edit by hand -->
[Prev](viewport_cover.md) | [Up](../../Home.md) | [Next](../../src/animation/animation.md)

# workers

The worker contract: threads that a host lends to the engine. The engine starts no thread itself. A module that takes workers MUST give the same result on every number of them.

- Module: `contracts`
- Header: `include/motech/workers.h`

## Types

- `MoTechWork`: Does the part with this number.
- `MoTechWorkers`: run calls work with context once for each part from 0 to parts - 1 and returns after the last call has ended. threads tells how many calls may run at once.

---

## Related

- Module: `contracts`
- Uses:
  - [plugin](../../src/core/plugin.md)
- Used By:
  - [gpu](../../src/gpu/gpu.md)
