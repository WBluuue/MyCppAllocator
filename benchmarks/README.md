# MyCppAllocator Benchmarks

[English](README.md) · [简体中文](README.zh-CN.md)

The standalone CMake projects compare allocator policies under matched request traces. Start with a version report for results, or use the commands below to collect a new run.

| Single-threaded study | Report | Evidence |
| --- | --- | --- |
| SizeClassAllocator V1 · B1–B8 | [English](size_class_allocator/v1/README.md) · [简体中文](size_class_allocator/v1/README.zh-CN.md) | [Matrix](size_class_allocator/v1/data/experiment_matrix.csv) · [Tables](size_class_allocator/v1/data/) |
| V1 vs V2 · B1–B5 | [English](size_class_allocator/v2/README.md) · [简体中文](size_class_allocator/v2/README.zh-CN.md) | [Matrix](size_class_allocator/v2/data/experiment_matrix.csv) · [Trace replay](size_class_allocator/v2/scripts/analyze.py) |
| V2 vs V3 · B1–B5 | [English](size_class_allocator/v3/README.md) · [简体中文](size_class_allocator/v3/README.zh-CN.md) | [Matrix](size_class_allocator/v3/data/matrix.csv) · [Tables](size_class_allocator/v3/data/) |
| V3 vs V4 · B1–B4 | [English](size_class_allocator/v4/README.md) · [简体中文](size_class_allocator/v4/README.zh-CN.md) | [Matrix](size_class_allocator/v4/data/matrix.csv) · [Tables](size_class_allocator/v4/data/) |

## Layout

- [common/](common/) holds trace generation, clocks and upstream accounting.
- [size_class_allocator/common/](size_class_allocator/common/) connects single-threaded APIs. [v1/](size_class_allocator/v1/) contains the eight experiments, validation and private controls under `variants/`. [v2/](size_class_allocator/v2/) reuses the shared loops in an isolated build. [v3/](size_class_allocator/v3/) compares isolated V2/V3 baselines and four experimental variants. [v4/](size_class_allocator/v4/) compares V3/V4 and six reclamation policy variants.
- [scripts/](scripts/) runs V1 preflight checks, serial measurements, analysis and packaging. Each invocation gets a UTC ID under `build/benchmarks/v1/results/`.

### Planned MultiThreadAllocator studies

MTA V0 is the per-instance mutex baseline. Formal MTA benchmarking starts in
V1 with V0 and V1 measured under the same workloads.

```text
benchmarks/multi_thread_allocator/
├── common/
├── v1/    # V0 vs V1
├── v2/    # V1 vs V2
├── v3/    # V1 vs V3 and V2 vs V3
└── v4/
```

## Measurement and interpretation

Generate requests, slot indices and caller bookkeeping storage before timing. Match request order, original size and alignment, live count, return order and warm-up across controls. The raw allocation loops let pointers escape through `DoNotOptimize` and leave payload bytes untouched. Container workloads write elements and include their own bookkeeping.

- V1 runs each Google Benchmark group in registration order within one process. V2 randomizes case order and gives each repetition its own process. Use only `iteration` rows. Convert `cpu_time` and `real_time` to ns and divide by `units` once. Iteration times are already normalized. Compute throughput per repetition as `1e9 / CPU ns per unit` and then take the median. CV is sample standard deviation divided by the mean.
- For `event_wall_ns`, the inner `steady_clock` mean isolates the event from preparation. Outer CPU and wall times include the harness. Single-operation distributions come from a separate sampler with a preallocated buffer. Keep clock overhead and outliers.
- Measure memory separately. Tracked upstream bytes include inline headers allocated through the probe. Static objects, untracked dynamic metadata and resident-page information are outside that measure. A return to the upstream need not reduce RSS. Keep unknown quantities as `N/A`.
- Pinning a thread leaves its SMT sibling, frequency changes, system load, ASLR and process history uncontrolled. Recheck small gaps across fresh processes and alternate order before attributing them to implementation choices.

## V4 · Final single-thread study

The V4 runner exports V3 from `v3.0.0`, snapshots V4 and builds isolated
E0/L1/L2/L4/L8/KeepNew controls. Each formal speed cell runs in five
independent processes; latency, PMU and tracking use separate passes.

Run from the V4 repository root on the recorded CPU 20 host using the
dependencies in the [V4 report](size_class_allocator/v4/README.md).

