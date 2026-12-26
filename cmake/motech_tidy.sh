# Runs clang-tidy over the C and C++ files of a repository and lets motech_guard hold the findings to
# the baseline. The build targets motech_tidy_fast, motech_tidy_changed and motech_tidy_full call it.
#
#   sh motech_tidy.sh <fast|changed|full> <build> <clang-tidy> <guard> <config> <base> <folder>...
#
#   fast      the files edited since the last commit, without the analyzer
#   changed   the files that differ from the merge base with <base>, with the analyzer
#   full      every file, with the analyzer
#
# It runs in the root of the repository. A changed header stands for every file that includes it. A
# file named *_win32 needs the headers of Windows and is left out. A clang-tidy that cannot read a
# file fails the run.
#
# CLANG_TIDY_LAUNCHER names a program that is started before clang-tidy, its words parted by semicolons
# as in CMAKE_C_COMPILER_LAUNCHER. It may leave out a file that it knows to be clean. It takes --tally
# and a file, and adds the line stored there for each file it left out.

set -eu

fail() {
  echo "motech_tidy: $*" >&2
  exit 1
}

[ $# -ge 7 ] || fail "expected a mode, a build folder, clang-tidy, the guard, its config, a base and folders"
mode=$1 build=$2 tidy=$3 guard=$4 config=$5 base=$6
shift 6
[ -x "$tidy" ] || fail "clang-tidy 23 was not found, install it and configure again"
[ -f "$build/compile_commands.json" ] || fail "$build has no compile_commands.json"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/logs"
root=$(pwd -P)

git ls-files --cached --others --exclude-standard -- "$@" > "$work/listed"
while IFS= read -r file; do
  case $file in
    *_win32.*) ;;
    *.c | *.cc | *.cpp | *.cxx) [ ! -f "$file" ] || printf '%s\n' "$file" ;;
  esac
done < "$work/listed" > "$work/sources"
[ -s "$work/sources" ] || fail "no source file below $*"

case $mode in
  fast) from=HEAD ;;
  changed)
    [ -n "$base" ] || fail "set MOTECH_TIDY_BASE to the revision the change started from"
    from=$(git merge-base HEAD "$base") || fail "no common commit with $base"
    ;;
  full) ;;
  *) fail "unknown mode $mode" ;;
esac

if [ "$mode" = full ]; then
  sort -u "$work/sources" > "$work/files"
else
  git diff --relative --name-only "$from" > "$work/touched"
  git ls-files --others --exclude-standard >> "$work/touched"
  sort -u "$work/touched" > "$work/edited"
  sort -u "$work/sources" > "$work/sorted"
  comm -12 "$work/edited" "$work/sorted" > "$work/direct"
  while IFS= read -r file; do
    case $file in
      *.h | *.hh | *.hpp | *.inl)
        # grep answers 1 when no file includes the header, which is no failure.
        xargs grep -lF "${file##*/}\"" < "$work/sorted" >> "$work/direct" || [ $? -ne 2 ]
        ;;
    esac
  done < "$work/edited"
  sort -u "$work/direct" > "$work/files"
fi
echo "motech_tidy: $mode, $(wc -l < "$work/files") files"
[ -s "$work/files" ] || exit 0

if [ "$mode" = fast ]; then
  checks='--checks=-clang-analyzer-*'
else
  checks='--checks='
fi
# The guard decides what fails, so clang-tidy only warns. It still ends in failure for a file that it
# cannot compile, and that file is named in broken.
: > "$work/tally"
launcher=${CLANG_TIDY_LAUNCHER:+"$CLANG_TIDY_LAUNCHER;--tally;$work/tally"}
export launcher
# shellcheck disable=SC2016
xargs -P "${CMAKE_BUILD_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN)}" -n 1 sh -c '
  log=$1/logs/$(printf %s "$5" | tr / +)
  IFS=";"
  set -f
  $launcher "$2" -p "$3" --quiet "$4" "--warnings-as-errors=-*" "$5" > "$log" 2>&1 || printf "%s\n" "$log" >> "$1/broken"
' tidy "$work" "$tidy" "$build" "$checks" < "$work/files"
if [ -s "$work/broken" ]; then
  while IFS= read -r log; do
    cat "$log" >&2
  done < "$work/broken"
  fail "clang-tidy could not check $(wc -l < "$work/broken") files"
fi
stored=$(grep -c '^stored$' "$work/tally" || true)
echo "motech_tidy: $(($(wc -l < "$work/files") - stored)) files ran, $stored came from the store"

{
  echo "tidy-run $mode"
  sed 's/^/tidy-file /' "$work/files"
  cat "$work"/logs/* | awk -v root="$root/" '{ if (index($0, root) == 1) $0 = substr($0, length(root) + 1); print }'
} > "$work/report"
"$guard" --tidy "$config" < "$work/report"
