# Runs motech_guard with a checks key against a tree that breaks the timing, c23 and clean
# checks. Each case is its own test so every one stays inside the test time budget.
#
#   sh test_guard_select.sh <motech_guard> <all|one|baseline|several|group|unknown|missing>

set -eu

guard=$1
name=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

mkdir "$work/src"
printf 'int w = 1920;\ndouble hz = 60.0;\n// NOLINT\nvoid f(void) {\n    (void)fclose(g);\n}\n' \
  > "$work/src/a.c"
: > "$work/base.txt"
printf 'root = .\nprofile = c23\nboundary_marker = m\nbaseline = base.txt\nclean_dirs = src\n' \
  > "$work/guard.cfg"
printf 'suppress_dirs = src\n' >> "$work/guard.cfg"

fail() {
  echo "test_guard_select $name: $1" >&2
  cat "$work/out" "$work/err" >&2
  exit 1
}

# Runs the guard with the given flags and demands one exit code.
run() {
  want=$1
  shift
  got=0
  "$guard" "$@" "$work/guard.cfg" > "$work/out" 2> "$work/err" || got=$?
  [ "$got" -eq "$want" ] || fail "exit $got, not $want"
}

has() { grep -q -- "$1" "$work/err" || fail "no $1"; }
lacks() { ! grep -q -- "$1" "$work/err" || fail "unwanted $1"; }

case $name in
  all)
    echo 'checks = timing c23 clean' >> "$work/guard.cfg"
    run 1
    has magic.resolution
    has magic.hz
    has c23.no-warning-suppression
    has clean.undocumented
    has clean.no-void-error-discard
    ;;
  one)
    echo 'checks = clean.no-void-error-discard' >> "$work/guard.cfg"
    run 1
    has 'src/a.c:5: clean.no-void-error-discard'
    has 'guard: 1 finding'
    ;;
  baseline)
    echo 'checks = clean.no-void-error-discard' >> "$work/guard.cfg"
    run 0 --baseline
    [ "$(cat "$work/out")" = 'clean.no-void-error-discard src/a.c 1' ] || fail "wrong baseline"
    cp "$work/out" "$work/base.txt"
    run 0
    ;;
  several)
    echo 'checks = c23 clean.no-void-error-discard' >> "$work/guard.cfg"
    run 1
    has c23.no-warning-suppression
    has clean.no-void-error-discard
    lacks ': magic\.'
    lacks ': clean\.undocumented'
    ;;
  group)
    echo 'checks = clean' >> "$work/guard.cfg"
    run 1
    has clean.undocumented
    has clean.no-void-error-discard
    lacks ': magic\.'
    lacks ': c23\.'
    ;;
  unknown)
    echo 'checks = timing bogus' >> "$work/guard.cfg"
    run 2
    has 'unknown check "bogus"'
    has 'clean.no-void-error-discard'
    ;;
  missing)
    run 2
    has 'missing required key checks'
    ;;
  *)
    fail "no such case"
    ;;
esac