```bash
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --finish
```

Full records remain in `build/benchmarks/v4/results/` and the original
`build/benchmarks/v4/MyCppAllocator_V4_Benchmark.zip`.
[Archive checksum](size_class_allocator/v4/data/archive.sha256) · [Environment](size_class_allocator/v4/data/environment.txt).
The report includes archive replay commands and measurement boundaries.

## V3 · Historical study

The V3 study uses a thread CPU clock for speed, independent monotonic
operation samples and separate tracking/PMU passes. Each formal speed case
runs in five independent processes. Traversal excludes construction,
first touch and destruction. The runner exports V2 from `v2.0.0` and uses
V3 headers from the current checkout or an archived source snapshot.

Run from a separate V3 checkout or its archived source snapshot, with CPU
20 allowed and the dependencies described in the [V3 report](size_class_allocator/v3/README.md). Existing
Google Benchmark and plotting packages may be selected using
`BENCHMARK_DIR` and `PLOT_PYTHON`.

```bash
python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --finish
```

Each full run keeps a separate directory in `build/benchmarks/v3/results/`.
The original published archive is `build/benchmarks/v3/MyCppAllocator_V3_Benchmark.zip`.
[Archive checksum](size_class_allocator/v3/data/archive.sha256) · [Environment](size_class_allocator/v3/data/environment.txt).
The reports include instructions to redraw published tables and replay the
archive without repeating the measurement matrix.

## V2 · Historical study

The [V2 runner](size_class_allocator/v2/scripts/run.py) exports V1 from `v1.0.0`, copies the current V2 working tree's headers and tests, then builds each with the same harness. Use a V2 checkout with that tag, Linux, GCC/C++20, CMake 3.20+, Ninja, Catch2 3, Google Benchmark 1.9+, Python 3.12+, taskset and an allowed CPU. Set `CMAKE_PREFIX_PATH` for external packages. Hardware counters use optional perf. Each run gets a directory in `build/benchmarks/v2/results/`.

