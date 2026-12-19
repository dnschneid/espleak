#!/bin/bash
# usage: run.sh <espleak.yaml> <outdir>
# Extracts sensor_update's lambda from espleak.yaml, builds the simulator around it, and runs the test suite.
set -e
P=$(cd "$(dirname "$0")" && pwd)
O=$(mkdir -p "$2" && cd "$2" && pwd)
python3 -I "$P/gen.py" "$1" "$O/lambda.inc"
sed "s|#include \"lambda.inc\"|#include \"$O/lambda.inc\"|" "$P/sim.cpp" > "$O/sim.cpp"
g++ -O2 -Wall -Wextra -Wno-unused-parameter -o "$O/sim" "$O/sim.cpp" 2> "$O/warn.txt" || { cat "$O/warn.txt"; exit 1; }
cat "$O/warn.txt"
for t in backfwd osc still leak drift stilldrift recal burst; do for s in 1 2 3 4 5; do for o in 0 1 2 3 4 5; do
  echo "$t $s $o"; done; done; done | xargs -P16 -n3 "$O/sim" | sort > "$O/out_final.txt"
for a in "6 0.5" "8 0.5" "10 0.5" "15 0.5" "30 0.5" "30 2"; do set -- $a
  for s in 1 2 3 4 5; do for o in 0 1 2 3 4 5; do echo "rate $s $o $1 $2"; done; done |
    xargs -P16 -n5 "$O/sim" | sort > "$O/fin_rate_$1_$2.txt"
done
