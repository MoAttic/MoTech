#!/bin/sh
# Unit tests of ci/unit-duration-gate.sh with a faked ctest and a faked measurement, so no test
# runs and no time is measured. Each case is its own test.
#
#   sh ci/test_unit_duration_gate.sh <case>

set -eu

gate=$(dirname -- "$0")/unit-duration-gate.sh
name=$1
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

# The fake ctest lists the tests that $work/names holds, one a line.
cat > "$work/ctest" <<'FAKE'
#!/bin/sh
n=0
while read -r test; do
    n=$((n + 1))
    echo "  Test  #$n: $test"
done < "$FAKE/names"
FAKE

# The fake meter answers a listing with 10 ms. A run takes the next line of $work/runs, which is
# "<cpu ms> <exit status> <wall seconds>", and reports no result when the wall is "-".
cat > "$work/meter" <<'FAKE'
#!/bin/sh
listing=""
junit=""
while [ $# -gt 0 ]; do
    case $1 in
        -N) listing=1 ;;
        --output-junit) junit=$2 ;;
    esac
    shift
done
if [ -n "$listing" ]; then
    echo "10 0"
    exit 0
fi
n=0
[ ! -e "$FAKE/done" ] || read -r n < "$FAKE/done"
n=$((n + 1))
echo "$n" > "$FAKE/done"
read -r cpu status wall <<LINE
$(sed -n "${n}p" "$FAKE/runs")
LINE
: > "${junit%/*}/log"
[ "$wall" = - ] || echo "<testcase name=\"a\" time=\"$wall\">" > "$junit"
echo "$cpu $status"
FAKE
chmod +x "$work/ctest" "$work/meter"
echo a > "$work/names"

die() {
    cat "$work/out" >&2
    echo "test_unit_duration_gate $name: $1" >&2
    exit 1
}

# runs <line>...: the runs the fake meter reports, in order.
runs() { printf '%s\n' "$@" > "$work/runs"; }

# gate <exit status> <text of the output> [exceptions file]
gate() {
    want=$1
    text=$2
    shift 2
    got=0
    FAKE="$work" CTEST="$work/ctest" METER="$work/meter" sh "$gate" "$work/build" "$@" \
        > "$work/out" 2>&1 || got=$?
    [ "$got" -eq "$want" ] || die "exit $got, not $want"
    grep -qF -- "$text" "$work/out" || die "no \"$text\""
}

case $name in
    within)
        runs '110 0 0.05'
        gate 0 'ok, 1 tests, 0 excepted' ;;
    over)
        runs '111 0 0.05' '111 0 0.05' '111 0 0.05'
        gate 1 'FAIL a: 101 ms of CPU alone, the limit is 100 ms' ;;
    retry)
        runs '150 0 0.05' '150 0 0.05' '90 0 0.05'
        gate 0 'ok, 1 tests' ;;
    wall)
        runs '30 0 0.5'
        gate 0 'hint: a took 500 ms of wall time with 20 ms of CPU' ;;
    broken)
        runs '30 1 0.05'
        gate 1 'FAIL a: the test itself failed' ;;
    no_result)
        runs '30 0 -'
        gate 1 'a: its run reported no result' ;;
    empty)
        : > "$work/names"
        gate 1 'no unit or install test' ;;
    excepted_slow)
        echo 'a # slow harness' > "$work/list"
        runs '500 0 0.5'
        gate 0 'ok, 1 tests, 1 excepted' "$work/list" ;;
    excepted_fast)
        echo a > "$work/list"
        runs '30 0 0.05' '30 0 0.05' '30 0 0.05'
        gate 1 'FAIL a is within 100 ms, remove it' "$work/list" ;;
    excepted_unknown)
        echo gone > "$work/list"
        gate 1 'names gone, which is no test' "$work/list" ;;
    excepted_twice)
        printf 'a\na\n' > "$work/list"
        gate 1 'not one test name a line, each once' "$work/list" ;;
    *)
        echo "test_unit_duration_gate: unknown case $name" >&2
        exit 2 ;;
esac
