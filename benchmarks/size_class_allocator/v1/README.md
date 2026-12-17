# SizeClassAllocator V1 — Performance Study

[English](README.md) · [简体中文](README.zh-CN.md)

[Benchmark overview](../../README.md) · [Experiment matrix](data/experiment_matrix.csv) · [Case statistics](data/benchmark_summary.csv) · [Source hashes](data/source.sha256)

## Overview

V1 handles small requests with 64 growable pools in an array. An alignment-aware calculation selects an 8 B step up to 512 B, with alignment up to 64 B. Each pool reuses returned blocks before advancing its bump pointer. Chunks are lazy. A vector owns larger or over-aligned allocations. The same core serves direct calls and a PMR adapter.

Three results guide the next design. In Random batches, class rounding cost less than 4% of live block bytes, yet the smaller batch used only a fifth of upstream capacity. In Mixed Churn, Direct beat StdPool at the median and trailed at P99. For unpooled returns, record position mattered increasingly as the live set grew.

| Group | Question | Formal coverage |
| --- | --- | ---: |
| B1 | How do request order and reuse affect pair cost? | 105 cases |
| B2 | How does linear lookup scale? | 96 cases |
| B3 | What happens at chunk and descriptor boundaries? | 16 cases |
| B4 | What does lazy pool construction save? | 42 cases |
| B5 | How do chunk policies trade space for time? | 72 cases |
| B6 | Which differences survive in PMR containers? | 96 cases |
| B7 | Where does capacity go? | 193 traces, 1,925 snapshots |
| B8 | How do tails differ from typical operations? | 34 series including the timer |

All groups completed. B1–B6 had 427 cases and 2,135 formal repetitions. We keep the 75 additional repetitions separate. B8 contains 2,580,000 operation samples and 100,000 empty timer samples. The Release regression passed 106/106. The separate sanitizer build completed validation, B1–B6 dry runs, B7 and a short B8 run without reported diagnostics.

## Experimental environment

| Setting | Recorded value |
| --- | --- |
| CPU | Intel Core i9-14900HX · x86-64 · taskset CPU 2 · SMT sibling 3 |
| OS | Arch Linux · Linux 6.18.64-1-lts |
| Power | powersave · SMT on · Turbo allowed |
| Toolchain | GCC 16.2.1 · libstdc++ 20260810 · CMake 4.5.1 · Ninja 1.13.2 |
| Build | Google Benchmark 1.9.4 · Release `-O3 -DNDEBUG -std=c++20 -Wall -Wextra -Wpedantic` |
| Run | `20261217T154356_286711Z` · seed 42 · 5 repetitions · `--benchmark_min_time=0.1s` |
| Measurement HEAD | `allocator/v1` · `0fb4790ce5169568ef59d172418221df681f8a9a` · dirty |
| Published baseline | `v1.0.0` · `3adf7d28d0d3fba9cb6058dee910f8f78d6d35e1` |

The suite was untracked during measurement. Both tracked diffs were empty. All 38 files in the measurement manifest match the tag, including production, tests and benchmark inputs. Commit `1ce129b` added the suite and delivery tools. [Environment and archive provenance](data/environment.txt)

## Methodology

**Controls.** Direct calls SizeClassAllocator. PMR, StdPool and NewDelete call through `memory_resource` using SizeClassResource, `unsynchronized_pool_resource` and `new_delete_resource()`. The latter backs the other allocators. StdPool reported `max_blocks_per_chunk=16384` and `largest_required_pool_block=4096`. FixedPool matches physical block size, pool alignment, capacity and Growable policy.

**Traces.** [Workload generation](../../common/workload.hpp) uses `mt19937(42)` to prepare 4,096 requests and replacement indices. Sizes and alignments below are in bytes. Every return uses the original request. [Mapped histogram](data/workload_histograms.csv) uses class 0 for unpooled requests.

