#!/bin/sh
# ci/unit-duration-gate.sh: the processor time gate of the unit tests, shared by MoTech and the
# repositories that fetch it.
#
#   sh ci/unit-duration-gate.sh <build dir> [exceptions file]
#
# Each test labelled unit or install runs alone, and the user plus system time of the whole test
# program, setup and teardown included, must stay within 100 ms. A test that is over runs again, up
# to three times, and fails when no run is within. Wall time never fails the gate. It is printed as
# a hint, and the TIMEOUT of CTest ends a test that hangs. A test that fails also fails the gate.
#
# A test may stop itself at its own CPU budget. It then exits with status 3 and prints the line
# "test budget of <budget> exceeded". That run counts as over, so the test runs again. A stopped run
# with a failed check is a failed test, and so is a stopped run of an excepted test, which never
# reached its last check.
#
# The exceptions file names one slow test a line, with # comments. It only shrinks: a name that is
# no test, or a test that is within 100 ms in three runs, fails the gate until its line is gone.
#
# CTEST names the ctest program and METER the measurement, which the test of the gate fakes.

set -eu

fail() {
    echo "unit-duration-gate: $*" >&2
    exit 1
}

# meter <command>...: prints the user plus system milliseconds of the command and of every child it
# waited for, then its exit status. The output of the command is left in $work/log.
meter() {
    (
        status=0
        "$@" < /dev/null > "$work/log" 2>&1 || status=$?
        echo "$status"
        times
    ) | awk 'NR == 1 { status = $0 }
        NR == 3 { for (i = 1; i <= 2; i++) { split($i, t, /[ms]/); ms += t[1] * 60000 + t[2] * 1000 } }
        END { printf "%.0f %d\n", ms, status }'
}

# stopped: true when the last run ended at the CPU budget of the test and no check had failed.
stopped() {
    grep -q '^test budget of .* exceeded$' "$work/log" && ! grep -q 'CHECK failed: ' "$work/log"
}

case $# in
    1 | 2) ;;
    *) fail "usage: unit-duration-gate.sh <build dir> [exceptions file]" ;;
esac
build=$1
exceptions=${2-}
limit=100
ctest=${CTEST:-ctest}
meter=${METER:-meter}
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

"$ctest" --test-dir "$build" -N -L '^(unit|install)$' > "$work/listing" || fail "ctest cannot list $build"
sed -n '/ (Disabled)$/d; s/^ *Test *#[0-9]*: //p' "$work/listing" > "$work/tests"
[ -s "$work/tests" ] || fail "no unit or install test in $build"

: > "$work/excepted"
if [ -n "$exceptions" ]; then
    [ -f "$exceptions" ] || fail "$exceptions is not a file"
    sed 's/#.*//' "$exceptions" | awk 'NF > 1 { exit 1 } NF && seen[$1]++ { exit 1 } NF { print $1 }' \
        > "$work/excepted" || fail "$exceptions: not one test name a line, each once"
    while read -r name; do
        grep -qxF -- "$name" "$work/tests" || fail "$exceptions names $name, which is no test"
    done < "$work/excepted"
fi

count=0
failed=0
while read -r name; do
    count=$((count + 1))
    pattern="^$(printf '%s' "$name" | sed 's/[][\.*^$+?()|]/\\&/g')\$"
    # A test must show one run within the limit. An excepted test must show one run over it.
    want=within
    grep -qxF -- "$name" "$work/excepted" && want=over
    seen=""
    try=0
    while [ "$seen" != "$want" ] && [ "$try" -lt 3 ]; do
        rm -f -- "$work/junit.xml"
        result=$($meter "$ctest" --test-dir "$build" -R "$pattern" --no-tests=error \
            --output-on-failure --output-junit "$work/junit.xml")
        if [ "${result#* }" != 0 ]; then
            if [ "$want" = within ] && stopped; then
                seen=over
                spent="stopped at its own CPU budget"
                try=$((try + 1))
                continue
            fi
            cat "$work/log" >&2
            seen=broken
            break
        fi
        wall=$(sed -n 's/.*<testcase .* time="\([0-9.]*\)".*/\1/p' "$work/junit.xml" |
            awk 'NR == 1 { printf "%.0f", $1 * 1000 }')
        [ -n "$wall" ] || fail "$name: its run reported no result"
        # ctest costs processor time too: a listing of the same test costs what the run cost
        # without the test.
        listed=$($meter "$ctest" --test-dir "$build" -N -R "$pattern")
        cpu=$((${result% *} - ${listed% *}))
        spent="$cpu ms of CPU alone"
        seen=within
        [ "$cpu" -le "$limit" ] || seen=over
        try=$((try + 1))
    done
    if [ "$seen" = broken ]; then
        echo "unit-duration-gate: FAIL $name: the test itself failed" >&2
        failed=$((failed + 1))
    elif [ "$seen" != "$want" ] && [ "$want" = within ]; then
        echo "unit-duration-gate: FAIL $name: $spent, the limit is $limit ms" >&2
        failed=$((failed + 1))
    elif [ "$seen" != "$want" ]; then
        echo "unit-duration-gate: FAIL $name is within $limit ms, remove it from $exceptions" >&2
        failed=$((failed + 1))
    elif [ "$want" = within ] && [ "$wall" -gt "$limit" ]; then
        echo "unit-duration-gate: hint: $name took $wall ms of wall time with $cpu ms of CPU, look for an unmocked wait"
    fi
done < "$work/tests"

[ "$failed" -eq 0 ] || fail "FAIL $failed of $count tests"
echo "unit-duration-gate: ok, $count tests, $(wc -l < "$work/excepted") excepted"