The first block only redraws published data with NumPy and Matplotlib. The second rebuilds and measures. See [V2 reproduction](size_class_allocator/v2/README.md#reproduction) for trace replay, fresh-process retests, summaries and packaging.

```bash
mkdir -p build/benchmarks/v2/redraw
export MPLCONFIGDIR="$PWD/build/benchmarks/v2/redraw/mpl"
if [[ -z "${PLOT_PYTHON:-}" && -x ../MyCppContainer/build/benchmark-plot-venv/bin/python ]]; then
    export PLOT_PYTHON="$(realpath -s ../MyCppContainer/build/benchmark-plot-venv/bin/python)"
fi
"${PLOT_PYTHON:-python3}" benchmarks/size_class_allocator/v2/scripts/plot.py build/benchmarks/v2/redraw --published
```

```bash
taskset -pc $$
python3 benchmarks/size_class_allocator/v2/scripts/run.py --cpu 20 --smoke
python3 benchmarks/size_class_allocator/v2/scripts/run.py --cpu 20 \
    --repetitions 5 --min-time 0.1 --samples 100000 --perf-passes 16384
```

## V1 · Historical build and run

The remaining build and analysis commands assume V1 headers and 64 classes. Use a separate V1 tree. From the repository root, export the V1 documentation commit (same headers and tests as the tag) to a fresh directory and run the V1 commands there.

```bash
mkdir -p build
if [[ -f ../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build/benchmarkConfig.cmake ]]; then
    export CMAKE_PREFIX_PATH="$PWD/../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
fi
V1_DIR="$(mktemp -d "$PWD/build/v1-source.XXXXXX")"
git archive a12bb891cace1aae43704ca19137c033c7fb7d10 | tar -x -C "$V1_DIR"
cd "$V1_DIR"
```

Alternatively, use `source_snapshot/` in the V1 ZIP. Requirements are Linux, an unprivileged user, Bash, taskset, GCC with C++20, CMake 3.20+, Ninja, Catch2 3, a Release Google Benchmark 1.9+ CMake package and Python 3.10+. Supply an existing package via `CMAKE_PREFIX_PATH` or `-Dbenchmark_DIR` at configure time. CMake also checks `../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build`. Dependencies are external.

Run commands serially. Check `taskset -pc $$` first and explicitly select an allowed CPU if CPU 2 is unavailable. Each runner invocation rebuilds Release, runs the root regression suite, checks workloads, alignment, growth and variants with `bin/validate`, lists cases and performs a dry run. Smoke stops there. Full runs all groups, then summarizes, plots and packages.

```bash
mkdir -p build/benchmarks/v1/tmp
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
cmake -S benchmarks -B build/benchmarks/v1 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build/benchmarks/v1 --parallel 2
bash benchmarks/scripts/run_v1.sh --smoke --cpu 2
bash benchmarks/scripts/run_v1.sh --full --cpu 2 --repetitions 5 --min-time 0.1
```

A single group still runs preflight. Add `--measure-only` to defer analysis. On group failure the runner keeps valid output, continues independent groups and returns a nonzero status. Check `manifest.json` and `logs/benchmark_run.log`.

```bash
bash benchmarks/scripts/run_v1.sh --group B2 --cpu 2
```

## V1 · Analysis and packaging

Enter the ID of a **new measured run** printed by the runner. Keep the published archive unchanged. The combined command tries `PLOT_PYTHON` or system Python, then `../MyCppContainer/build/benchmark-plot-venv/bin/python`. Only plots require NumPy and Matplotlib. Without them the tables and ZIP remain available.

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v1/results/$RUN_ID"
bash benchmarks/scripts/finish.sh "$RUN"
```

For individual steps, set `PLOT_PYTHON` to a Python interpreter with both libraries if needed.

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v1/results/$RUN_ID"
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
export MPLCONFIGDIR="$TMPDIR/mpl" XDG_CACHE_HOME="$TMPDIR/cache"
mkdir -p "$TMPDIR"
python3 benchmarks/scripts/summarize_v1.py "$RUN"
if [[ -z "${PLOT_PYTHON:-}" && -x ../MyCppContainer/build/benchmark-plot-venv/bin/python ]]; then
    export PLOT_PYTHON="$PWD/../MyCppContainer/build/benchmark-plot-venv/bin/python"
fi
"${PLOT_PYTHON:-python3}" benchmarks/scripts/plot_v1.py "$RUN"
bash benchmarks/scripts/package_v1.sh "$RUN"
```

The first full ZIP is `build/benchmarks/v1/MyCppAllocator_V1_Benchmark.zip`. Later packages use distinct suffixes. Check the printed path with `unzip -t` and run `sha256sum -c SHA256SUMS` in the extracted top directory. `REPORT.md` describes that run. The version report under `source_snapshot/` describes the historical baseline.

### Optional retests

Use a fresh full run after summarization, with the original binary directory unchanged. The first script selects CV above 5% when present. The second launches one process per B4 Activate64 variant. Both preserve existing raw retests.

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v1/results/$RUN_ID"
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
python3 benchmarks/scripts/recheck_v1.py "$RUN"
bash benchmarks/scripts/recheck_activation.sh "$RUN"
bash benchmarks/scripts/finish.sh "$RUN"
```

### Optional sanitizer checks

Keep validation binaries separate from the Release measurements.

```bash
mkdir -p build/benchmarks/verification/check
export TMPDIR="$PWD/build/benchmarks/verification"
cmake -S benchmarks -B build/benchmarks/verification -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=g++ -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build build/benchmarks/verification --parallel 2
export ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1
taskset -c 2 build/benchmarks/verification/bin/validate build/benchmarks/verification/check
for app in allocation_bench unpooled_bench growth_bench pool_metadata_bench chunk_policy_bench pmr_container_bench; do
  taskset -c 2 "build/benchmarks/verification/bin/$app" --benchmark_dry_run || break
done
taskset -c 2 build/benchmarks/verification/bin/memory_efficiency > build/benchmarks/verification/check/memory.csv
taskset -c 2 build/benchmarks/verification/bin/latency_bench smoke > build/benchmarks/verification/check/samples.csv
```

## Comparing versions

V1 reads the checkout's `include/`. V2 compares isolated snapshots and exports `raw/request_traces.csv.gz`. Freeze each version in a separate checkout and build tree. Keep the commit, dirty state, source hashes, compiler flags, environment and archive digest. Compare `raw/requests.csv` including slot order because standard library distributions and shuffle can change even with a fixed seed. Compare matched cases, units and timing boundaries with the previous version.