- Fixed repeats one of 8/8, 24/8, 64/8, 64/64, 256/16 or 512/64. Unpooled repeats 4096/16.
- Uniform cycles through 8/8, 16/16, 24/8, 32/32, 64/64, 96/32, 256/16 and 512/64. ShuffledUniform permutes the same multiset.
- Random samples 1–512 uniformly and chooses among seven power-of-two alignments from 1 to 64. Mapped classes have unequal frequencies. Mixed replaces about 10% with unpooled requests. The trace contains 420 such requests, split into 152 × 513/8, 139 × 4096/16 and 129 × 32/128.

**Timing.** Groups ran serially in separate processes, cases in registration order. The 0.1 s setting calibrates iterations. B1–B6 report the median of five repetition means unless stated otherwise. A pair is one allocation and return, or one replacement. CPU ns/pair measures loop cost. Real time is elapsed wall time. Throughput is the median of per-repetition rates. [Matched ratios](data/comparison_summary.csv) divide baseline time by candidate time. Values above 1 favor the candidate. Baselines are Direct for B1–B3, Array for B4, Hybrid for B5 and PMR for B6.

For B2 individual events and lookup, B3, and B4 construction, destruction and activation, read `event_ns`. It times the inner operation with a steady clock. Outer CPU and real times include state preparation. B8 retains individual intervals. No timer cost was subtracted.

**Retests.** [12 cases](data/recheck.csv) exceeded 5% CV. Each had five more repetitions in a second pass grouped by executable. Direct first allocation and FixedPool allocation 65 still exceeded 5% (12.27% and 6.26%). Three separate B4 processes added 15 more repetitions. These checks do not replace the main estimates.

## B1 — Allocation microbenchmark

Interleaved Warm immediately returns each allocation. Batch Warm allocates the first N requests and drains FIFO. Both replay one pass before timing. Batch Cold starts a fresh allocator per iteration and excludes construction, destruction and caller buffer setup. The first chunk request and individual returns are timed. Cold describes pool capacity only. NewDelete has no private pool and unpooled requests can still reach the upstream after warming.

Churn fills N live slots, pre-runs a replacement pass and then returns and replaces one selected slot per pair. Final cleanup is excluded. Interleaved and Churn process 4,096 pairs per iteration. Batch and Cold process N. The last column uses a matched standalone pool where available.

| Mode · trace · N (CPU ns/pair) | Direct | PMR | StdPool | NewDelete | FixedPool |
| --- | ---: | ---: | ---: | ---: | ---: |
| Interleaved · Fixed64A8 · 4096 | 2.16 | 2.58 | 12.91 | 7.25 | 0.42 |
| Interleaved · Uniform · 4096 | 2.12 | 2.53 | 13.90 | 7.75 | — |
| Interleaved · ShuffledUniform · 4096 | 2.20 | 2.56 | 20.98 | 9.70 | — |
| Interleaved · Random · 4096 | 2.20 | 2.55 | 22.36 | 8.88 | — |
| Cold · Fixed64A8 · 4096 | 4.81 | 4.48 | 15.71 | 20.39 | — |
| Batch · Fixed64A8 · 4096 | 2.72 | 3.72 | 12.73 | 17.19 | 3.35 |
| Churn · Mixed · 256 | 5.89 | 6.92 | 33.80 | 13.83 | — |
| Churn · Mixed · 4096 | 11.62 | 12.72 | 43.14 | 15.46 | — |

![B1 · CPU ns/pair](figures/B1_pairs.png)

The single-address FixedPool loop is highly optimizable. Its 0.42 ns/pair cannot predict one isolated allocation. In the warm 4,096-block batch Direct led FixedPool. Shuffling changed StdPool more than Direct. Increasing Mixed Churn from 256 to 4,096 live objects nearly doubled Direct's cost. The PMR path may be devirtualized. This comparison cannot isolate virtual dispatch.

## B2 — Unpooled allocation and lookup

| Request (CPU ns/pair) | Direct | PMR | StdPool | NewDelete |
| --- | ---: | ---: | ---: | ---: |
| 513/8 | 9.42 | 9.05 | 13.92 | 7.35 |
| 4096/16 | 23.65 | 23.81 | 12.57 | 21.49 |
| 65536/64 | 22.23 | 22.10 | 25.93 | 20.50 |
| 32/128 | 10.02 | 9.36 | 14.61 | 7.87 |

