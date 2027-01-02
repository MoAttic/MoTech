#!/bin/sh
# One Pareto cycle: every target of the targets file runs once and gives one line of JSON in
# <out>/pareto.jsonl. It reaches a guest through mo-testbench and mo-host alone. A target that gives
# no numbers gives a blocked line with what those tools measured. It needs jq.
#
#   sh tools/pareto/run.sh <motech_pareto> <targets file> <out folder>
#
# The targets file holds one target a line, and a line that starts with # is a note:
#   NAME GUEST WIDTH HEIGHT FPS CPU_MS|- MIN_PASSES SECONDS PROGRAM [ARGUMENT]...
# PROGRAM is an absolute path on the guest. It prints a perf: line a second on stderr. No word may
# hold a quote or a brace.
set -eu
[ $# = 3 ] || {
    echo "usage: sh tools/pareto/run.sh <motech_pareto> <targets file> <out folder>" >&2
    exit 2
}
tool=$1
targets=$2
out=$3
[ -x "$tool" ] || { echo "pareto: $tool is not a program" >&2; exit 2; }
[ -r "$targets" ] || { echo "pareto: $targets cannot be read" >&2; exit 2; }
here=$(cd "$(dirname -- "$0")" && pwd)
mkdir -p "$out"
: >"$out/pareto.jsonl"

# The code of a refusal of mo-testbench, with what it measured or the field it rejected.
refusal() {
    said=$(sed -n '/Field: Measured/{n;s/^ *Value: //p;}' "$1" | head -n 1)
    [ -n "$said" ] || said=$(sed -n '/Field: Field$/{n;s/^ *Value: //p;}' "$1" | head -n 1)
    code=$(sed -n '/Field: Code/{n;s/^ *Value: //p;}' "$1" | head -n 1)
    if [ -n "$code" ]; then echo "$code: $said"; else tail -n 1 "$1"; fi
}

blocked() {
    "$tool" blocked "$1" "$2" "$3" >>"$out/pareto.jsonl"
}

# Runs one target. The session is its own, and it is deleted whatever happens.
one() {
    name=$1 guest=$2 width=$3 height=$4 fps=$5 cpu=$6 passes=$7 seconds=$8
    shift 8
    session=pareto-$name
    raw=$out/$name
    script="min_passes=$passes; seconds=$seconds; cmd='$*'; cmd_path='$1'; $(grep -v '^#' "$here/guest.sh" | tr '\n' ' ')"
    since=$(date -u -d '-2 second' +%Y-%m-%dT%H:%M:%SZ)
    if ! jq -n --arg guest "$guest" --arg name "$session" --arg script "$script" \
        --argjson width "$width" --argjson height "$height" '
        ($script | [scan("(?:.{1,240})(?:\\s|$)")] | map(sub("\\s+$"; ""))) as $words |
        {Metadata: {}, Request: {Guest: $guest, Name: $name, Rate: 60,
          Command: (["/bin/sh", "-c", "eval \"$*\"", "pareto"] + $words),
          Size: {Width: $width, Height: $height}}}' |
        mo-testbench AppSession Create --input=json >"$raw.create" 2>&1; then
        blocked "$name" "$guest" "$(refusal "$raw.create")"
        return
    fi
    # The guest takes up to 120 s to reach the level, then the window.
    left=$((150 + seconds))
    : >"$raw.samples"
    while [ "$left" -gt 0 ]; do
        sleep 5
        left=$((left - 5))
        if mo-host Journal List --Scope "$guest" --Manager User \
            --Unit "mo-screencast-session-$session.service" --Since "$since" \
            --Until "$(date -u +%Y-%m-%dT%H:%M:%SZ)" --Bytes 400000 --output=json >"$raw.journal" 2>&1; then
            jq -r '.Response[].Description.Line' "$raw.journal" | sed -n 's/^.*PQ|//p' >"$raw.samples"
        fi
        if grep -qx end "$raw.samples"; then break; fi
    done
    mo-testbench AppSession Delete --Subject.Guest "$guest" --Subject.Name "$session" >"$raw.delete" 2>&1 ||
        echo "pareto: $session on $guest was not deleted: $(refusal "$raw.delete")" >&2
    if ! grep -qx end "$raw.samples"; then
        blocked "$name" "$guest" "the guest script did not end in time"
    elif grep -q '^refused ' "$raw.samples"; then
        blocked "$name" "$guest" "$(sed -n 's/^refused //p' "$raw.samples")"
    else
        grep -vx end "$raw.samples" |
            "$tool" measure "$name" "$guest" "$width" "$height" "$fps" "$cpu" "$passes" >>"$out/pareto.jsonl" ||
            echo "pareto: the samples of $name were refused" >&2
    fi
}

while read -r line <&3; do
    case $line in
    '' | '#'*) continue ;;
    *[\'\"\{\}]*)
        echo "pareto: a target line holds a quote or a brace: $line" >&2
        exit 2
        ;;
    esac
    # shellcheck disable=SC2086
    set -f -- $line
    [ $# -ge 9 ] || { echo "pareto: a target line has fewer than 9 words: $line" >&2; exit 2; }
    one "$@"
    set +f
done 3<"$targets"
cat "$out/pareto.jsonl"
