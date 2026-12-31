[Up](Home)

# Clean Code Rules

One parse of every file under `clean_dirs` feeds a registry of rules. A new rule is one judge and one registry entry. The guard itself is described in [Guardrails](Guardrails).

## Rules of the Clean Folders

- `clean.function-size`: at most 60 lines and 40 statements.
- `clean.function-complexity`: cyclomatic complexity at most the `max_complexity` of the config. Each `if`, loop, `case`, `?`, `&&` and `||` adds 1 to a start of 1.
- `clean.nesting`: blocks nest at most 4 deep.
- `clean.duplicate-code`: no block of `duplicate_min_tokens` or more tokens stands in two places of the clean folders. See [Duplicate Code](#duplicate-code).
- `clean.cognitive-complexity`: at most 15.
- `clean.parameters`: at most 5.
- `clean.undocumented`: a `/** */` docblock on every function and every `struct`, `union`, or `enum` definition. A header prototype's counts.
- `clean.doc-signature`: the first sentence has at least 3 words, never restates the name, and every `@param` names a real parameter.
- `clean.repeated-literal`: a string of 4 or more characters repeats at most twice per file.
- `clean.magic-number`: a number other than 0, 1, 2, their float forms and 0.5 lives in a named `constexpr`, file scope `const`, or `enum`.
- `clean.env-forbidden`: the process environment is read only in the `env_allow` folders.
- `clean.commented-code`: no disabled code in comments.
- `clean.ternary`: at most 1 ternary in one statement, so none is stacked or nested. A `#define` line is a statement of its own.
- `clean.boolean-chain`: at most 2 `&&` or 2 `||` in one expression, and never both, parentheses included. Name a `bool` for each part. Each argument of a call is its own expression.

## Duplicate Code

The rule compares the function bodies of every file under `clean_dirs`, tests left out. A block starts and ends at whole statements.

- A copy matches after a rename of its variables and types one for one, and after a change of its numbers and texts.
- Called functions, members, keywords and upper case constants must be the same.
- Statements of one form count once toward the limit, so a long list of like calls or assignments is no copy.
- File scope tables, declarations, comments and preprocessor lines are not read.
- Both places are findings, and the message of each names the other.

A config that runs either rule must set its limit. There is no default. `max_complexity` is at least 1 and `duplicate_min_tokens` at least 20.

## Rules that Also Read `suppress_dirs`

These read the clean folders and `suppress_dirs`, tests included.

- `clean.no-void-error-discard`: no `(void)` or `static_cast<void>` on a C library call that reports an error or a cut. A cast in between, such as `(int)` or `static_cast<size_t>`, changes nothing.
- `clean.no-local-extern`: no `extern` function prototype in a `.c` or `.cpp` file. A header declares it.
- `clean.no-bare-long`: no `long` or `unsigned long`, whose width differs between LP64 and LLP64. Use `int32_t`, `int64_t`, `uint32_t`, `uint64_t`, `intptr_t`, `uintptr_t`, `size_t`, or `ptrdiff_t`. `long long` and `long double` pass.
- `clean.no-pointer-punning`: no `*(Type *)&value` or the `reinterpret_cast` form of it. Copy with `memcpy`. It also reads every CMake file and bans `-fno-strict-aliasing`.
- `safety.unchecked-allocation`: a pointer from `malloc`, `calloc`, `realloc`, `reallocarray`, `aligned_alloc`, `strdup` or `strndup` is tested, or returned, before anything uses it.

## Boundary to the Games

- `boundary.game-feature`: no file and no identifier is named after a feature of one game. `game_features` in the config lists them. Any spelling counts: `deckshadow` finds `deck_shadow.c`, `MoTechDeckShadow` and `r_deckShadows`. The rule reads code, text literals, includes, shaders, C++ and CMake files, and leaves comments alone. Each different identifier of a file counts once. The code belongs in that game, behind a generic call of the engine. See [Tenets](Tenets).
- `boundary.genre-word`: no identifier, file name or schema key holds a word of `genre_words` outside the modules of `genre_modules`. A file belongs to a module through its `header` or `source` line. Words are matched as for `boundary.game-feature`. Of a `*.schema.json` file the rule reads the member names alone. Comments and schema texts stay free.
- `boundary.utf8-passthrough`: a `MoTechUtf8` of `motech/utf8.h` passes stored text through. Outside the files of `utf8_owner` no code builds one from braces that hold something, writes `utf8_bytes` or `utf8_size`, or hands the bytes to a call that stops at a NUL, maps a case or classes a byte. Reading the bytes passes, so a game converts them to its own glyphs and save format. The contract files name no glyph, font, pak, save or accent. The rule reads the clean and the suppression folders.
- `boundary.port-identifier`: no identifier of the engine starts with one of `port_prefixes`, or ends in an address of original code. It reads the same files.
- `boundary.engine-alias`: no macro, `typedef`, `using` or function of a port only renames a part of the engine. A function is one when its whole body hands its own parameters, in order, to one engine call. A callback that takes a `void *` passes. The rule reads the clean folders without tests.
- `boundary.engine-definition`: no port defines a function, a type or a macro under one of `engine_prefixes`. It reads the same folders, so a test may fake an engine call.
- `boundary.canonical-options`: a port opens its options only from the Main Options and Pause Options entries of the game. F1, L1 plus R1, Escape, Back and every other host key or button open nothing. A function is refused when it reads a host key or button, or asks a `menu_opens` predicate, and it opens the menu or is named as its opener. Keys that only drive an open menu pass, and so does an open call that a hook of the game makes. The rule reads the `SDL` names in one function at a time, in the clean folders without tests, so a review still refuses an opener that hides its input behind another name.

A config that runs any of these states `layer = engine` or `layer = port`. The engine also needs `game_names`, `console_names`, `port_prefixes` and `genre_words`, and a port needs `engine_prefixes`. The guard reads the tree and no history: it finds what a mechanical rename leaves behind, and a review refuses the commit.

## Baseline

Debt that predates a rule sits in `tools/guard_clean.baseline` as `rule path count`. The count is the number of findings. For `clean.function-complexity` it is the sum of the amounts over the limit, and for `clean.duplicate-code` the copied tokens of the file, so debt that is already there cannot grow. The baseline only shrinks: a group that grows fails, and a line above the real count fails until it is lowered. Rules that start with `tidy.` hold findings of clang-tidy in the same file, such as `tidy.bugprone-branch-clone src/a.c 2`.
