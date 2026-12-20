#!/bin/bash
# usage: run2.sh <espleak.yaml> <outdir>
# Two-sensor version of run.sh: extracts sensor_update, sensor_fault and sensor_flow, builds sim2, and runs the healthy
# suite plus injected faults on each sensor.
set -e
P=$(cd "$(dirname "$0")" && pwd)
O=$(mkdir -p "$2" && cd "$2" && pwd)
for f in sensor_update sensor_fault sensor_flow; do python3 -I "$P/gen.py" "$1" "$O/$f.inc" $f > /dev/null; done
cp "$P/sim2.cpp" "$O/sim2.cpp"
g++ -O2 -Wall -Wextra -Wno-unused-parameter -Wno-parentheses -o "$O/sim2" "$O/sim2.cpp" 2> "$O/warn.txt" || { cat "$O/warn.txt"; exit 1; }
cat "$O/warn.txt"
for t in backfwd osc still leak drift recal burst; do for s in 1 2 3 4 5; do for o in 0 1 2 3 4 5; do
  echo "$t $s $o"; done; done; done | xargs -P16 -n3 "$O/sim2" | sort > "$O/healthy.txt"
for s in 1 2 3 4 5; do for o in 0 1 2 3 4 5; do echo "rate $s $o"; done; done | xargs -P16 -n3 "$O/sim2" | sort > "$O/rate.txt"
for f in stuck noise10 collapse dead drop weak; do for which in 0 1; do for s in 1 2 3 4 5; do for o in 0 1 2 3 4 5; do
  echo "fault $s $o $f $which"; done; done; done; done | xargs -P16 -n5 "$O/sim2" | sort > "$O/faults.txt"
for which in 0 1 2; do for s in 1 2 3 4 5; do for o in 0 1 2 3 4 5; do
  echo "deadrec $s $o - $which"; done; done; done | xargs -P16 -n5 "$O/sim2" | sort > "$O/deadrec.txt"
for which in 0 1; do for s in 1 2 3 4 5; do for o in 0 1 2 3 4 5; do
  echo "disabled $s $o - $which"; done; done; done | xargs -P16 -n5 "$O/sim2" | sort > "$O/disabled.txt"
