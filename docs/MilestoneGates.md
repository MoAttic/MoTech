[Up](Home)

# Milestone Gates

`motech_guard` checks the first two clean code milestones of a port: the seedable random seam, then the one timing module. A port selects them in its own guard config. The engine config selects neither.

- `checks = milestone.rng` MUST fail while the seedable random seam is open.
- `checks = milestone.timing` MUST fail while either gate is open, so it runs the random seam gate too.
- `checks = milestone` selects both.

## Config Keys

Every key of a selected gate is required. No key has a default. `rng_generator` and `timing_pacers` take several words.

```
checks = milestone.timing
milestone_dirs = src
rng_owner = src/game_rng.c
rng_seed = game_rng_seed
rng_generator = rand srand
rng_test = tests/test_game_rng.c
timing_owner = src/sys_time.c
timing_pacers = SDL_Delay SDL_GL_SetSwapInterval
timing_menu = src/menu.c
timing_gameplay = src/play.c
timing_test = tests/test_sys_time.c
```

The guard reads the C files of `milestone_dirs`, and the C++ files too under `profile = cpp`. The two declared tests are not game code. The port MUST list every generator and pacing symbol of its own. A symbol left out is not checked.

A use is a name in code. A comment, a string, a definition and a prototype are not uses.

## The Random Seam Gate

- `milestone.stray`: only `rng_owner` uses a `rng_generator` symbol.
- `milestone.entry`: the owner defines the public function `rng_seed`.
- `milestone.unreached`: game code outside the owner calls it.
- `milestone.untested`: `rng_test` calls it, so a problem spot reruns from a known state.

## The Timing Module Gate

- `milestone.stray`: only `timing_owner` uses a `timing_pacers` symbol: every wait, frame cap and swap interval.
- `milestone.unreached`: `timing_menu` and `timing_gameplay` each call a public function of the owner.
- `milestone.untested`: `timing_test` calls a public function of the owner.

Both gates also report `milestone.owner` for an owner outside `milestone_dirs` and `milestone.sources` for a folder with no source file.

The gates read code and run nothing. The port's own test run MUST prove that both test files pass.