At 4096/16 Direct took 23.82 wall ns to allocate and 16.47 wall ns to return in separate clocked trials. Adding those intervals would count the clock twice and mix scopes with the pair table. StdPool can pool requests that bypass V1.

The lookup trial restores N live 4096/16 records after every event. A mirror tracks move-and-pop order. First, Middle and Last use indices 0, N/2 and N−1. Random uses precomputed indices. The theoretical probe count is the index plus one. Slots reuses one aligned hole in preallocated storage as a mechanism control.

| Position · trace · N (wall ns/return) | Direct | Slots |
| --- | ---: | ---: |
| Last · Lookup4096A16 · 64 | 29.31 | 28.44 |
| Last · Lookup4096A16 · 256 | 77.92 | 70.14 |
| Last · Lookup4096A16 · 1024 | 241.29 | 228.58 |
| First · Lookup4096A16 · 1024 | 16.36 | 12.41 |
| Middle · Lookup4096A16 · 1024 | 127.88 | 121.72 |
| Random · Lookup4096A16 · 1024 | 137.54 | 121.51 |

![B2 · 4096/16](figures/B2_lookup.png)

Both upstreams show position-sensitive growth. Removing a known record takes O(1) metadata operations, but finding it takes O(N) in the worst case. Slots still includes lookup, ownership transfer and return bookkeeping. These data do not establish a constant cost per probe.

## B3 — FixedBlockPool growth

Each sample starts with a fresh allocator prepared outside the clock. The 64/8 request maps to a 64 B block aligned to 64 B, with 64 blocks per chunk. Ordinal 0 denotes a preloaded free list.

| Path · request · ordinal (wall ns/allocation) | Direct | FixedPool |
| --- | ---: | ---: |
| Reuse · Fixed64A8 · 0 | 12.26 | 11.30 |
| Bump · Fixed64A8 · 2 | 11.92 | 11.50 |
| First · Fixed64A8 · 1 | 30.73 | 30.28 |
| Growth · Fixed64A8 · 65 | 34.33 | 32.46 |
| Growth · Fixed64A8 · 129 | 31.43 | 30.59 |
| Growth · Fixed64A8 · 193 | 31.68 | 30.58 |
| Metadata · Fixed64A8 · 257 | 40.97 | 39.01 |
| Metadata · Fixed64A8 · 513 | 52.32 | 54.63 |

![B3 · Fixed64A8](figures/B3_growth.png)

Allocation 257 needs chunk 5, beyond the 4 inline `SmallVector` descriptors. Allocation 513 needs chunk 9, beyond the initial heap capacity of 8. Source inspection establishes the doubling rule and `validate` checks upstream counts. Both events include the chunk request and metadata growth. Subtracting an earlier refill cannot isolate descriptor movement.

## B4 — Pool metadata management

Array is production V1. OptionalLazy constructs pools on demand in embedded slots. UniquePtrLazy allocates each pool separately on first use. All [experimental variants](variants/policies.hpp) accept pooled traces only. Activation allocates one block from each of the first N classes after allocator construction, including initial chunks.

| Variant | sizeof (B) | Extra pool payload (B), 64 active | Construct (wall ns) | Destroy (wall ns) | Empty lifecycle (CPU ns) | Activate 1 (wall ns) | Random warm (CPU ns/pair) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Array | 16,928 | 0 | 121.89 | 38.79 | 147.47 | 30.37 | 2.38 |
| OptionalLazy | 17,440 | 0 | 67.38 | 22.94 | 70.33 | 28.55 | 2.04 |
| UniquePtrLazy | 544 | 16,896 | 13.62 | 30.53 | 27.99 | 32.68 | 2.10 |

[Metadata by active count](data/metadata.csv) shows 264 B per FixedBlockPool. UniquePtrLazy reaches 17,440 B with all pools, before heap overhead. OptionalLazy pays for all slots even when empty. UniquePtrLazy changes placement, indirection and construction together. The last column measures Interleaved. The figure also includes Batch and Churn.

![B4 · 1 / 8 / 16 / 32 / 64](figures/B4_metadata.png)

