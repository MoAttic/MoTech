[Up](Home)

# C23 Safety and Testing

MoTech is 100 percent pure ISO C23 with extensions disabled and zero third party dependencies (linking only `-lm`). No scripting language is part of the build, the tests, or CI. A `.gitattributes` file marks every `.c` and `.h` file as C so no host classifies a header as another language.

## Language and Warnings

- `CMAKE_C_STANDARD` is `23` and `CMAKE_C_EXTENSIONS` is `OFF`.
- Every header is pure C23 and holds no C++ guard. C++ code MUST include the headers inside an `extern "C"` block, after its standard headers.
- `cmake/MoTechSafety.cmake` is the one lint profile. A game calls `motech_lint_profile` and names no flag of its own:
  - `TARGET <target> TIER 0` puts the warnings with `-Werror`, the safety checks and the bounds traps into every compile.
  - `TIER 2 CONFIG <guard config> DIRS <folders>` adds the clang-tidy targets. Tier 1 is `motech_guard` and tier 3 is CI.
- Clang 23 adds `-Wlifetime-safety`, `-Wthread-safety` and `-Wnullable-to-nonnull-conversion`. Another Clang stops the configure, since the lifetime flags of C change between versions.
- Android builds with the Clang of its NDK, version 21 or newer. It keeps the warnings, the null, borrow and lock marks and the bounds traps. It lacks the lifetime checks and the marks in C that name another field, the count and guarded field marks. Clang 23 holds the same files to those.
- WebAssembly builds with emsdk 7.0.5, whose Clang 24 is the one Emscripten compiler the profile takes. It keeps and lacks what Android does. The `wasm` preset reads the `EMSDK` variable, builds every library and test without `motech_guard`, and `ctest --preset wasm` runs the tests under node. Emscripten answers the CPU clocks of C with wall time, so there the budget of a test reads the thread CPU time of node.
- C++ files leave out `-Wlifetime-safety-invalidation`, which takes a changed container for a dead one, and `-Wstrict-overflow`, which fires inside the standard headers of GCC. C keeps both.
- `-Wconditional-uninitialized` is off for its false alarms, and `-Wunsafe-buffer-usage` because it reports style.
- On Windows the C runtime holds the math library, so nothing links `-lm`. MinGW-w64 GCC 14 or newer builds the engine with `-DMOTECH_BUILD_GUARD=OFF`, since the guard runs on POSIX systems only.
- Warnings MUST be fixed in code. Warning suppressions are banned by `motech_guard`.

## Safety Marks and Bounds Traps

- `motech/safety.h` holds the marks and is the one file with compiler attributes. The profile turns them on. Without it they are empty, so no mark changes an ABI.
- `MOTECH_COUNTED_BY` and `MOTECH_SIZED_BY` name the field that counts what is behind a pointer. `MOTECH_NULLABLE` and `MOTECH_NONNULL` wrap a pointer type. `MOTECH_BORROWED` ties a result to an argument. The lock marks name the lock of a field.
- A bad index stops the program, in player builds too. Clang traps arrays, marked pointers and memory of a known size. GCC traps arrays of a fixed size. A sanitizer build reports instead.
- C++ containers such as `std::vector` check their index and stop the program too, by `_GLIBCXX_ASSERTIONS` or the fast hardening mode of libc++. The engines that the `jolt` and `ozz` plugins fetch build without the profile.
- `motech_lint_trap_proof(<target>)` adds a test that compiles `tests/trap_proof.cpp` with the flags of a C++ target and shows that a bad index stops it. MoTech runs it on the profile and on both C++ plugins.
- `test_safety_trap` reads past the end of real arrays and catches the trap. Sanitizer, Android and WebAssembly builds do not run it. `tests/safety_proof.c` plants one bug for each compile check, and a person compiles it by hand, see [Hand proofs](HandProofs.md).

## Float Determinism

`motech_rng` MUST give the same float bits on every platform.

- It compiles privately with `-ffp-contract=off`, or `/fp:precise` with the Microsoft compiler, so no multiply and add are fused.
- On 32 bit x86 every target uses `-msse2 -mfpmath=sse` through `motech_flags`. The x87 extended registers would change float results, and GCC refuses inexact `constexpr` float constants under them.
- Its source asserts `FLT_EVAL_METHOD == 0` and stops the build with `#error` under `__FAST_MATH__`.

