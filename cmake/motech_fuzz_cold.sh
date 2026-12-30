# Lists the cold spots of the fuzz programs of a build: the functions that no input reached whole,
# the most missed code first. The build target motech_fuzz_cold calls it after the smoke, see
# MoTechFuzz.cmake.
#
#   sh motech_fuzz_cold.sh <build>/fuzz <llvm-profdata> <llvm-cov>
#
# It plays the seeds and the found inputs of each program once and joins the counters. The report
# covers each function of the libraries that the programs name in COVERS, also one that no program
# links. It goes to cold.txt and its head to standard output. A library whose functions never ran at
# all fails the run, since then no program covers it.

set -eu

fail() {
  echo "motech_fuzz_cold: $*" >&2
  exit 1
}

[ $# -eq 3 ] || fail "expected the fuzz folder of a build, llvm-profdata and llvm-cov"
fuzz=$1 profdata=$2 cov=$3
head_lines=25

work=$fuzz/cold
rm -rf "$work"
mkdir -p "$work/raw"

field() {
  sed -n "s/^$1 //p" "$record"
}

for record in "$fuzz"/targets/*; do
  [ -f "$record" ] || fail "the build has no fuzz program"
  name=${record##*/}
  corpus=$fuzz/work/$name/corpus
  [ -d "$corpus" ] || fail "$name has no corpus, run motech_fuzz_smoke first"
  LLVM_PROFILE_FILE=$work/raw/$name.profraw "$(field program)" -runs=0 "-max_len=$(field most)" \
    "$corpus" "$(field seeds)" > "$work/$name.log" 2>&1 || {
    cat "$work/$name.log" >&2
    fail "$name broke on an input it kept"
  }
  field covers >> "$work/covers"
done
"$profdata" merge -sparse -o "$work/all.profdata" "$work"/raw/*.profraw
sort -u "$work/covers" > "$work/libraries"

# One library at a time. The table of functions needs the list of files, which the summary of the same
# library gives.
: > "$work/functions"
while IFS= read -r library; do
  # The first object is an argument of its own and each other one follows -object.
  set --
  while IFS= read -r object; do
    [ $# -eq 0 ] || set -- "$@" -object
    set -- "$@" "$object"
  done < "$fuzz/libraries/$library"
  "$cov" export -format=lcov -summary-only "-instr-profile=$work/all.profdata" "$@" > "$work/summary" ||
    fail "$library has no counters, pass it to motech_fuzz_instrument"
  sed -n 's/^SF://p' "$work/summary" > "$work/files"
  [ -s "$work/files" ] || fail "$library has no function"
  while IFS= read -r file; do
    set -- "$@" "$file"
  done < "$work/files"
  "$cov" report -show-functions "-instr-profile=$work/all.profdata" "$@" > "$work/table"
  # A row is: name, regions, missed, cover, lines, missed, cover, branches, missed, cover.
  awk '
    /^File / { file = substr($0, 7, length($0) - 8); next }
    NF == 10 && $1 != "TOTAL" && $2 ~ /^[0-9]+$/ { print $2 "\t" $3 "\t" $1 "\t" file }
  ' "$work/table" > "$work/rows"
  awk -F '\t' '$2 < $1 { ran = 1 } END { exit !ran }' "$work/rows" ||
    fail "no input reached any function of $library"
  cat "$work/rows" >> "$work/functions"
done < "$work/libraries"

# A static function of a header stands once in each library, so equal rows count once.
sort -u "$work/functions" | awk -F '\t' -v root="$PWD/" '
  { regions += $1; missed += $2; count++ }
  $2 == $1 { never++ }
  $2 > 0 {
    file = index($4, root) == 1 ? substr($4, length(root) + 1) : $4
    printf "%6d %6d %5.1f%%  %s  %s\n", $2, $1, 100 * ($1 - $2) / $1, $3, file > rows
  }
  END {
    printf "%d of %d functions never ran, %.1f%% of %d regions ran\n", never, count, \
      100 * (regions - missed) / regions, regions
  }
' rows="$work/cold" > "$work/total"
{
  cat "$work/total"
  echo "missed regions   ran  function  file"
  [ ! -f "$work/cold" ] || sort -k1,1nr -k4,4 "$work/cold"
} > "$fuzz/cold.txt"
sed "$((head_lines + 2))q" "$fuzz/cold.txt"
echo "motech_fuzz_cold: wrote $fuzz/cold.txt"