| Activate64 | Main (wall µs/batch) | Main CV | Separate process (wall µs/batch) | Separate CV |
| --- | ---: | ---: | ---: | ---: |
| Array | 18.086 | 2.52% | 18.540 | 4.90% |
| OptionalLazy | 1.710 | 0.37% | 18.598 | 4.08% |
| UniquePtrLazy | 2.589 | 0.96% | 2.489 | 1.65% |

OptionalLazy's apparent advantage over Array disappeared in the [fresh processes](data/isolated_B4.csv). A low within-process CV can coexist with systematic differences between runs. The cause is unresolved. The panels below use separate axes for activation and the B8 latency comparison.

![B4 Activate64 · B8 MixedChurn](figures/sensitivity.png)

## B5 — Chunk capacity policy

FixedCount takes 64 blocks. FixedBytes takes `floor(4096 / block_size)`. Production Hybrid enforces a minimum of 16 on FixedBytes. The controls retain the eager array, mapping and pool algorithm. Cold covers 8, 64, 256 and 512 B at 16, 64, 256 and 4,096 objects. [Time and space](data/time_space.csv) joins independent runs. Cold and warm storage columns describe one fill from empty, excluding repeated warm cycles.

| Mode · trace · N (CPU ns/pair) | Hybrid | FixedBytes | FixedCount |
| --- | ---: | ---: | ---: |
| Cold · Fixed512A64 · 16 | 21.35 | 21.67 | 20.43 |
| Cold · Fixed512A64 · 4096 | 67.92 | 70.41 | 63.79 |
| Batch · Fixed512A64 · 4096 | 4.86 | 4.79 | 3.94 |
| Cold · ShuffledUniform · 4096 | 16.17 | 15.86 | 3.58 |
| Batch · ShuffledUniform · 4096 | 3.37 | 3.42 | 3.54 |
| Churn · ShuffledUniform · 4096 | 3.42 | 3.69 | 3.63 |
| Churn · Random · 256 | 2.91 | 3.08 | 3.13 |

For 16 × 512 B, FixedCount retained 32 KiB at 25% utilization. Hybrid and FixedBytes each retained 8 KiB at 100% with one and two chunks respectively. At 4,096 objects all three retained 2 MiB, with 64, 256 and 512 upstream calls for FixedCount, Hybrid and FixedBytes respectively.

**FixedCount was fastest for cold ShuffledUniform.** For 516,096 B requested, it used 64 chunks and 516,096 B peak and retained. Hybrid and FixedBytes used 96 and 128 chunks respectively, both peaking and retaining 523,392 B. Each chunk required one upstream call. Warm results clustered around 3.4–3.5 ns/pair. The large cold gap remains unexplained and needs an order-controlled independent retest.

![B5 · Hybrid / FixedBytes / FixedCount](figures/B5_policy.png)

## B6 — PMR containers

Only the resource changes. Identical shuffled integer inputs drive `std::pmr::vector<int>`, `list<int>` and `unordered_map<int,int>`. Strings use repeated characters. Times cover the whole workload including element work, moves, allocations and returns. Fresh containers include construction and destruction. Reuse, Clear and Churn keep the container alive outside timing. Front-end allocation counts come from a separate probe.

| Mode · container · N (CPU ns/workload) | PMR | StdPool | NewDelete |
| --- | ---: | ---: | ---: |
| Push · Vector · 1024 | 578.21 | 658.18 | 607.44 |
| Reserve · Vector · 1024 | 428.46 | 427.23 | 431.79 |
| Reuse · Vector · 1024 | 414.28 | 418.67 | 420.08 |
| Build · List · 1024 | 4629.58 | 16313.64 | 19297.61 |
| Clear · List · 1024 | 4611.12 | 16063.12 | 19195.54 |
| Churn · List · 1024 | 5632.56 | 20665.19 | 10519.85 |
| Build · Map · 1024 | 10284.29 | 22033.26 | 26790.59 |
| Reserve · Map · 1024 | 7496.35 | 18511.97 | 22056.56 |
| Churn · Map · 1024 | 9745.31 | 25582.70 | 14348.63 |
| Assign · String · 8 | 2.17 | 2.16 | 2.14 |
| Assign · String · 32 | 6.54 | 18.59 | 11.36 |
| Assign · String · 1024 | 17.11 | 19.37 | 13.21 |
| Append · String · 1024 | 562.13 | 609.96 | 572.45 |

