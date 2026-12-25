# Runs ci/render --check on a tiny repository where a package install is only a comment and a
# symlink sits among the workflows. Both must be refused.
#
#   sh test_guard_ci_render.sh <repository root>

set -eu

src=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

mkdir -p "$work/ci/blocks" "$work/.github/workflows"
cp "$src/ci/render" "$work/ci/render"
printf 'repository T\nfile .github/workflows/a.yml\nblock A\n' > "$work/ci/Assembly"
printf '# A: one job.\n# requires: base\nrun: |\n  # apt-get install git\n' > "$work/ci/blocks/A.yml"
printf 'base apt git\n' > "$work/ci/requirements.txt"
ln -s a.yml "$work/.github/workflows/stray.yml"

if sh "$work/ci/render" --check 2> "$work/err"; then
  echo "test_guard_ci_render: --check passed" >&2
  exit 1
fi
# Read and match with builtins, so that the checks add no process to the time budget.
err=
while IFS= read -r line; do
  err="$err$line
"
done < "$work/err"
for want in 'does not install git' 'stray.yml is not named'; do
  case $err in
    *"$want"*) ;;
    *)
      echo "test_guard_ci_render: missing refusal: $want" >&2
      printf '%s' "$err" >&2
      exit 1
      ;;
  esac
done
