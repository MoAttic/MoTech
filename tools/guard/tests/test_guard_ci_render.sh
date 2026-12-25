# Runs ci/render --check on a tiny repository where a package install is only a comment, a folded
# command installs an unlisted package and a symlink sits among the workflows. All must be refused,
# also when CDPATH names another tree with a ci folder. A failing sha256sum or find fails the run.
#
#   sh test_guard_ci_render.sh <repository root>

set -eu

src=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

mkdir -p "$work/ci/blocks" "$work/.github/workflows" "$work/decoy/ci" "$work/bin"
cp "$src/ci/render" "$work/ci/render"
printf 'repository T\nfile .github/workflows/a.yml\nblock A\n' > "$work/ci/Assembly"
printf '# A: one job.\n# requires: base\nrun: |\n  # apt-get install git\nrun: >\n  apt-get install -y\n  curl\n' > "$work/ci/blocks/A.yml"
printf 'base apt git\n' > "$work/ci/requirements.txt"
ln -s a.yml "$work/.github/workflows/stray.yml"

# Read and match with builtins, so that the checks add no process to the time budget.
refused() {
  err=
  while IFS= read -r line; do
    err="$err$line
"
  done < "$work/err"
  for want in "$@"; do
    case $err in
      *"$want"*) ;;
      *)
        echo "test_guard_ci_render: missing refusal: $want" >&2
        printf '%s' "$err" >&2
        exit 1
        ;;
    esac
  done
}

if (cd "$work" && CDPATH="$work/decoy" sh ci/render --check) > /dev/null 2> "$work/err"; then
  echo "test_guard_ci_render: --check passed" >&2
  exit 1
fi
refused 'does not install git' 'installs curl' 'stray.yml is not named'

# One stub answers for both tools: every call of it fails.
printf '#!/bin/sh\nexit 1\n' > "$work/bin/sha256sum"
chmod +x "$work/bin/sha256sum"
if PATH="$work/bin:$PATH" sh "$work/ci/render" 2> /dev/null; then
  echo "test_guard_ci_render: render passed with a failing sha256sum" >&2
  exit 1
fi
mv "$work/bin/sha256sum" "$work/bin/find"
PATH="$work/bin:$PATH" sh "$work/ci/render" --check 2> "$work/err" || :
refused 'cannot list .github/workflows'
