# Runs motech_guard --baseline with a full standard output. A baseline that was not written must
# not end in success. A config with a NUL byte must not be read only up to that byte. Each case is
# its own test so every one stays inside the test time budget.
#
#   sh test_guard_main.sh <motech_guard> <baseline|full|nul>

set -eu

guard=$1
name=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

mkdir "$work/src"
printf 'int f(void) {\n    return 1;\n}\n' > "$work/src/a.c"
printf 'root = .\nprofile = c23\nboundary_marker = m\nbaseline = base.txt\nclean_dirs = src\n' \
  > "$work/guard.cfg"
echo 'checks = clean' >> "$work/guard.cfg"

case $name in
  baseline)
    "$guard" --baseline "$work/guard.cfg" > "$work/out"
    [ -s "$work/out" ] || { echo "test_guard_main: the baseline is empty" >&2; exit 1; }
    ;;
  full)
    code=0
    "$guard" --baseline "$work/guard.cfg" > /dev/full || code=$?
    [ "$code" -ne 0 ] || { echo "test_guard_main: a lost baseline ended in success" >&2; exit 1; }
    ;;
  nul)
    printf '\0\nbogus = 1\n' >> "$work/guard.cfg"
    code=0
    "$guard" "$work/guard.cfg" > /dev/null 2>&1 || code=$?
    [ "$code" -eq 2 ] ||
      { echo "test_guard_main: a config cut at a NUL byte, exit $code" >&2; exit 1; }
    ;;
  *)
    echo "test_guard_main: no case $name" >&2
    exit 1
    ;;
esac
