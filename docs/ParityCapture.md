[Up](ParityAndPhases)

# Parity Capture

This page is the capture contract behind [ParityAndPhases](ParityAndPhases). The harness and its fixtures belong to the port. MoTech supplies the seed, the tick count and the conformance checks.

## Tick triggered stills

A wall clock sleep is not a capture trigger. Two builds load content at different speeds, so the same sleep lands on different ticks and the cameras stop at different points of one path.

- The harness takes a comma separated list of whole numbers, such as `0,90,450`. Each one is an offset in simulation ticks from the scenario start.
- The scenario start is the start of the match or of the camera flyover, right after `rng_reset` and before its first tick. Offset 0 is that state and offset N is the state after N ticks. Loading time never counts.
- Offsets are integers from 0 up, in rising order with no repeats. The harness MUST refuse any other list before the run starts.
- The harness writes one PNG on the exact tick of each offset. Both builds use the same list.
- A trigger MUST NOT read a clock, sleep, count rendered frames or wait for a loading screen to pass.
- The still shows the state of the target tick alone, with no blend between two ticks.

On MoTech the harness stores `motech_engine_tick_count` at the scenario start and compares the difference with the next offset. One `motech_engine_advance` call can run several ticks before its single render, so the harness advances by one fixed step at a time while stills are due. A count that passes an offset with no still written fails the run. The harness never saves a later frame in its place.

Offsets compare only when both builds step at the same exact rate. When the baseline steps at another rate, set the native simulation to the rate of the baseline for the capture.

The result does not depend on disk speed, GPU load or display refresh. A pair that still shows two camera poses is a determinism defect. Fix the cause and never adjust the offset of one side.

## Harness only boundary

A release binary holds zero capture code: no screenshot or video writer, no tick trigger list, no capture command, cvar or environment variable.

- Capture code lives in the parity harness, which is its own build target, or in an external test tool.
- The release target MUST NOT compile or link a capture source. A runtime switch that is off by default does not meet this rule.
- The baseline gets the smallest patch that can capture. That patch changes no gameplay, drawing or timing and never ships.
- Each port checks its release binary for the capture symbols and strings of its harness. One match fails the release.

## Seeded save fixtures

The seed fixes chance. A save fixture fixes progress, so badges, statistics, unlocked characters and records match on every menu.

| Original console | Fixture | Holds |
| --- | --- | --- |
| N64 | Controller Pak image | Profiles, badges, trial progress |
| PS2 | Memory Card image | Unlocks, challenges, arcade records |

- Both builds start from the same fixture bytes. Record the SHA-256 of the fixture with the evidence.
- Each run gets a fresh copy, so a save made in one run never reaches the next one.
- A missing, damaged or unreadable fixture stops the run. The harness never falls back to an empty save.
- A fixture holds invented profiles only and never the save of a real player.

Save data and host config are separate stores. The fixture never holds graphics, audio, window or input settings. `config.cfg` and a `settings.json` of the game never hold progress. Loading a fixture MUST leave the host config unchanged, and a change of the host config MUST leave the save unchanged. The seed stays in the host config or the harness, never in the fixture.

## Frozen baseline

Capture the baseline once, check it, then freeze it. Every later cycle records the native side only.

1. Record every menu, still and clip of the baseline in fullscreen at one standard size.
2. Store the files with the seed, the tick offsets, the fixture hash and the build of the baseline.
3. Run the harness with `KEEP_REF=1`. It reuses the frozen files and MUST NOT start the baseline or write to its files.
4. Capture only the scenes that a native change affects, and publish each pair as soon as it is complete.

`KEEP_REF=1` is a setting of the harness, not of MoTech or the game. The harness stops when a frozen file is missing or when the seed, offsets or fixture differ from the stored ones. Record a new baseline only when one of those inputs changes or a frozen file is proven wrong.

## Dual detail sweeps

A model or texture can be right in one detail mode and wrong in another. Sweep both high and low detail, and any other mode the baseline exposes, such as the original models.

- Weapons: capture every weapon in every detail mode, held in view and at the same tick of its idle and firing animation.
- Assets: capture every character, prop, pickup and arena surface that has more than one detail level or texture variation.
- Select the mode explicitly on both sides. Distance or load MUST NOT choose it during a sweep.
- Name each still by asset, mode and tick offset. The harness counts the stills against assets times modes and fails on a gap.

## Size and rate matrix

These cases run on the native build only. The frozen baseline is never judged on size or aspect.

- 984 Hz proves many renders per tick, with no extra ticks and a valid alpha.
- 37 Hz proves fewer renders than ticks, with no simulation time lost inside the step cap.
- 20000x10984 proves the largest supported surface, with no overflow.
- 1337x777 proves an odd wide size with no friendly ratio.
- 419x1999 proves a narrow portrait size, with the layout inside the safe zone.

Run each rate as a display refresh against the fixed rate of the game. `motech_conformance_timing` and `motech_conformance_viewport` prove the engine math on derived rates and sizes. Each port adds the five named cases for its own bridge, HUD and menus. `motech_guard` rejects bare rate and resolution numbers in the code. See [GameModConformance](GameModConformance).

## PS2 field pacing budgets

A PS2 game steps on display fields. Use the exact rate: 60000 ticks in 1001 seconds for 59.94 Hz video and 50 ticks a second for 50 Hz video.

- The field period is 16.68 ms at 59.94 Hz and 20.00 ms at 50 Hz.
- The p99 of the field interval is at most 1.2 periods. That is 20.02 ms at 59.94 Hz and 24.00 ms at 50 Hz.
- The p99 of the GPU time is under 4 ms at both rates.
- No catch up burst happens at either rate.

- Measure over 1800 consecutive fields, with the frame times taken from the harness.
- A burst is two or more fields stepped before one present. One burst fails the run.
- The sum of guest work, drawing and present on one thread MUST fit in one field. Move drawing to the GPU and off the simulation thread when it does not.
- A pacing fix MUST keep the replay exact: the same seed and inputs give the same state on every tick.

Pacing is the one place where the harness reads a clock. It measures time there and never triggers a still.
