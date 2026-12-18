#!/usr/bin/env bash
set -euo pipefail
scripts="$(cd "$(dirname "$0")" && pwd)"
run="$(realpath "$1")"
export TMPDIR="$run/tmp" MPLCONFIGDIR="$run/tmp/mpl" XDG_CACHE_HOME="$run/tmp/cache" PYTHONDONTWRITEBYTECODE=1
mkdir -p "$TMPDIR"
python3 "$scripts/summarize.py" "$run"
if [[ -f "$run/raw/request_traces.csv.gz" && -f "$run/supplemental_manifest.json" ]]; then
    python3 "$scripts/analyze.py" "$run"
fi
plot="${PLOT_PYTHON:-python3}"
if ! "$plot" -c 'import matplotlib,numpy' 2>/dev/null && test -x ../MyCppContainer/build/benchmark-plot-venv/bin/python; then
    plot="$(realpath -s ../MyCppContainer/build/benchmark-plot-venv/bin/python)"
fi
"$plot" "$scripts/plot.py" "$run"
# Use the package script from the directory containing the published reports.
python3 "$scripts/package.py" "$run"
