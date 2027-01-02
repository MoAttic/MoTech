# Pareto cycle

One run of `run.sh` starts each target on its guest, measures a window inside a level and writes one
line of JSON for each target to `<out>/pareto.jsonl`. The head of [run.sh](run.sh) gives its command
line and the form of the targets file. The guests, sizes, budgets and program commands are in that
file, which the caller owns.

```sh
cmake --build <tree> --target motech_pareto
sh tools/pareto/run.sh <tree>/tools/pareto/motech_pareto <targets file> <out folder>
```

## What a measured line says

- `fps` and `frame_ms` are the mean over the window. `p99_ms_worst_second` is the largest 99th
  percentile of any one second, not the 99th percentile of the window.
- `gap_ms` is `frame_ms` less `target_ms`, and 0 when the target is met.
- `cpu_ms_per_picture` is the processor time of all threads. A target with a processor budget also
  gets `cpu_gap_ms`.
- `contributors` splits the frame in two parts that add up to `frame_ms`: the frame thread on the
  processor and off it. `over_ms` gives each part of the gap in proportion to its time, so the parts
  add up to `gap_ms`. `max_win_pct` is the most of the gap that the part can give back.
- `display` is the size of the display of the session. The size that the program draws at follows
  from its own command.

A finer split than these two parts needs a profile build on the guest.

## What a program must do

It prints one line a second on stderr that starts with `perf: ` and holds `pictures=`, `ms_avg=`,
`ms_p99=`, `ms_max=`, `passes=` and `peak_mib=`. It answers `--version`. It reaches a level by itself
from its command line.
