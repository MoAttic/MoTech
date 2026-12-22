[Up](Home)

# C23 Safety and Testing

MoTech is 100 percent pure ISO C23 with extensions disabled and zero third party dependencies (linking only `-lm`).

## Language and Warnings

- `CMAKE_C_STANDARD` is `23` and `CMAKE_C_EXTENSIONS` is `OFF`.
- Every target links `motech_flags` with `-Werror`:
  - `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow`
  - `-Wnull-dereference -Wformat=2 -Wvla -Wstrict-prototypes -Wmissing-prototypes`
  - `-Wmissing-declarations -Wredundant-decls -Wold-style-definition -Wundef`
  - `-Wdouble-promotion -Wswitch-enum -Wcast-qual -Wcast-align -Wbad-function-cast`
  - `-Wwrite-strings -Wstrict-overflow=5 -Wimplicit-fallthrough`
  - `-ftrivial-auto-var-init=zero -fstrict-flex-arrays=3`
  - GCC adds `-Wformat-truncation=2 -Wlogical-op`
- Warnings MUST be fixed in code. Warning suppressions are banned by `tools/guard.py`.

## Sanitizers and Static Analysis

- `MOTECH_SANITIZE=ON` enables ASan, UBSan, and LSan with `-fno-sanitize-recover=all`.
- `clang-tidy` enforces `bugprone-*`, `clang-analyzer-*`, `cert-*`, `portability-*`, `misc-redundant-expression`, `misc-unused-parameters`, `readability-braces-around-statements`, and `readability-const-return-type` as errors.
- `clang-format --dry-run --Werror` enforces formatting across `include/`, `src/`, and `tests/`.
- `python3 tools/guard.py --check` enforces the module DAG, banned C APIs, symbol prefixes, and 1:1 `docs/src/` and `docs/include/` parity.

## Test Contract

- Every module MUST have a unit test in `tests/`.
- Every test MUST be deterministic, touch zero network, use `tests/memfs.h` instead of disk, and finish within 100 ms.
- `tests/test_e2e.c` boots a fake GameMod with `tests/ref_physics.c` and runs `motech_conformance_run_all`.

## Build and Verify

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMOTECH_SANITIZE=ON
cmake --build build
ctest --test-dir build --output-on-failure
python3 tools/guard.py --check
```
