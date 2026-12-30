# Runs every fuzz program of a build for a bounded time under ASan and UBSan. The build target
# motech_fuzz_smoke calls it, see MoTechFuzz.cmake.
#
#   sh motech_fuzz_smoke.sh <build>/fuzz <seconds> <llvm-symbolizer>
#
# Each program starts from its tracked seeds and from the inputs that earlier runs of this build
# found. New inputs go to work/<name>/corpus and an input that broke something to
# work/<name>/findings. Every program runs, then one finding fails the run. A program that runs an
# input for over 10 seconds or takes over 2 GiB is a finding too.

set -eu

fail() {
  echo "motech_fuzz_smoke: $*" >&2
  exit 1
}

[ $# -eq 3 ] || fail "expected the fuzz folder of a build, the seconds and llvm-symbolizer"
fuzz=$1 seconds=$2 symbolizer=$3

# The value of one line of the record of a program.
field() {
  sed -n "s/^$1 //p" "$record"
}

broken=
count=0
for record in "$fuzz"/targets/*; do
  [ -f "$record" ] || fail "the build has no fuzz program"
  name=${record##*/}
  work=$fuzz/work/$name
  mkdir -p "$work/corpus" "$work/findings"
  count=$((count + 1))
  status=0
  ASAN_SYMBOLIZER_PATH=$symbolizer LLVM_PROFILE_FILE=$work/smoke.profraw \
    "$(field program)" -seed=1 "-max_total_time=$seconds" "-max_len=$(field most)" -timeout=10 \
    -rss_limit_mb=2048 -print_final_stats=1 "-artifact_prefix=$work/findings/" \
    "$work/corpus" "$(field seeds)" > "$work/smoke.log" 2>&1 || status=$?
  runs=$(sed -n 's/^stat::number_of_executed_units: *//p' "$work/smoke.log")
  if [ "$status" -ne 0 ] || [ "${runs:-0}" -eq 0 ]; then
    # The lines of the search start with a number sign and say nothing about the finding.
    sed '/^#[0-9]/d' "$work/smoke.log" >&2
    echo "motech_fuzz_smoke: $name FAILED with status $status, see $work/findings" >&2
    broken="$broken $name"
  else
    inputs=$(find "$work/corpus" -type f | wc -l)
    echo "motech_fuzz_smoke: $name ran $runs inputs in $seconds s and keeps $inputs, no finding"
  fi
done
[ -z "$broken" ] || fail "findings in$broken"
echo "motech_fuzz_smoke: $count programs passed under ASan and UBSan"