- **Vector.** Push, Reserve and Reuse issued 11, 1 and 0 allocation requests respectively. Reserve includes `reserve`. Reuse clears and refills. Sized uses `assign(n,42)` and does different element work.
- **List.** Build destroys a fresh list. Clear keeps the list and frees its nodes. Churn performs 1,024 front removals and back insertions. Each workload issues 1,024 node requests. PMR led in all three here.
- **Map.** At `max_load_factor=1`, Build and Reserve ended with 1,109 and 1,031 buckets and 1,031 and 1,025 requests respectively. Churn performed 1,024 erase/emplace pairs with 1,109 buckets unchanged. The rehash flag compares initial and final bucket counts, including reserve. NewDelete beat StdPool in Churn.
- **String.** Empty capacity was 15 here. Assigning 8 B stayed inline, 32 B made one small request and 1,024 B required unpooled storage in V1. Appending 1,024 characters individually issued seven requests. NewDelete led the long assignment. SSO and bucket policies depend on the library.

![B6 · PMR containers](figures/B6_containers.png)

## B7 — Memory efficiency

A separate tracking resource wraps new/delete. Requested bytes sum original live sizes. Live block bytes sum mapped sizes, counting unpooled requests as `max(1, bytes)`. Internal fragmentation equals block bytes minus requested bytes, divided by block bytes for the rate. Utilization divides requested bytes by outstanding upstream bytes. Undefined ratios and unknown standard allocator block sizes are `N/A`.

| Direct batch | Requested B | Block B | Waste B | Waste / block | Full and peak B | Retained B | Utilization |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Uniform 4096 | 516,096 | 516,096 | 0 | 0% | 523,392 | 523,392 | 98.61% |
| Random 256 | 64,214 | 66,640 | 2,426 | 3.64% | 320,016 | 320,016 | 20.07% |
| Random 4096 | 1,046,298 | 1,086,232 | 39,934 | 3.68% | 1,247,968 | 1,247,968 | 83.84% |
| Mixed 4096 | 1,584,584 | 1,620,968 | 36,384 | 2.24% | 1,759,352 | 1,107,904 | 90.07% |

At N=256 Random touched 62 classes and allocated 62 chunks. Of 320,016 B outstanding, 253,376 B lay outside live blocks. At N=4096 all 64 classes shared demand across 230 chunks. This separates unused chunk space from rounding loss. Mixed returns its unpooled storage individually.

[Memory snapshots summarized by trace](data/memory_summary.csv) come from sampling empty, full, half returned, fully drained and released states. Churn samples every 256 replacements through 8,192. Its summary uses the final live state. Direct Mixed Churn at 4,096 had 3,204,176 B cumulative upstream requests, 1,958,752 B peak and 1,909,664 B outstanding at the last replacement. `chunks` excludes unpooled calls. All 193 traces ended at 0 tracked bytes after release. NewDelete only observes the drained state.

![B7 · upstream bytes](figures/B7_memory.png)

## B8 — Latency distribution

The independent sampler times one operation with `steady_clock` and a compiler barrier. It preallocates samples, uses the same prepared traces and retains every value. Percentiles use nearest rank, the sorted element at `ceil(p × count)` with ranks starting at 1. Fixed, ShuffledUniform and Random measure a warm pair. MixedChurn measures a replacement at 4,096 live blocks. Unpooled times each side of 4096/16 separately. Growth times a single allocation in a freshly prepared state.

