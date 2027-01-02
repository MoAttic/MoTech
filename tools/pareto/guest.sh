# Runs on the guest, inside an app session. run.sh puts min_passes, seconds, cmd and cmd_path in
# front. The app record reads a brace as a slot, so this file holds none. run.sh joins the lines, so
# every line ends in ; or in a word that opens a block.
emit() ( while IFS= read -r l; do echo "PQ|$l"; done );
ticks() ( set -- $(sed 's/.*) //' /proc/$p/task/$p/stat | cut -d' ' -f12,13) $(sed 's/.*) //' /proc/$p/stat | cut -d' ' -f12,13); printf '%s %s' $(($1+$2)) $(($3+$4)) );
log=$(mktemp); $cmd >"$log" 2>&1 & p=$!;
busy=0; n=0;
while [ $n -lt 120 ] && kill -0 $p 2>/dev/null; do
  sleep 1; n=$((n+1));
  passes=$(grep '^perf: ' "$log" | tail -n 1 | sed -n 's/.* passes=\([0-9]*\).*/\1/p');
  if [ -n "$passes" ] && [ "$passes" -ge "$min_passes" ]; then busy=1; break; fi;
done;
if [ $busy = 0 ]; then
  echo "PQ|refused no second in the level: $(grep -v '^perf: ' "$log" | tail -n 1 | cut -c1-200)";
else
  sleep 3;
  from=$(grep -c '^perf: ' "$log"); start=$(ticks); i=0; gpu="";
  while [ $i -lt $seconds ]; do
    sleep 1; i=$((i+1));
    if command -v nvidia-smi >/dev/null; then gpu="$gpu $(nvidia-smi --query-gpu=utilization.gpu --format=csv,noheader,nounits | head -n 1)"; fi;
  done;
  to=$(grep -c '^perf: ' "$log"); end=$(ticks);
  (
    echo "version $($cmd_path --version 2>/dev/null | head -n 1)";
    echo "hz $(getconf CLK_TCK)";
    echo "ticks_start $start"; echo "ticks_end $end";
    for g in $gpu; do echo "gpu $g"; done;
    grep '^perf: ' "$log" | sed -n "$((from+1)),$to p";
  ) | emit;
fi;
kill $p 2>/dev/null; rm -f "$log"; echo "PQ|end"; sleep 30
