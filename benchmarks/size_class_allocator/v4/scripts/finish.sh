#!/usr/bin/env bash
set -euo pipefail
run=$(realpath "$1")
shift
scripts=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$scripts/../../../.." && pwd)
mkdir -p "$run/tmp"
export TMPDIR="$run/tmp" XDG_RUNTIME_DIR="$run/tmp" PYTHONDONTWRITEBYTECODE=1 MPLCONFIGDIR="$run/tmp/mpl" XDG_CACHE_HOME="$run/tmp"
python3 -B "$scripts/summarize.py" "$run"
if [[ -n "${PLOT_PYTHON:-}" ]]; then
    plot="$PLOT_PYTHON"
elif python3 -B -c 'import matplotlib,numpy' 2>/dev/null; then
    plot=python3
else
    plot=$(realpath -s "$repo/../MyCppContainer/build/benchmark-plot-venv/bin/python")
fi
"$plot" -B -c 'import matplotlib,numpy,sys; print(sys.version,matplotlib.__version__,numpy.__version__)' > "$run/environment/plot.txt"
"$plot" -B "$scripts/plot.py" "$run"
python3 -B "$scripts/report.py" "$run"
python3 -B "$scripts/package.py" "$run" "$@"