| Event (wall ns) | Samples | Mean | P50 | P95 | P99 | P99.9 | Max |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Empty timer | 100,000 | 9.83 | 10 | 11 | 11 | 12 | 170 |
| Direct · MixedChurn | 100,000 | 27.97 | 20 | 93 | 131 | 166 | 4,099 |
| PMR · MixedChurn | 100,000 | 28.23 | 20 | 95 | 134 | 164 | 3,581 |
| StdPool · MixedChurn | 100,000 | 57.13 | 56 | 76 | 85 | 145 | 4,509 |
| NewDelete · MixedChurn | 100,000 | 29.64 | 24 | 57 | 121 | 185 | 7,332 |
| Direct · Growth65 | 10,000 | 37.90 | 37 | 49 | 51 | 53 | 2,775 |
| Direct · Growth257 | 10,000 | 49.45 | 48 | 57 | 67 | 86 | 3,770 |
| Direct · Growth513 | 10,000 | 59.59 | 57 | 77 | 84 | 94 | 256 |

**The ranking reverses.** Direct's MixedChurn P50 was 20 ns against StdPool's 56 ns. By P99 the figures were 131 and 85 ns. The CCDF shows the fraction exceeding each threshold. The trace shows only the first 1,000 replacements. [All latency series](data/latency_summary.csv) include the maxima. No spike was attributed to a specific cause.

![B8 · CCDF, histogram, trace and growth](figures/B8_latency.png)

## Limitations

- One thread on one host, with a shared physical core, frequency scaling, Turbo, SMT and ASLR. System load, allocator caches, case order and process history may affect results. The synthetic traces do not model general object lifetimes.
- Timed loops include indexing and bookkeeping. PMR dispatch and container growth depend on compiler and library behavior. No hardware counters or assembly analysis establish microarchitectural causes.
- Near the empty clock cost, small differences are hard to interpret. Beyond P99.9 each growth series has only about 10 observations. Conditional event percentiles cannot be combined directly into workload P99.
- The tracker misses vector and SmallVector heap metadata, its own storage and heap overhead. Unknown bytes remain unmeasured. Metadata capacity can survive `release()`. Upstream totals cannot establish RSS or bytes returned to the OS.

## Reproduction

Use the [build requirements and retest commands](../../README.md). To reproduce the measured sources from a Git checkout, export the tag into a new directory. Alternatively start from the archive's `source_snapshot/`. The tagged suite uses its original documentation layout.

```bash
if [[ -f ../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build/benchmarkConfig.cmake ]]; then
    export CMAKE_PREFIX_PATH="$PWD/../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
fi
if [[ -x ../MyCppContainer/build/benchmark-plot-venv/bin/python ]]; then
    export PLOT_PYTHON="$PWD/../MyCppContainer/build/benchmark-plot-venv/bin/python"
fi
mkdir -p build
V1_TREE="$(mktemp -d "$PWD/build/v1-source.XXXXXXXX")"
git archive v1.0.0 | tar -x -C "$V1_TREE"
cd "$V1_TREE"
```

From the selected root, run a smoke test and full measurement. A separate command runs just B2.

```bash
mkdir -p build/benchmarks/v1/tmp
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
cmake -S benchmarks -B build/benchmarks/v1 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build/benchmarks/v1 --parallel 2
bash benchmarks/scripts/run_v1.sh --smoke --cpu 2
bash benchmarks/scripts/run_v1.sh --full --cpu 2 --repetitions 5 --min-time 0.1
```

```bash
bash benchmarks/scripts/run_v1.sh --group B2 --cpu 2
```

Full and single-group runs include analysis. To run those steps manually on a new `--measure-only` result, enter its ID below. Use a plotting interpreter with NumPy and Matplotlib.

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

The original local results remain in `build/benchmarks/v1/results/20261217T154356_286711Z/`. The ZIP and full latency stream stay outside Git. Verify [raw digests](data/raw.sha256) relative to the extracted archive root. The historical ZIP is `build/benchmarks/v1/MyCppAllocator_V1_Benchmark.zip`, SHA-256 `3124a814039907735c13723198ebdd17fec41d8081c59be6af5ea8428b352bc7`. New measurements get their own IDs and hashes.

## Conclusions and future work

V1 serves warm small requests cheaply on this trace. Sparse classes, linear unpooled lookup and Mixed Churn tails expose separate costs. V2 will investigate fewer grouped classes to reduce pool metadata and underused chunk capacity. Wider gaps may increase internal fragmentation. Compare mapping cost, rounding loss and utilization together. V3 will study page-local allocation, V4 page reclamation, and later work will address multithreading separately.