## Sanitizers and Static Analysis

- The `sanitize` preset of `CMakePresets.json` enables ASan, UBSan, and LSan with `-fno-sanitize-recover=all`. The guard and its unit tests run under it like every other target.
- `motech_tidy_fast` checks the files edited since the last commit without the analyzer. `motech_tidy_changed` adds the analyzer over the files changed since `MOTECH_TIDY_BASE`. `motech_tidy_full` checks everything and runs in CI. The findings share the baseline of the guard, which is empty here.
- `clang-tidy` enforces `bugprone-*`, `clang-analyzer-*`, `cert-*`, `portability-*`, `misc-redundant-expression`, `misc-unused-parameters`, `readability-braces-around-statements`, and `readability-const-return-type` as errors over the `.c` files of `src/`, `tests/`, and `tools/` except `*_win32.c`. `.clang-tidy` excludes two checks and says why.
- `clang-format --dry-run --Werror` enforces formatting across `include/`, `src/`, `tests/`, `tools/`, and `plugins/` outside `vendor/`.
- `motech_guard` enforces the module DAG, banned C APIs, symbol prefixes, the clean code rules, public hygiene, and 1:1 `docs/src/` and `docs/include/` parity. See [Guardrails](Guardrails).

## Test Contract

- Every module MUST have a unit test in `tests/`. The guard has its own unit tests in `tools/guard/tests/`.
- Every test MUST be deterministic, touch zero network, use `tests/memfs.h` or an in memory tree instead of disk, and stay within 100 ms of CPU time. Only tests that prove real file system behavior, such as `test_fs` and `test_guard_host`, touch disk. `sh ci/unit-duration-gate.sh <build dir> [exceptions file]` runs each unit test alone and fails one whose whole program takes over 100 ms of CPU time in three runs. A run that stops itself at its own CPU budget counts as over. Wall time is only a hint, and CTest ends a unit test that hangs after `10` seconds. A repository that fetches MoTech runs the same script. Its exceptions file names pre-existing slow tests, one a line, and only shrinks: a name that is no longer a test or no longer slow fails the gate. The proof that runs whole matches (label `proof`) and the `motech_guard` entry (label `guard`) have longer bounds of their own.
- `tests/fake_game.h` holds a fake GameMod on `tests/ref_physics.c`. `tests/test_e2e.c` plays it, `tests/test_e2e_conformance.c` runs `motech_conformance_run_all` on it and `tests/test_e2e_rates.c` runs it at odd rates.
- `tests/test_host.h` holds the CPU limit, the scratch folder and the links of the tests. CMake builds `host_posix.c` or `host_win32.c` for it.
- The CTest entry `motech_guard` runs the real guard binary against `tools/motech_guard.cfg`, beside the mocked unit tests.
- A fetching repository links `motech_testing`, also with `MOTECH_BUILD_TESTS` off. Its `tests/harness/param.h` sweeps sizes, rates or both from tables of the caller and refuses a bad table before any case. Its `tests/harness/mock.h` is a strict scripted mock that allocates nothing and latches on the first fault. `tiny.h` there benchmarks a game's scene, `tiny_clock.h` fakes its clocks and `pixels.h` reads pictures. `motech_tiny_host` has Linux clocks. Tests sit beside.

## Build and Verify

```sh
cmake --preset sanitize
cmake --build --preset sanitize
ctest --preset sanitize
```

`ci/build` builds with GCC 14, runs the guard and checks the generated docs. Then it runs the CPU time gate over `build/ci` and the same sanitized build and every test in `build/sanitize`. That takes Clang 23 when its sanitizer runtime works and GCC 14 otherwise. With neither runtime its last line says that no sanitizer ran. It runs no fuzz program. That unit test class runs on demand, see [Fuzzing](Fuzzing). `JOBS` sets the width, 2 when unset.
A game repository that fetches MoTech registers the guard on its own tracked config with `motech_enable_guardrails(CONFIG <file>)`.
