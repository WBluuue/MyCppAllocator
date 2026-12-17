#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
run=$(realpath "$1")
export PYTHONDONTWRITEBYTECODE=1 TMPDIR="$PWD/build/benchmarks/v1/tmp"
export MPLCONFIGDIR="$TMPDIR/mpl" XDG_CACHE_HOME="$TMPDIR/cache"
mkdir -p "$TMPDIR"
python3 benchmarks/scripts/summarize_v1.py "$run"
plot=${PLOT_PYTHON:-python3}
if ! "$plot" -c 'import numpy, matplotlib' 2>/dev/null && test -x ../MyCppContainer/build/benchmark-plot-venv/bin/python; then
    plot="$(cd ../MyCppContainer/build/benchmark-plot-venv && pwd)/bin/python"
fi
if "$plot" -c 'import numpy,matplotlib;print(numpy.__version__,matplotlib.__version__)' > "$run/environment/plot_versions.txt"; then
    "$plot" benchmarks/scripts/plot_v1.py "$run"
else
    echo 'Plot dependencies unavailable; figures missing' >> "$run/REPORT.md"
fi
bash benchmarks/scripts/package_v1.sh "$run"
