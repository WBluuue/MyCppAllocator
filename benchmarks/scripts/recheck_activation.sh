#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
run=$(realpath "$1")
cpu=$(python3 -c 'import sys,json;print(json.load(open(sys.argv[1]))["cpu"])' "$run/manifest.json")
test "$(id -u)" -ne 0
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
for arm in Array OptionalLazy UniquePtrLazy; do
    out="$run/raw/isolated_B4_$arm.json"
    test ! -e "$out"
    taskset -c "$cpu" build/benchmarks/v1/bin/pool_metadata_bench \
        --benchmark_filter="^B4/$arm/Activate/Classes/64$" \
        --benchmark_repetitions=5 --benchmark_min_time=0.1s \
        --benchmark_out_format=json --benchmark_out="$out" > "$run/logs/isolated_B4_$arm.log" 2>&1
done
python3 - "$run" <<'PY'
import sys,json,statistics as st,csv
from pathlib import Path
p=Path(sys.argv[1])
with (p/'processed/isolated_B4.csv').open('w') as out:
    w=csv.writer(out)
    w.writerow(['arm','median_ns','cv'])
    for arm in ['Array','OptionalLazy','UniquePtrLazy']:
        times=[v['event_ns'] for v in json.loads((p/f'raw/isolated_B4_{arm}.json').read_text())['benchmarks'] if v['run_type']=='iteration']
        assert len(times)==5
        w.writerow([arm,st.median(times),st.stdev(times)/st.mean(times)])
PY
cat "$run/processed/isolated_B4.csv"
