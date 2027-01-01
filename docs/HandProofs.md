# Hand proofs

These proofs need a real program: a compiler, CMake, Git or a shell script. A mocked unit test cannot prove them, so **no build proves them**. Run the one that matches your change, from the repository root, and report its result with the change.

## Compile time safety checks

Run after a change of `cmake/MoTechSafety.cmake`, `include/motech/safety.h` or the Clang pin.

Take the flags of one `.c` file from `compile_commands.json` of a Clang 23 build. Compile `tests/safety_proof.c` with `-fsyntax-only -I include -DPROOF_CASE=<n>` once for each case.

| Case | Expected |
| --- | --- |
| 0 | compiles |
| 1 and 2 | refused by `-Wlifetime-safety` |
| 3 | refused by `-Wnullable-to-nonnull-conversion` |
| 4 and 5 | refused by `-Wthread-safety` |

## Light shader

Run after a change of `src/render/light_surface.glsl` or `src/render/combiner.glsl`.

Run `sh ci/draw pictures <folder>` before and after the change and compare the pictures with `draw_bench compare`. Then run `sh ci/draw gate <malioc>`. It names each case and each shader that is over its limit. `malioc` is the offline compiler of Arm Performance Studio.

Compile the body with `glslangValidator` as GLSL ES 3.00 and as GLSL 450 for SPIR-V, with 1, 4 and 9 shadow taps and with highlights on and off. The host shader declares the samplers `light_rows`, `tile_rows` and `atlas` and the functions the body calls. All twelve compile.

## Shared source cache

Run after a change of `cmake/shared_source.cmake`.

Call `motech_shared_source` from `cmake -P` against a local repository of three commits that Git reaches under an `https` address through `url.<folder>.insteadOf`.

- A full commit id fetches that commit alone, without history, into `<folder>/<name>-<commit>`.
- A tag, a local path and no named folder give no shared source.
- A commit that does not exist stops the configure and leaves no folder behind.
- A second call works with the origin gone. With `FETCHCONTENT_FULLY_DISCONNECTED` nothing new is fetched.

## Processor time gate

Run after a change of `ci/unit-duration-gate.sh`. Set `CTEST` and `METER` to scripts that answer in its place.

- It passes a test of 100 ms and fails one of 101 ms after three runs. One run within the limit in three passes.
- A run that ends with the line `test budget of <budget> exceeded` counts as over. Two such runs and one within the limit pass. Three such runs fail.
- Such a run fails at once when a check failed before it, or when the exceptions file names the test.
- Wall time alone only prints a hint.
- A failing test, a run without a result and a build with no test fail.
- The exceptions file fails on a name that is within the limit, is no test or stands twice.

## Workflow renderer

Run after a change of `ci/render`. On a small copy of the repository, `--check` refuses a package that a block only names in a comment, a folded command that installs an unlisted package and a link among the workflows. It does so with `CDPATH` set too. A failing `sha256sum` or `find` fails the run.

## Clang tidy script

Run after a change of `cmake/motech_tidy.sh`. Run it over a small Git repository with a script in place of clang-tidy.

- `full` checks every file but `*_win32` and passes once the baseline holds the findings.
- `fast` checks the edited files only. `changed` also checks each file that includes a changed header, and refuses an empty base.
- `CLANG_TIDY_LAUNCHER` may skip a file, and its count is reported.
- A clang-tidy that fails on a file fails the run.

## Real sockets of the Network plugin

Run after a change of `plugins/netudp/src/socket_posix.c` or `socket_win32.c`. The unit tests replace these files. Build a game that hosts and joins on two machines of one LAN. Join over IPv4 and over IPv6, and find the host with a LAN search.

## Real HTTPS of the achievement observer plugin

Run after a change of `plugins/retroachievements/src/http_curl.c` or `http_winhttp.c`. The unit tests fill the HTTPS table themselves. Build the plugin alone and run `motech_retroachievements_https_proof` with an `https` address that answers. It prints the HTTP status and the size of the answer. It then cancels and prints that a later request is refused. An `http` address must fail.
