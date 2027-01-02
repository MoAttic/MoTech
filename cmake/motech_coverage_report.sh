#!/bin/sh
# The report of the runs of a coverage build, see MoTechCoverage.cmake.
#
#   sh motech_coverage_report.sh <profraw folder> <report folder> <program> [object or library...]
#
# It writes summary.txt, the llvm-cov table of every file, and unexecuted.txt, one line for each
# function that no run called. The folders tests and bench are left out. A static library that the
# linker took nothing from is not in the program, so name it to list its functions too.
set -eu

fail() {
  echo "motech_coverage_report: $1" >&2
  exit 1
}

[ $# -ge 3 ] || fail "expected the profraw folder, the report folder and the program"
raw=$1
out=$2
program=$3
shift 3
for tool in llvm-profdata-23 llvm-cov-23; do
  command -v "$tool" > /dev/null || fail "$tool is not installed"
done
[ -x "$program" ] || fail "$program is no program"
for profile in "$raw"/*.profraw; do
  [ -e "$profile" ] || fail "$raw holds no profraw file. Did a run end through exit?"
done
mkdir -p "$out"
llvm-profdata-23 merge -sparse "$raw"/*.profraw -o "$out/run.profdata"

# Every further object goes behind its own -object flag.
objects=$#
while [ "$objects" -gt 0 ]; do
  set -- "$@" -object "$1"
  shift
  objects=$((objects - 1))
done
set -- "$program" "$@" "-instr-profile=$out/run.profdata" '-ignore-filename-regex=(^|/)(tests|bench)/'

llvm-cov-23 report "$@" > "$out/summary.txt"
llvm-cov-23 export -format=lcov "$@" > "$out/run.lcov"
# A static function of a header has one entry for each unit that holds it, named after that unit.
# It ran when any of them ran.
awk -v total_file="$out/total.txt" '
  /^SF:/ { file = substr($0, 4) }
  /^FNDA:/ {
    comma = index($0, ",")
    name = substr($0, comma + 1)
    sub(/^[^:]*:/, "", name)
    key = file ": " name
    seen[key] = 1
    if (substr($0, 6, comma - 6) != "0") ran[key] = 1
  }
  END {
    for (key in seen) {
      total++
      if (!(key in ran)) print key
    }
    print total + 0 > total_file
  }
' "$out/run.lcov" > "$out/found.txt"
sort -u "$out/found.txt" > "$out/unexecuted.txt"
rm "$out/found.txt"

cat "$out/summary.txt"
echo
echo "functions that no run called:"
cat "$out/unexecuted.txt"
echo "motech_coverage_report: $(wc -l < "$out/unexecuted.txt") of $(cat "$out/total.txt") functions never ran, see $out"
