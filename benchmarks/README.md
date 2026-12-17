# MyCppAllocator Benchmarks

[English](README.md) · [简体中文](README.zh-CN.md)

This standalone CMake project compares allocator policies under matched request traces. Start with a version report for results, or use the commands below to collect a new run.

| Single-threaded study | Report | Evidence |
| --- | --- | --- |
| SizeClassAllocator V1 · B1–B8 | [English](size_class_allocator/v1/README.md) · [简体中文](size_class_allocator/v1/README.zh-CN.md) | [Matrix](size_class_allocator/v1/data/experiment_matrix.csv) · [Tables](size_class_allocator/v1/data/) |

## Layout

- [common/](common/) holds trace generation, clocks and upstream accounting.
- [size_class_allocator/common/](size_class_allocator/common/) connects single-threaded APIs. [v1/](size_class_allocator/v1/) contains the eight experiments, validation and private controls under `variants/`. Later versions can share the workload code. Concurrent allocators will have a separate study.
- [scripts/](scripts/) runs preflight checks, serial measurements, analysis and packaging. Each invocation gets a UTC ID under `build/benchmarks/v1/results/`.

## Measurement and interpretation

Generate requests, slot indices and caller bookkeeping storage before timing. Match request order, original size and alignment, live count, return order and warm-up across controls. The raw allocation loops let pointers escape through `DoNotOptimize` and leave payload bytes untouched. Container workloads write elements and include their own bookkeeping.

- Google Benchmark runs each group in one process, in registration order. Use only `iteration` rows. Convert `cpu_time` and `real_time` to ns and divide by `units` once. Iteration times are already normalized. Compute throughput per repetition as `1e9 / CPU ns per unit` and then take the median. CV is sample standard deviation divided by the mean.
- For `event_wall_ns`, the inner `steady_clock` mean isolates the event from preparation. Outer CPU and wall times include the harness. Single-operation distributions come from a separate sampler with a preallocated buffer. Keep clock overhead and outliers.
- Measure memory separately. Tracked upstream bytes exclude untracked metadata, allocator headers and resident-page information. A return to the upstream need not reduce RSS. Keep unknown quantities as `N/A`.
- Pinning a thread leaves its SMT sibling, frequency changes, system load, ASLR and process history uncontrolled. Recheck small gaps across fresh processes and alternate order before attributing them to implementation choices.

## Build and run

Use the repository root or `source_snapshot/` in an extracted ZIP. Requirements are Linux, an unprivileged user, Bash, taskset, GCC with C++20, CMake 3.20+, Ninja, Catch2 3, a Release Google Benchmark 1.9+ CMake package and Python 3.10+. Supply an existing package via `CMAKE_PREFIX_PATH` or `-Dbenchmark_DIR` at configure time. CMake also checks `../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build`. Dependencies are external.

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

## Analysis and packaging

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

The suite uses the checkout's `include/`. Freeze each version in a separate checkout and build tree. Keep the commit, dirty state, source hashes, compiler flags, environment and archive digest. Compare `raw/requests.csv` including slot order because standard library distributions and shuffle can change even with a fixed seed. Compare matched cases, units and timing boundaries with the previous version.
