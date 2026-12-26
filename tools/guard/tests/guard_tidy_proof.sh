# Runs the real motech_tidy.sh and the real motech_guard over a tiny Git repository. The clang-tidy in
# it is a script that reports one finding of a check and one of the analyzer for every file.
#
#   sh guard_tidy_proof.sh <motech_guard> <motech_tidy.sh> <full|fast|changed|broken|launcher>

set -eu

guard=$1
script=$2
name=$3
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t

mkdir -p "$work/tree/src" "$work/build"
cd "$work/tree"
root=$(pwd -P)
echo '[]' > "$work/build/compile_commands.json"
echo 'int a;' > src/a.c
echo '#include "b.h"' > src/b.c
echo 'int b;' > src/b.h
echo 'int w;' > src/c_win32.c
: > base.txt
printf '%s\n' 'root = .' 'profile = c23' 'boundary_marker = m' 'baseline = base.txt' \
  'clean_dirs = src' 'checks = c23' > guard.cfg
# The script stands in for clang-tidy. Its last argument is the file.
cat > "$work/tidy" << 'EOF'
#!/bin/sh
analyzer=yes
for file in "$@"; do
  [ "$file" != '--checks=-clang-analyzer-*' ] || analyzer=no
done
echo "$PWD/$file:1:1: warning: a clone [bugprone-branch-clone]"
[ "$analyzer" = no ] || echo "$PWD/$file:1:2: warning: a leak [clang-analyzer-unix.Malloc]"
[ ! -e broken ] || exit 1
EOF
chmod +x "$work/tidy"
git init -q -b main .
git add .
git commit -q -m one

fail() {
  echo "guard_tidy_proof $name: $1" >&2
  cat "$work/out" >&2
  exit 1
}

# run <exit code> <mode> <base>
run() {
  got=0
  sh "$script" "$2" "$work/build" "$work/tidy" "$guard" "$root/guard.cfg" "$3" src \
    > "$work/out" 2>&1 || got=$?
  [ "$got" -eq "$1" ] || fail "exit $got, not $1"
}

has() { grep -qF -- "$1" "$work/out" || fail "no $1"; }
lacks() { ! grep -qF -- "$1" "$work/out" || fail "unwanted $1"; }

case $name in
  full)
    run 1 full ""
    has 'src/a.c:1: tidy.bugprone-branch-clone'
    has 'src/b.c:1: tidy.clang-analyzer-unix.Malloc'
    has '4 finding(s)'
    lacks c_win32
    printf 'tidy.%s 1\n' 'bugprone-branch-clone src/a.c' 'bugprone-branch-clone src/b.c' \
      'clang-analyzer-unix.Malloc src/a.c' 'clang-analyzer-unix.Malloc src/b.c' > base.txt
    run 0 full ""
    has 'clean over 2 files'
    ;;
  fast)
    run 0 fast ""
    has 'fast, 0 files'
    echo 'int c;' >> src/a.c
    run 1 fast ""
    has 'src/a.c:1: tidy.bugprone-branch-clone'
    has '1 finding(s)'
    ;;
  changed)
    git branch start
    echo 'int c;' >> src/b.h
    git commit -q -a -m two
    run 1 changed start
    has 'src/b.c:1: tidy.clang-analyzer-unix.Malloc'
    has '2 finding(s)'
    run 1 changed ""
    has 'set MOTECH_TIDY_BASE'
    ;;
  launcher)
    # It leaves out a.c and hands every other call on. A space in one of its words stays in that word.
    cat > "$work/a launcher" << 'EOF'
#!/bin/sh
[ "$1" = first ] && [ "$2" = --tally ] || exit 9
tally=$3
shift 3
for file; do :; done
if [ "$file" = src/a.c ]; then
  echo stored >> "$tally"
else
  echo ran >> "$tally"
  "$@"
fi
EOF
    chmod +x "$work/a launcher"
    export CLANG_TIDY_LAUNCHER="$work/a launcher;first"
    run 1 full ""
    has '1 files ran, 1 came from the store'
    has 'src/b.c:1: tidy.bugprone-branch-clone'
    lacks 'src/a.c:1'
    CLANG_TIDY_LAUNCHER=
    run 1 full ""
    has '2 files ran, 0 came from the store'
    ;;
  broken)
    : > broken
    run 1 full ""
    has 'could not check'
    ;;
  *)
    fail "no such case"
    ;;
esac
