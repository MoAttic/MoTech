[Up](Home)

# Dead Code of a Build and a Run

A library that only a test or a benchmark links is code that no player runs. The reachability lint refuses it at configure and test time. A coverage build then shows what a real run never called. See [Guardrails](Guardrails).

## Build Graph Reachability

- `motech_enable_reach_lint(CONFIG <file>)` in `cmake/MoTechReach.cmake` registers CTest `motech_guard_reach`. The configure writes the link graph of the build, and `motech_guard --reach <graph> <config>` judges it. Nothing more is compiled. A game calls it beside `motech_enable_guardrails`.
- `reach_ship` names the targets that ship, such as the program of a game. It has no default.
- `reach_allow` names the libraries that stand alone on purpose, such as a test host or a tool. An allowed library that a shipping target links is `reach.stale-allow`.
- `reach.unshipped-library` is a library that no shipping target links, directly or through other targets. `reach.unknown-ship` is a `reach_ship` name that the build does not have.
- It judges the libraries of the folder that calls it. It does not judge those of a fetched MoTech or of a folder in `skip_dirs`.

## Coverage of a Real Run

The coverage build is off by default, so release and CI builds carry no flag of it.

- `cmake --preset coverage` and `cmake --build --preset coverage` build MoTech with Clang 23, `RelWithDebInfo`, `-fprofile-instr-generate` and `-fcoverage-mapping`.
- A game includes `cmake/MoTechCoverage.cmake` before its first target and before it adds MoTech, then configures with `-DMOTECH_COVERAGE=ON` and Clang 23.
- Run the program with `LLVM_PROFILE_FILE=<folder>/%p.profraw` and leave it through `exit` or a return from `main`.
- `sh cmake/motech_coverage_report.sh <folder> <report> <program>` writes `summary.txt` and `unexecuted.txt`, one line for each function that no run called.
