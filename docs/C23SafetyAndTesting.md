# C23 Safety and Testing

MoTech is pure ISO C23. Extensions are off. The Jolt plugin is the only C++ in the tree.

## Language

- `CMAKE_C_STANDARD` is 23.
- `CMAKE_C_EXTENSIONS` is OFF.
- Code MUST NOT use compiler extensions.
- Code MUST NOT use variable length arrays.

## Warnings

Every target links `motech_flags`. The flags include:

- `-Wall -Wextra -Wpedantic -Werror`
- `-Wconversion -Wsign-conversion -Wshadow`
- `-Wnull-dereference -Wformat=2 -Wvla`
- `-Wstrict-prototypes -Wmissing-prototypes`
- `-Wcast-qual -Wwrite-strings`
- `-ftrivial-auto-var-init=zero -fstrict-flex-arrays=3`
- `-Wformat-truncation=2` on GCC

A warning MUST be fixed. A warning MUST NOT be silenced by a flag.

## Build and test

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## Sanitizers

- `MOTECH_SANITIZE=ON` adds ASan, UBSan and LSan.
- Sanitizer errors MUST abort. `-fno-sanitize-recover=all` is set.
- CI runs the suite under sanitizers with Clang.

## Lint

- CI runs `clang-tidy` with bugprone, clang-analyzer and cert checks.
- Lint runs over `src` and `tests`.
- Lint findings MUST be fixed.

## Test rules

- Every module MUST have a unit test in `tests/`.
- The end to end test boots a fake GameMod.
- Each test MUST finish in 100 ms.
- Tests MUST be deterministic.
- Tests MUST NOT touch the network.
- Tests use `tests/memfs.h` for file access instead of the disk.
- `tests/ref_physics.c` is the deterministic reference physics plugin.

## CI jobs

- Clang with sanitizers.
- `clang-tidy`.
- GCC 14 build and test.
- Every job builds with `-Werror`.
