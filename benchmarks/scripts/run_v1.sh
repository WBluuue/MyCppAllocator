#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export GIT_OPTIONAL_LOCKS=0 PYTHONDONTWRITEBYTECODE=1
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
mkdir -p "$TMPDIR"
export MPLCONFIGDIR="$TMPDIR/mpl" XDG_CACHE_HOME="$TMPDIR/cache"
exec python3 benchmarks/scripts/runner.py "$@"
