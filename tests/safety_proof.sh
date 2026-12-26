# Proves that the lint profile refuses each planted bug of safety_proof.c by the check that names it,
# and that the corrected twins compile. The flags are those of the build.
#
#   sh safety_proof.sh <source folder> <compiler> <flag>...

set -eu

source=$1
shift
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

compile() {
  number=$1
  shift
  "$@" -std=c23 -fsyntax-only -I "$source/include" -DPROOF_CASE="$number" \
    "$source/tests/safety_proof.c" 2> "$work/err"
}

if ! compile 0 "$@"; then
  echo "safety_proof: the corrected twins do not compile" >&2
  cat "$work/err" >&2
  exit 1
fi

# refused <case> <the flag that must name the bug> <compiler and flags>
refused() {
  number=$1
  want=$2
  shift 2
  if compile "$number" "$@"; then
    echo "safety_proof: case $number compiled, $want is silent" >&2
    exit 1
  fi
  if ! grep -q -- "$want" "$work/err"; then
    echo "safety_proof: case $number was not refused by $want" >&2
    cat "$work/err" >&2
    exit 1
  fi
}

refused 1 -Wlifetime-safety "$@"
refused 2 -Wlifetime-safety "$@"
refused 3 -Wnullable-to-nonnull-conversion "$@"
refused 4 -Wthread-safety "$@"
refused 5 -Wthread-safety "$@"
