[Up](Home)

# Clean Code Rules

One parse of every file under `clean_dirs` feeds a registry of rules. A new rule is one judge and one registry entry. The guard itself is described in [Guardrails](Guardrails).

## Rules of the Clean Folders

- `clean.function-size`: at most 60 lines and 40 statements.
- `clean.function-complexity`: cyclomatic complexity at most 15 and nesting at most 4.
- `clean.cognitive-complexity`: at most 15.
- `clean.parameters`: at most 5.
- `clean.undocumented`: a `/** */` docblock on every function and every `struct`, `union`, or `enum` definition. A header prototype's counts.
- `clean.doc-signature`: the first sentence has at least 3 words, never restates the name, and every `@param` names a real parameter.
- `clean.repeated-literal`: a string of 4 or more characters repeats at most twice per file.
- `clean.magic-number`: a number other than 0, 1, 2, their float forms and 0.5 lives in a named `constexpr`, file scope `const`, or `enum`.
- `clean.env-forbidden`: the process environment is read only in the `env_allow` folders.
- `clean.commented-code`: no disabled code in comments.
- `clean.ternary`: at most 1 ternary in one statement, so none is stacked or nested. A `#define` line is a statement of its own.
- `clean.boolean-chain` (warning): at most 2 `&&` or 2 `||` in one expression, and never both, parentheses included. Name a `bool` for each part. Each argument of a call is its own expression.

## Warnings

A warning rule prints its findings and fails nothing. It takes no baseline line. `clean.boolean-chain` warns while old code is cleaned in waves, and then it fails like the other rules.

## Rules that Also Read `suppress_dirs`

These read the clean folders and `suppress_dirs`, tests included.

- `clean.no-void-error-discard`: no `(void)` or `static_cast<void>` on a C library call that reports an error or a cut. A cast in between, such as `(int)` or `static_cast<size_t>`, changes nothing.
- `clean.no-local-extern`: no `extern` function prototype in a `.c` or `.cpp` file. A header declares it.
- `clean.no-bare-long`: no `long` or `unsigned long`, whose width differs between LP64 and LLP64. Use `int32_t`, `int64_t`, `uint32_t`, `uint64_t`, `intptr_t`, `uintptr_t`, `size_t`, or `ptrdiff_t`. `long long` and `long double` pass.
- `clean.no-pointer-punning`: no `*(Type *)&value` or the `reinterpret_cast` form of it. Copy with `memcpy`. It also reads every CMake file and bans `-fno-strict-aliasing`.
- `safety.unchecked-allocation`: a pointer from `malloc`, `calloc`, `realloc`, `reallocarray`, `aligned_alloc`, `strdup` or `strndup` is tested, or returned, before anything uses it.

## Baseline

Debt that predates a rule sits in `tools/guard_clean.baseline` as `rule path count`. The baseline only shrinks: a group that grows fails, and a line above the real count fails until it is lowered. Rules that start with `tidy.` hold findings of clang-tidy in the same file, such as `tidy.bugprone-branch-clone src/a.c 2`.
