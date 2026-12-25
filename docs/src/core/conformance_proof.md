<!-- motech:generated, do not edit by hand -->
[Prev](conformance_physics.md) | [Up](../../Home.md) | [Next](conformance_proof_game.md)

# conformance_proof

The determinism proof. It runs a GameMod several times, compares the state hash after every tick and names the first tick and the part that differ. A GameMod MUST pass motech_conformance_proof in its own CI on every platform it ships on.

- Module: `conformance`
- Header: `include/motech/conformance_proof.h`
- Source: `src/core/conformance_proof.c`

## Types

- `MoTechConformanceProof`: Sets the length, the depth of each rollback, the thread count of the last passes and the callbacks. open creates an engine with every plugin and the GameMod registered, and a physics world that will step on `threads` threads. inputs writes the inputs of a tick and returns their count.
- `MoTechProofResult`: Holds the hash after the last tick. After a failure it names the pass, the first tick that differs and the part that differs.
- `MoTechReferenceProof`: Names a Physics table, an Animation table or both, and the shape of the proof.

## Functions

- `motech_conformance_proof`: Runs the GameMod twice from the seed, then with a wrong guess, a rollback and two reruns in every `back` ticks, then from a state that another engine saved, then straight and with rollbacks on `threads` threads. Every tick of every pass gives the hash of the first pass.
- `motech_conformance_determinism`: Runs some ticks twice from one saved state, checks that a render and a pause change nothing and that a step runs one tick.
- `motech_conformance_reference_proof`: The game creates and removes bodies and ragdolls, changes their mask and matter, drives joints, samples a clip and takes keys, commands and cvars as inputs.

---

## Related

- Module: `conformance`
- Uses:
  - [animation](../animation/animation.md)
  - [conformance](conformance.md)
  - [engine](engine.md)
  - [state](state.md)
  - [text](text.md)
  - [tick](tick.md)
  - [physics](../physics/physics.md)
- Used By:
  - [conformance](conformance.md)
  - [conformance_proof_game](conformance_proof_game.md)
