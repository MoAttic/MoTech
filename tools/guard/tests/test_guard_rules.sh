# Runs the real motech_guard over a tree that breaks each C smell rule once, then over a tree that
# keeps them all. Every finding must name its file, line and rule.
#
#   sh test_guard_rules.sh <motech_guard>

set -eu

guard=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

fail() {
  echo "test_guard_rules: $1" >&2
  cat "$work/err" >&2
  exit 1
}

mkdir "$work/bad" "$work/bad/src" "$work/good" "$work/good/src"
for tree in bad good; do
  printf '%s\n' 'root = .' 'profile = cpp' 'boundary_marker = m' 'baseline = base.txt' \
    'clean_dirs = src' 'source_dirs = src' 'suppress_dirs = src' 'symbol_prefix = p_' \
    'checks = c23 clean safety' \
    > "$work/$tree/guard.cfg"
  : > "$work/$tree/base.txt"
done

printf '%s\n' 'add_compile_options(-w)' 'add_compile_options(-Wno-error=format)' \
  'add_compile_options(-fno-strict-aliasing)' > "$work/bad/CMakeLists.txt"
printf '%s\n' 'set(CMAKE_C_FLAGS "-w")' > "$work/bad/flags.cmake"
printf '%s\n' \
  '/** Breaks every smell rule once. */' \
  'static void p_bad(FILE *f, float x) {' \
  '    (void)(uintptr_t)fclose(f);' \
  '    static_cast<void>(static_cast<int>(fclose(f)));' \
  '    unsigned long n = 0;' \
  '    n = *(uint32_t *)&x;' \
  '}' \
  'extern void p_elsewhere(void);' \
  'static __inline__ void p_fast(void);' \
  '#line 7' \
  'static void p_grab(void) {' \
  '    char *q = malloc(4);' \
  '    q[0] = 0;' \
  '}' > "$work/bad/src/a.c"
printf '%s\n' 'extern "C" int p_more(int value);' > "$work/bad/src/b.cpp"

printf '%s\n' 'add_compile_options(-Wall -Wno-unused) # -w and -fno-strict-aliasing' \
  > "$work/good/CMakeLists.txt"
printf '%s\n' \
  '/** Keeps every smell rule. */' \
  'static void p_good(float x) {' \
  '    unsigned long long wide = 0;' \
  '    long double exact = 0;' \
  '    memcpy(&wide, &x, sizeof x);' \
  '}' \
  'extern int p_count;' > "$work/good/src/a.c"

if "$guard" "$work/bad/guard.cfg" > "$work/out" 2> "$work/err"; then
  fail "the broken tree passed"
fi
found=$(cat "$work/err")
for want in \
  'CMakeLists.txt:1: c23.no-warning-suppression' \
  'CMakeLists.txt:2: c23.no-warning-suppression' \
  'CMakeLists.txt:3: clean.no-pointer-punning' \
  'flags.cmake:1: c23.no-warning-suppression' \
  'src/a.c:3: clean.no-void-error-discard' \
  'src/a.c:4: clean.no-void-error-discard' \
  'src/a.c:5: clean.no-bare-long' \
  'src/a.c:6: clean.no-pointer-punning' \
  'src/a.c:8: clean.no-local-extern' \
  'src/a.c:9: c23.no-compiler-ext' \
  'src/a.c:10: c23.no-compiler-ext' \
  'src/a.c:12: safety.unchecked-allocation' \
  'src/b.cpp:1: clean.no-local-extern'; do
  case $found in
    *"$want"*) ;;
    *) fail "no finding $want" ;;
  esac
done

"$guard" "$work/good/guard.cfg" > "$work/out" 2> "$work/err" || fail "the clean tree failed"
