# Runs the real safety_trap binary. The last element of each array must print, and the element behind
# it must stop the program.
#
#   sh safety_trap_proof.sh <runner> <safety_trap> <kind>...

set -eu

runner=$1
trap_binary=$2
shift 2
ulimit -c 0
for kind in "$@"; do
  got=$("$runner" "$trap_binary" "$kind" last)
  [ "$got" = 13 ] || { echo "safety_trap_proof: $kind last printed $got, not 13" >&2; exit 1; }
  if got=$("$runner" "$trap_binary" "$kind" past 2> /dev/null); then
    echo "safety_trap_proof: $kind went on past the end with $got" >&2
    exit 1
  fi
  [ -z "$got" ] || { echo "safety_trap_proof: $kind past printed $got" >&2; exit 1; }
done
