# SizeClassAllocator V2 — Grouped Size Classes

[English](README.md) · [简体中文](README.zh-CN.md)

[Experiment matrix](data/experiment_matrix.csv) · [Speed statistics](data/benchmark_summary.csv) · [Memory comparison](data/memory_comparison.csv) · [Latency statistics](data/latency_summary.csv) · [Perf counters](data/perf_summary.csv)

[Memory breakdown](data/memory_breakdown.csv) · [Conditional latency](data/conditional_latency.csv) · [Secondary analysis](scripts/analyze.py) · [Plotting](scripts/plot.py)

## Overview

V2 reduces 64 fixed-step pools to 20 grouped pools. Sizes remain multiples of 8 B through 64 B, then progress in steps of 16 B through 128 B, 32 B through 256 B and 64 B through 512 B. Alignment-aware rounding precedes a 64-entry `uint8_t` lookup table generated at compile time. The maximum pooled alignment remains 64 B. Both versions share FixedBlockPool, the capacity policy `max(16,4096/block_size)`, unpooled ownership and the PMR adapter.

The principal benefit is reduced capacity duplication across sparse classes. At 256 live MixedAlignment requests, tracked upstream bytes fall from 320,016 to 136,728. At 16,384 live requests the ordering reverses, from 4,506,392 to 4,580,672. Object size falls from 16,928 to 5,312 B. Warm pair cost is generally similar. Cold batches and MixedBypass tails expose workload-dependent regressions and large unresolved effects.

| Study | Coverage | Processes / records |
| --- | --- | ---: |
| B1 mapping | 52 cases | 260 speed + 260 perf |
| B2 memory | 80 conditions | 400 traces, 3,280 snapshots |
| B3 pairs | 114 cases | 570 speed |
| B3 latency | 24 operation series + 2 timers | 130 formal processes |
| B4 lifecycle | 14 cases | 70 speed |
| B5 containers | 60 cases | 300 speed |

The main speed matrix contains 240 cases and 1,200 independent processes. Automatic retests cover 125 cases and 625 further processes. A targeted pass covers 34 cases and 170 further speed processes, plus 40 latency processes. Retest selections can overlap. Formal latency has 12,000,000 operation samples and 1,000,000 timer samples. With the targeted pass the totals are 15,000,000 and 2,000,000. All measured groups completed.

## Environment and source provenance

| Setting | Recorded value |
| --- | --- |
| CPU | Intel Core i9-14900HX, x86-64, 24 cores / 32 threads |
| Affinity | Logical CPU 20, E-core, sibling list 20 |
| Cache on CPU 20 | L1D 32 KiB, L1I 64 KiB, L2 4 MiB shared by 20–23, L3 36 MiB |
| Memory | 16,356,089,856 B RAM; 5,074,178,048 B available at preflight |
| OS | Arch Linux, kernel 6.18.64-1-lts |
| Build | GCC 16.2.1, libstdc++ 20260810, CMake 4.5.1, Ninja 1.13.2, Google Benchmark 1.9.4 |
| Release | `-O3 -DNDEBUG -std=c++20 -Wall -Wextra -Wpedantic` |
| Kernel/power | powersave, SMT enabled globally, Turbo allowed, ASLR 2, perf_event_paranoid 2 |
| Seed / trace length | 42 / 4,096; memory extends to 16,384 |
| Main run | `20261218T123047_272811Z`, 2026-12-18 20:30–20:38 UTC+08 |
| V1 source | `v1.0.0` · `3adf7d28d0d3fba9cb6058dee910f8f78d6d35e1` |
| V2 source | `allocator/v2` · `687a08edd2158a771c1cd6f36e7853d4ac87469d` |

The initial working tree was clean. At measurement, the new V2 harness was untracked and both tracked diffs were empty. Separate binaries include isolated V1 and V2 snapshots. The production diff between commits is confined to the mapping header. The V1 reference in every table was freshly measured on CPU 20 with this harness. Historical V1 data from CPU 2 remains a separate study. [Source manifest](data/measurement-source.sha256) · [Run provenance](data/manifest.json) · [Environment](data/environment.txt)

## Workloads and measurement

All requests use the original size and alignment on return. The benchmark reuses V1's request record, allocation wrappers, timing helpers and warm/cold loop. Random distributions and positions are generated before timing with mt19937(42). A separate export using both measured header snapshots verifies byte-identical common traces, slot indices and container keys across 197,760 rows.

| Workload | Definition (size/alignment in B) |
| --- | --- |
| Fixed64A8 | 64/8 |
| Uniform | 8/8, 16/16, 24/8, 32/32, 64/64, 96/32, 256/16, 512/64 |
| Sequential / Shuffled | 1–512 at alignment 8, ascending or same multiset shuffled |
| Random8 | Uniform size 1–512, alignment 8 |
| Skewed | 80% among 17,33,65,73,81,129,257; 20% uniform 1–512; alignment 8 |
| MixedAlignment | Uniform size 1–512, alignment randomly among 1,2,4,8,16,32,64 |
| MixedBypass | 90% MixedAlignment, 10% among 513/8,4096/16,32/128 in expectation |

Each speed case runs once per process, with five repetitions, a 0.1 s minimum calibration target, single-threaded Release, and randomized case order within each round. The case ID identifies group, arm, mode, workload and N. Google Benchmark emits the iteration record, CPU and wall time, units and counters. Divide each repetition's already iteration-normalized time by units exactly once. Throughput is 1e9 divided by CPU ns/unit, then summarized across repetitions. B4 uses the mean of inner wall-clock event intervals per process. Outer CPU and real times include preparation. [Full statistics](data/benchmark_summary.csv) retain median, mean, sample SD, CV and range. [Speedup](data/comparison_summary.csv) is baseline median / candidate median; values above 1 favor the candidate.

Automatic retesting selects CV above 5%, absolute paired median ratio difference below 3%, or a candidate more than 10% slower. B1 compares LUT against the other three algorithms, and B3–B5 compare V2 against V1. A targeted pass uses the original binaries to revisit cold/large-batch and lifecycle anomalies and MixedBypass tails. Separate phase labels preserve the main results.

### Correctness

| Configuration | V1 CTest | V2 CTest | Harness checks |
| --- | ---: | ---: | --- |
| Debug | 106/106 | 107/107 | Pass |
| ASan + UBSan | 106/106 | 107/107 | Pass |
| Release | 106/106 | 107/107 | Pass |

The independent linear oracle checks each mapper for 64 aligned inputs and 33,088 full-path inputs (all 513 pooled byte sizes × all 64 legal power-of-two alignments, plus four oversized inputs per alignment). V2 compares three implementations with the same independent 20-class reference. All registered speed cases ran a dry run in each configuration. The harness checks alignment, overlapping live ranges, payload integrity, matched requests, churn, chunk accounting and upstream release. No sanitizer diagnostic was reported.

## B1 — Index mapping

The pure paths receive aligned positive multiples of 8 within 512. Full paths accept raw byte/alignment requests, return the version's sentinel for out-of-range inputs and normalize zero size. The full MixedBypass trace additionally includes zero-size and size_t maximum sentinels. A runtime input array and Google Benchmark barriers protect input loads and result observation. Times include traversal of a 4,096-request trace. [Mapping source](mapping.hpp)

| Scope | Trace (CPU ns/mapping) | V1 Arithmetic | V2 Piecewise | V2 Bitwise | V2 LUT |
| --- | --- | ---: | ---: | ---: | ---: |
| Pure | Fixed64A8 | 0.552 | 0.552 | 1.041 | 0.552 |
| Pure | Sequential | 0.552 | 0.950 | 1.848 | 0.552 |
| Pure | Shuffled | 0.552 | 1.019 | 1.716 | 0.552 |
| Pure | Random8 | 0.552 | 1.028 | 1.710 | 0.552 |
| Pure | Skewed | 0.552 | 1.203 | 1.481 | 0.552 |
| Pure | MixedAlignment | 0.552 | 1.001 | 1.704 | 0.552 |
| Full | Fixed64A8 | 1.422 | 1.318 | 1.347 | 1.297 |
| Full | Sequential | 1.420 | 2.073 | 2.153 | 1.296 |
| Full | Shuffled | 1.420 | 2.081 | 2.195 | 1.297 |
| Full | Random8 | 1.420 | 2.078 | 2.210 | 1.297 |
| Full | Skewed | 1.420 | 2.105 | 2.108 | 1.297 |
| Full | MixedAlignment | 1.420 | 2.062 | 2.200 | 1.296 |
| Full | MixedBypass | 1.350 | 1.907 | 1.971 | 1.243 |

The LUT matches arithmetic throughput in Pure and retains the best median among the three V2 methods on variable inputs. Full Random8 falls from 1.420 to 1.297 ns/mapping. Pure Random8 is approximately 0.552 ns in both versions, including the retest. Piecewise and Bitwise cost more on varied inputs. The mapping comparison measures different class sets for V1 and V2 and exactly the same semantics for the three V2 methods.

![Mapping throughput and hardware counters](figures/B1_mapping.png)

### Counters and assembly

Separate perf stat processes execute the same inline pass exactly 16,384 rounds × 4,096 requests = 67,108,864 mappings. User-space counts include process setup and loop instructions, with no subtraction. The selected hybrid PMU is cpu_atom. All 1,560 event records are numeric with at least 90% running time and five processes per case. Values below are medians of counter/operation ratios for Random8.

| Scope | Method | cycles/op | instructions/op | branches/op | branch misses/op | cache refs/op | cache misses/op |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Pure | V1Arithmetic | 2.126 | 6.051 | 1.010 | 0.00050 | 0.00026 | 0.00006 |
| Pure | V2Piecewise | 4.610 | 14.644 | 3.133 | 0.01383 | 0.00026 | 0.00004 |
| Pure | V2Bitwise | 7.033 | 14.139 | 2.010 | 0.01575 | 0.00027 | 0.00005 |
| Pure | V2LUT | 1.803 | 6.052 | 1.010 | 0.00050 | 0.00026 | 0.00004 |
| Full | V1Arithmetic | 5.837 | 20.050 | 3.009 | 0.00049 | 0.00028 | 0.00005 |
| Full | V2Piecewise | 8.804 | 30.252 | 5.003 | 0.01624 | 0.00027 | 0.00005 |
| Full | V2Bitwise | 8.970 | 28.138 | 4.010 | 0.01060 | 0.00027 | 0.00005 |
| Full | V2LUT | 5.331 | 20.050 | 3.009 | 0.00050 | 0.00028 | 0.00005 |

[GCC scalar assembly](data/mapping_scalar.s) shows the representative compiled paths. Arithmetic uses `shr` and a subtract or LEA. LUT uses shifted indexing and `movzbl` to load a byte. Piecewise uses range comparisons, jumps, fixed shifts and a conditional move at the upper boundary. Bitwise uses `bsrq` for bit width, a variable-count shift and conditional selection. Full paths add range checks, conditional normalization, and mask-based rounding. The compiler may inline and optimize these expressions differently in a loop. The separate perf loop and benchmark time have different calibration and frequency histories. Small cache counts cannot establish allocator-level locality.

Full Random8 shows why branch misses alone are a weak explanation. Bitwise has fewer misses per mapping than Piecewise (0.01060 vs 0.01624), yet runs slower. Its bit scan feeds the shift count. The hot 64 B LUT needs one indexed byte load in place of that calculation or several range tests. It retires about 20 instructions per mapping against 28–30 for the other grouped methods. Arithmetic and LUT have nearly identical instruction and branch counts. The counters cannot assign their remaining gap to one instruction. Independent inputs let the processor overlap work across iterations. CPU ns/mapping therefore measures throughput, while a dependent chain of lookups could have a different latency.

## B2 — Memory efficiency

Separate untimed Tracker instances count upstream requests and verify sizes, alignments, frees and zero outstanding storage after release. A batch records empty, full, half returned, drained and released. Churn additionally records every 256 replacements through 8,192, at N=256 and 4,096 for MixedAlignment and MixedBypass. Each version repeats the matrix in five independent processes. All snapshots match within each version.

- Requested Live Bytes sums original sizes. Live Block Bytes sums mapped pooled strides and normalized unpooled sizes, using max(1,bytes) for the latter. Fragmentation = (Live Block − Requested) / Live Block. Utilization = Requested / Outstanding Upstream Bytes. A zero denominator yields N/A.
- Active Pools counts classes that acquired chunks since construction or release, including drained classes with retained capacity. Live Classes counts currently occupied pooled classes. Chunk Count is the number of outstanding upstream allocations minus live unpooled allocations. Full batches independently check expected chunk counts and bytes from per-class occupancy and capacity.
- FixedBlockPool remains 264 B. SizeClassAllocator becomes 5,312 B from 16,928 B, saving 11,616 B (68.6%) in object storage. Dynamic SmallVector/vector metadata allocated outside the upstream is unmeasured; tracked bytes exclude the static object, heap headers and RSS.

### Full batch comparison

All storage values are bytes; arrows indicate V1 → V2.

| Trace | N | Requested B | Outstanding B | Active pools | Chunks | Fragmentation | Utilization |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Fixed64A8 | 256 | 16,384 | 16,384 → 16,384 | 1 → 1 | 4 → 4 | 0.00% → 0.00% | 100.00% → 100.00% |
| Fixed64A8 | 16,384 | 1,048,576 | 1,048,576 → 1,048,576 | 1 → 1 | 256 → 256 | 0.00% → 0.00% | 100.00% → 100.00% |
| Uniform | 256 | 32,256 | 49,072 → 49,072 | 8 → 8 | 10 → 10 | 0.00% → 0.00% | 65.73% → 65.73% |
| Uniform | 16,384 | 2,064,384 | 2,069,232 → 2,069,232 | 8 → 8 | 378 → 378 | 0.00% → 0.00% | 99.77% → 99.77% |
| Random8 | 256 | 63,515 | 328,008 → 123,480 | 64 → 20 | 64 → 25 | 1.30% → 7.28% | 19.36% → 51.44% |
| Random8 | 16,384 | 4,183,918 | 4,409,376 → 4,580,848 | 64 → 20 | 812 → 803 | 1.35% → 7.58% | 94.89% → 91.34% |
| Skewed | 256 | 33,071 | 195,864 → 89,600 | 39 → 15 | 40 → 19 | 4.53% → 13.37% | 16.88% → 36.91% |
| Skewed | 16,384 | 2,062,384 | 2,332,312 → 2,450,216 | 64 → 20 | 507 → 508 | 4.76% → 14.09% | 88.43% → 84.17% |
| MixedAlignment | 256 | 64,214 | 320,016 → 136,728 | 62 → 20 | 62 → 27 | 3.64% → 8.67% | 20.07% → 46.96% |
| MixedAlignment | 16,384 | 4,173,695 | 4,506,392 → 4,580,672 | 64 → 20 | 822 → 804 | 3.70% → 8.25% | 92.62% → 91.12% |
| MixedBypass | 256 | 91,035 | 351,469 → 155,877 | 62 → 20 | 62 → 25 | 2.30% → 5.45% | 25.90% → 58.40% |
| MixedBypass | 16,384 | 6,397,800 | 6,700,232 → 6,783,176 | 64 → 20 | 746 → 732 | 2.20% → 5.05% | 95.49% → 94.32% |

![Memory utilization across live counts](figures/B2_utilization.png)

![Internal fragmentation across live counts](figures/B2_fragmentation.png)

The Fixed64A8 and Uniform controls use exactly matching classes. Their upstream bytes coincide at every size. Random8, Skewed, MixedAlignment and MixedBypass all favor V2 in outstanding bytes through N=4,096 and favor V1 at N=16,384. Fewer active pools reduce underfilled initial chunks. At high occupancy, additional rounding becomes dominant. Skewed has the largest relative fragmentation of these traces because many hot sizes sit just above a class boundary.

### MixedAlignment scale sweep

| N | Requested B | V1 live block B | V2 live block B | V1 upstream B | V2 upstream B | Utilization |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 16 | 3,898 | 4,016 | 4,064 | 73,776 | 55,088 | 5.28% → 7.08% |
| 64 | 15,339 | 15,944 | 16,568 | 189,392 | 87,640 | 8.10% → 17.50% |
| 256 | 64,214 | 66,640 | 70,312 | 320,016 | 136,728 | 20.07% → 46.96% |
| 1,024 | 258,947 | 268,672 | 282,144 | 431,304 | 335,960 | 60.04% → 77.08% |
| 4,096 | 1,046,298 | 1,086,232 | 1,139,136 | 1,247,968 | 1,190,856 | 83.84% → 87.86% |
| 16,384 | 4,173,695 | 4,334,280 | 4,549,000 | 4,506,392 | 4,580,672 | 92.62% → 91.12% |

At 256 live requests, active pools fall from 62 to 20 and chunks from 62 to 27. Upstream bytes decrease by 57.27%. At N=16,384 chunk count still declines from 822 to 804, but outstanding bytes increase by 1.65%. Chunk counts alone cannot predict memory use because each class has its own physical stride and chunk capacity. The static saving can coexist with more user-storage capacity.

![Pool count and tracked capacity](figures/B2_capacity.png)

### Where the upstream bytes go

At a full batch, **upstream = requested + internal fragmentation + unused chunk capacity**. The middle term is live block bytes less requested bytes. The last term is chunk bytes less live pooled block bytes. MixedAlignment is entirely pooled. The [72 full-batch rows](data/memory_breakdown.csv) also handle bypass by counting normalized unpooled blocks once. The static allocator, dynamic metadata outside the resource and underlying heap costs are excluded. All quantities below are bytes.

| N | Version | Requested B | Fragmentation B | Unused chunk B | Upstream B |
| ---: | --- | ---: | ---: | ---: | ---: |
| 256 | V1 | 64,214 | 2,426 | 253,376 | 320,016 |
| 256 | V2 | 64,214 | 6,098 | 66,416 | 136,728 |
| 16,384 | V1 | 4,173,695 | 160,585 | 172,112 | 4,506,392 |
| 16,384 | V2 | 4,173,695 | 375,305 | 31,672 | 4,580,672 |

![MixedAlignment full batches and excess capacity in separate scales](figures/B2_breakdown.png)

At N=256, grouping saves 186,960 B of unused space and adds 3,672 B of rounding, saving 183,288 B overall. At N=16,384, unused space still falls by 140,440 B but rounding grows by 214,720 B. V2 now needs 74,280 B more. These two costs move in opposite directions. The sampled sizes locate a reversal between 4,096 and 16,384 for this trace, without locating a universal crossover.

### Steady-state memory

The final live state after 8,192 replacements is shown below. Peak includes the entire trace through that point. The cumulative upstream call count and retained/drained snapshots remain in the data tables. All 400 traces release all tracked storage at the end.

| Trace | N | Requested B | Outstanding B | Peak B | Chunks | Utilization |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| MixedAlignment | 256 | 62,935 | 354,632 → 157,144 | 354,632 → 157,144 | 68 → 31 | 17.75% → 40.05% |
| MixedAlignment | 4,096 | 1,047,380 | 1,360,552 → 1,240,808 | 1,360,552 → 1,240,808 | 248 → 219 | 76.98% → 84.41% |
| MixedBypass | 256 | 101,976 | 393,303 → 206,055 | 417,847 → 230,599 | 67 → 31 | 25.93% → 49.49% |
| MixedBypass | 4,096 | 1,587,661 | 1,909,664 → 1,767,744 | 1,958,752 → 1,816,832 | 229 → 197 | 83.14% → 89.81% |

## B3 — Allocation and return

Direct calls SizeClassAllocator. PMR, StdPool and NewDelete use a memory_resource reference. StdPool has default options (16,384 maximum blocks per chunk, 4,096 B largest pooled block) and may pool some requests that bypass V1/V2. Upstream is new_delete_resource. Interleaved times immediate pairs, Batch Warm times N allocations then FIFO returns after priming, Cold excludes allocator construction/destruction and includes the initial chunk acquisition and individual returns, Churn replaces selected live slots after a pre-run pass. Interleaved and Churn count 4,096 pairs per iteration; batches count N. The caller does not read or write payloads. A pooled return writes a free-list link.

| Mode | Trace | N | V1 Direct | V2 Direct | V1 PMR | V2 PMR | StdPool | NewDelete |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Interleaved | Fixed64A8 | 4,096 | 3.92 | 3.92 | 5.14 | 5.14 | 20.28 | 11.51 |
| Interleaved | MixedAlignment | 4,096 | 3.92 | 3.92 | 5.15 | 5.14 | 32.46 | 12.89 |
| Interleaved | Random8 | 4,096 | 3.92 | 3.92 | 5.14 | 5.14 | 32.02 | 10.40 |
| Interleaved | Skewed | 4,096 | 3.93 | 3.92 | 5.14 | 5.14 | 29.77 | 11.09 |
| Cold | Fixed64A8 | 4,096 | 12.47 | 9.31 | 12.50 | 9.36 | 26.45 | 32.95 |
| Cold | MixedAlignment | 256 | 129.55 | 19.13 | 132.79 | 19.13 | 31.52 | 16.87 |
| Cold | MixedAlignment | 4,096 | 11.09 | 42.41 | 11.13 | 42.43 | 59.52 | 47.56 |
| Cold | Skewed | 1,024 | 51.66 | 8.85 | 50.65 | 8.83 | 39.14 | 31.96 |
| Batch | MixedAlignment | 4,096 | 9.95 | 6.12 | 6.74 | 6.36 | 45.77 | 46.72 |
| Churn | MixedAlignment | 256 | 5.08 | 5.11 | 6.21 | 6.32 | 48.49 | 18.14 |
| Churn | MixedAlignment | 4,096 | 6.94 | 6.85 | 8.05 | 8.01 | 56.07 | 23.86 |
| Churn | MixedBypass | 4,096 | 22.29 | 22.44 | 24.46 | 24.08 | 58.68 | 25.81 |

Values are median CPU ns/pair. Throughput in pairs/s is included in the statistics. Warm Direct MixedAlignment is 3.919 versus 3.923 ns/pair. PMR is 5.150 versus 5.137 ns/pair. Both warm paths are effectively level here. The LUT improvement in B1 does not separate allocator throughput here. PMR may be devirtualized. Cold MixedAlignment shows a very large advantage at 256 but a large disadvantage at 4,096. V1 Direct Warm Batch 4,096 also had high CV.

![Allocation and return performance](figures/B3_allocation.png)

The targeted pass reproduces the cold reversal and the Skewed difference. The Warm Batch gap shrinks materially. Identical request prefixes, process-isolated repeats and exact memory accounting establish the observed conditions, while heap reuse, address layout, CPU state and Google Benchmark's pause/resume boundaries remain possible contributors. No exact attribution is established. Cold refers to allocator capacity; repeated cold fixtures can reuse upstream heap state.

| Mode | Trace | N | Formal V1 Direct | Formal V2 Direct | Targeted V1 Direct | Targeted V2 Direct |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Cold | MixedAlignment | 256 | 129.55 | 19.13 | 130.16 | 19.21 |
| Cold | MixedAlignment | 4,096 | 11.09 | 42.41 | 11.32 | 42.32 |
| Cold | Skewed | 1,024 | 51.66 | 8.85 | 52.03 | 8.84 |
| Batch | MixedAlignment | 4,096 | 9.95 | 6.12 | 6.49 | 6.29 |

![Independent retests of exceptional gaps](figures/sensitivity.png)

### Cold batches and an independent diagnostic

Each Cold iteration constructs a fresh empty allocator with timing paused. Timing includes N consecutive allocations, first chunk acquisition and growth, then N FIFO returns. Timing pauses again before destruction. The upstream allocator, glibc heap, OS, caches and TLB can carry state over from earlier iterations. The tables above report CPU ns/pair on the Intel host.

**External evidence supplied by the maintainer.** A separate ChatGPT diagnostic on AMD EPYC 9V74, GCC 14.2 and glibc 2.41 used the archived headers and the same MixedAlignment trace. Each condition used five independent processes with 20 warm-up and 400 measured batches per process. Timing and page fault counting ran separately. The supplied summary below reports per-batch values. The supplied record did not include the probe or raw logs. These observations are kept outside the Intel measurements and CSV summaries.

| Version | N | Default µs/batch | Minor faults/batch | Heap growth KiB/batch | 16 MiB threshold µs/batch | Minor faults/batch at 16 MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| V1 | 256 | 33.16 | 41 | 268 | 2.66 | 0 |
| V2 | 256 | 4.79 | 2 | 132 | 2.23 | 0 |
| V1 | 4,096 | 43.04 | 3.8 | 132.79 | 37.21 | 0 |
| V2 | 4,096 | 198.33 | 177 | 796 | 31.34 | 0 |

At N=4,096 the default allocation/return phases accounted for 3/0.8 minor faults in V1 and 127/50 in V2. The bump path advances a pointer without touching the returned storage. Linking a `FreeNode` on return can be the first write to an anonymous page, so a minor fault can occur during deallocation too.

With `glibc.malloc.trim_threshold=16777216` in the external probe, both heap expansion and contraction fell to zero along with minor faults. The large timing reversal disappeared. This strongly supports a role for heap trimming and first touch on the EPYC host. The specific heap layout and return order responsible remain unknown. Without `cold_probe.py` we could not test that mechanism on the original Intel machine. Its system and allocator settings were left unchanged.

### Independent latency samples

Each clock sample uses steady_clock and a compiler barrier. The input, slot indices and sample buffer are prepared before timing. For each formal series, 100,000 samples in each of five processes are combined into an empirical distribution. Per-process percentiles and CV are also retained. Nearest rank uses the sorted item at ceil(p × N); maxima include all spikes. The timer baseline P50 is 16 ns in both binaries. There is no clock-cost subtraction. The table shows the MixedBypass Churn series at 4,096 live objects, in wall ns per replacement. Each main and targeted series contains 500,000 samples.

| Arm | P50 | P95 | P99 | P99.9 | Max | Retest P50/P99/P99.9 | Retest max |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| V1Direct | 28 | 146 | 221 | 268 | 10,207 | 28 / 221 / 269 | 9,646 |
| V2Direct | 26 | 164 | 255 | 305 | 28,638 | 26 / 256 / 307 | 114,811 |
| V1PMR | 28 | 146 | 209 | 257 | 51,705 | 28 / 209 / 257 | 50,248 |
| V2PMR | 26 | 133 | 196 | 245 | 22,831 | 26 / 196 / 245 | 17,965 |
| StdPool | 74 | 98 | 108 | 121 | 48,426 | 74 / 107 / 119 | 596,031 |
| NewDelete | 33 | 73 | 158 | 233 | 41,233 | 33 / 158 / 232 | 26,080 |

Direct V2 has a lower typical latency (26 vs 28 ns) and higher P99 (255 vs 221 ns). PMR V2's P99 improves from 209 to 196 ns in the same logical trace. After retest the same ordering persists. StdPool's P50 of 74 ns is much higher, whereas its P99 of 108 ns is much lower. Its formal P99.9 across-process CV was 19.3%; targeted P99.9 is 119 ns with a 596,031 ns maximum. These results establish distribution differences for the measured paths, without identifying the cause of the spikes. Near the 16 ns clock cost small differences require caution.

![Latency CCDF and percentiles](figures/B3_latency.png)

### MixedBypass by operation and search position

[Replay script](scripts/analyze.py) · [All six arms and both phases](data/conditional_latency.csv) · [Sampler](latency.cpp)

P denotes a request of at most 512 B with alignment at most 64 B. U denotes a bypass. The arrow reads **old return → new allocation**. For each process we fill slots 0–4,095 in request order, replay one untimed pass of 4,096 replacements, then start sample 0 at request and slot index 0 with that state intact. Both sequences wrap every 4,096 steps. The last pass ends at sample 99,999. Slots can repeat. The transition frequencies therefore need not follow independent draws.

For each U return, find its slot in the live unpooled vector, record its zero-based index, fill the gap from the back and pop. Append only for a new U request. Slot identity stands in for the still-live pointer. This recovers the expected search order without timing instrumentation. The replay agrees with B2 on live request bytes, U count and U bytes at 33 checkpoints through step 8,192. There were 428 live U entries after warm-up.

Within each phase and arm, five processes contribute 500,000 samples. The tables pair **formal / targeted retest** wall ns per full replacement, using nearest ranks within each group and retaining the clock cost. Shares use all replacements as denominator. Recombining the four transitions recovers all unconditional percentiles and maxima in the 12 original series.

| Return → allocation | Count per arm and phase | Share | V1 Direct P99 (ns) | V2 Direct P99 (ns) | StdPool P99 (ns) |
| --- | ---: | ---: | ---: | ---: | ---: |
| P → P | 417,335 | 83.467% | 35 / 35 | 36 / 36 | 108 / 107 |
| P → U | 31,390 | 6.278% | 105 / 104 | 100 / 102 | 107 / 106 |
| U → P | 31,385 | 6.277% | 249 / 249 | 287 / 287 | 105 / 105 |
| U → U | 19,890 | 3.978% | 281 / 281 | 322 / 323 | 92 / 93 |

![MixedBypass P99 by return and allocation type](figures/B3_transitions.png)

| Inferred index | Count per arm and phase | V1 Direct P50 (ns) | V2 Direct P50 (ns) | StdPool P50 (ns) |
| --- | ---: | ---: | ---: | ---: |
| 0–99 | 12,935 | 76 / 76 | 81 / 81 | 73 / 73 |
| 100–199 | 11,325 | 119 / 119 | 132 / 133 | 73 / 73 |
| 200–299 | 13,645 | 158 / 158 | 180 / 180 | 73 / 73 |
| 300+ | 13,370 | 212 / 212 | 245 / 246 | 73 / 73 |

![MixedBypass conditional P50 by inferred record position](figures/B3_search.png)

U returns account for 51,275 replacements per arm (10.255%). They have the highest conditional Direct P99 even when the next allocation is pooled. Later positions coincide with higher medians in both versions. StdPool stays at 73 ns across the same logical operations. Its labels refer only to the inferred MyCppAllocator index and bypass rule. StdPool has its own pooling policy.

The `large_blocks_` search takes up to N comparisons before constant-time removal. Its position is strongly associated with replacement cost and makes unpooled lookup a candidate for future optimization. These intervals also include freeing upstream memory and obtaining the next block. They cannot isolate per-comparison cost or explain every spike. In the last bin formal V2 PMR P50 is 187 ns against 245 ns for V2 Direct despite identical inferred indices. The reason for the API gap remains open.

## B4 — Construction, destruction and release

Construct measures emplacing the empty allocator, Destroy measures reset of the prepared optional, and Release measures release() on the prepared object. Filling, cleanup after isolated release, and object construction outside the measured event are excluded. Uniform 256 and MixedAlignment 4096 use identical requests. AllClasses allocates one block per native class size, so V1 has 64 requests and V2 has 20. These are separate capacity-state comparisons. All values below are median per-process means, wall ns/event.

| Mode | Workload | N (V1 / V2 if different) | Formal V1 | Formal V2 | Targeted V1 | Targeted V2 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Construct | Empty | 0 | 165.95 | 72.24 | 165.92 | 71.29 |
| Destroy | Empty | 0 | 64.44 | 24.31 | 64.99 | 24.62 |
| Release | Empty | 0 | 76.82 | 28.89 | 76.42 | 29.17 |
| Release | Uniform | 256 | 209.96 | 164.96 | 214.47 | 160.34 |
| Release | MixedAlignment | 4096 | 7360.98 | 3584.08 | 7308.26 | 3579.44 |
| Release | AllClasses | 64 / 20 | 5745.65 | 332.25 | 5818.84 | 339.90 |
| Destroy | AllClasses | 64 / 20 | 72913.88 | 280.36 | 71284.12 | 272.01 |

Smaller eager metadata is consistent with the empty construction and release reductions. With the same MixedAlignment 4,096 requests, release falls from 7,361 to 3,584 ns. The native all-class V1 destruction is exceptionally slow at ~72.9 µs, compared with ~0.280 µs for V2. The targeted fresh-process run reproduces this pattern (71.3 vs 0.272 µs). Counts differ by 64 versus 20. The difference between V1 Destroy and Release timing also remains large. The measurement cannot isolate underlying allocation history or heap implementation costs, and cannot establish a general 260× destruction speedup.

![Lifecycle timings](figures/B4_lifecycle.png)

## B5 — PMR containers

All arms use the same std::pmr types: `vector<int>`, `list<int>`, `unordered_map<int,int>` and `string`. Shuffled integer keys use seed 42. Fresh containers include construction, element work, allocation, return and destruction. Reserve includes the reserve call. Reuse holds vector storage across clear/fill cycles. List Churn replaces the front node at the back N times, and Map Churn erases and reinserts N keys. A separate front-end probe verifies contents, records allocation requests and bucket state, and primes the resource. These end-to-end times include container work.

| Container | Mode | N | V1 PMR | V2 PMR | StdPool | NewDelete | V2 calls |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Vector | Push | 128 | 304.46 | 312.31 | 302.02 | 211.98 | 8.0 |
| Vector | Reserve | 128 | 115.71 | 116.65 | 141.93 | 122.84 | 1.0 |
| Vector | Push | 1,024 | 1014.17 | 1028.94 | 1135.76 | 1025.65 | 11.0 |
| Vector | Reserve | 1,024 | 815.71 | 801.13 | 790.34 | 791.42 | 1.0 |
| Vector | Reuse | 1,024 | 762.18 | 764.06 | 763.43 | 763.48 | 0.0 |
| List | Build | 1,024 | 6861.80 | 7058.94 | 25773.50 | 26635.08 | 1024.0 |
| List | Churn | 1,024 | 8063.10 | 7926.20 | 31613.51 | 14334.06 | 1024.0 |
| Map | Build | 1,024 | 16754.81 | 16587.99 | 34397.93 | 39434.02 | 1031.0 |
| Map | Reserve | 1,024 | 12358.41 | 12530.80 | 28597.07 | 31881.30 | 1025.0 |
| Map | Churn | 1,024 | 15406.23 | 18700.86 | 38736.44 | 20294.02 | 1024.0 |
| String | Assign | 8 | 25.95 | 25.92 | 25.96 | 25.93 | 0.0 |
| String | Assign | 32 | 32.99 | 33.37 | 49.83 | 39.39 | 1.0 |
| String | Assign | 80 | 33.50 | 33.92 | 50.81 | 40.59 | 1.0 |
| String | Assign | 1,024 | 50.66 | 55.79 | 54.73 | 44.24 | 1.0 |
| String | Append | 1,024 | 968.40 | 966.73 | 1030.41 | 985.13 | 7.0 |

Values are CPU ns/complete workload. Front-end allocation counts match across all four arms per workload. The empty string capacity was 15 B. The 8 B string issues zero allocation calls; 32 B and 80 B each issue one pooled request for V1/V2, while the 1,024 B assignment bypasses both. Vector Reuse makes no dynamic requests in steady state. Map Build and Reserve issue 1,031 and 1,025 requests, ending with 1,109 and 1,031 buckets respectively at max_load_factor=1. Churn holds 1,109 buckets with no change in count. The probe records initial/final bucket differences, including reserve.

Most V1/V2 container medians are close. V2 Map Churn 1,024 is slower in the main matrix (18,701 vs 15,406 ns), but the retest gap narrows (15,838 vs 15,165 ns). Vector Push 128 and the long string assignment retain slower V2 results in the automatic retest. The long string uses the same unpooled ownership algorithm in both versions, so this gap cannot be attributed solely to size-class grouping. Small allocation and fixed-node scenarios remain favorable to the specialized pool on this machine.

![PMR container workload performance](figures/B5_containers.png)

## Limitations and conclusions

- The formal matrix uses one E-core. It has no SMT sibling, but shares L2 and system resources with other cores. The governor, Turbo and ASLR remain active. Thread pinning does not isolate all interference. The historical V1 study used a different core.
- 42 formal speed cases had CV above 5%; 32 automatic retest cases and 2 targeted retest cases still exceed 5%. Low CV cannot rule out biases. In particular, the cold and native all-class destruction differences reproduce under this harness, while the cause on this machine remains unresolved. Timing and counter scopes are explicit; no individual tail spike has a verified cause.
- Upstream measurements cover chunks and unpooled blocks that traverse the resource. They exclude untracked metadata, process RSS and OS return behavior. Class counts and static bytes do not measure complete memory. PMR may devirtualize, and standard library behavior is implementation-specific.
- Mapping counters measure a fixed synthetic loop and startup; hardware cache event semantics and process state limit inference. B1's hot table measurements provide no general guarantee of end-to-end throughput.

V2 establishes a reproducible space/time trade-off. Grouping shrinks object metadata and improves capacity utilization for the sparse tested worksets. At larger live counts, rounding loss can exceed the reduction in unused chunk capacity. The lookup table performs well among the three equivalent grouped mappings. Warm pair differences remain small, while cold and tail behavior deserves further controlled investigation before interpreting causality.

## Reproduction

### Redraw and replay without measuring

From the repository root, the published tables including [latency histograms](data/latency_histograms.csv) suffice to redraw all 13 figures. The [overview](figures/overview.png) combines the B1, B2 and B3 results. Use a Python interpreter with NumPy and Matplotlib (recorded versions 2.5.5 and 3.10.8).

```bash
mkdir -p build/benchmarks/v2/redraw
export MPLCONFIGDIR="$PWD/build/benchmarks/v2/redraw/mpl"
if [[ -z "${PLOT_PYTHON:-}" && -x ../MyCppContainer/build/benchmark-plot-venv/bin/python ]]; then
    export PLOT_PYTHON="$(realpath -s ../MyCppContainer/build/benchmark-plot-venv/bin/python)"
fi
"${PLOT_PYTHON:-python3}" benchmarks/size_class_allocator/v2/scripts/plot.py build/benchmarks/v2/redraw --published
```

For exact sample replay, use the local run below or set `RUN` to the extracted archive root instead. The original ZIP predates this secondary analysis. Use the current scripts from the repository. Inputs include `raw/request_traces.csv.gz` (uncompressed SHA-256 `d044d4ea32a4b990932b61296fb624a640c102d25e827c8908eeb6d9eeb1d1c2`), the B2 memory CSVs and the 60 MixedBypass latency streams. The replay writes into a fresh directory. The raw archive stays outside Git.

```bash
set -e
RUN="$PWD/build/benchmarks/v2/results/20261218T123047_272811Z"
mkdir -p build/benchmarks/v2
CHECK="$(mktemp -d "$PWD/build/benchmarks/v2/replay.XXXXXX")"
for name in raw environment manifest.json supplemental_manifest.json experiment_matrix.csv; do
    ln -s "$RUN/$name" "$CHECK/$name"
done
python3 benchmarks/size_class_allocator/v2/scripts/summarize.py "$CHECK"
python3 benchmarks/size_class_allocator/v2/scripts/analyze.py "$CHECK"
for name in memory_breakdown conditional_latency; do
    cmp "$CHECK/processed/$name.csv" "benchmarks/size_class_allocator/v2/data/$name.csv"
done
```

### Collect a new run

Use a checkout with the `v1.0.0` tag and V2 headers. The runner exports the tag for V1 and copies the working tree for V2. Confirm `git diff 687a08edd2158a771c1cd6f36e7853d4ac87469d -- include tests CMakeLists.txt` is empty to match the measured implementation. A run from a later checkout may use different headers.

Run from the repository root, unprivileged. Dependencies are GCC/C++20, CMake, Ninja, Catch2 3, Google Benchmark 1.9+, Python 3.12+, taskset and optional perf. Plots require NumPy and Matplotlib. Existing Google Benchmark and plotting environments may be reused. The runner creates a fresh UTC run directory, snapshots source and builds both versions independently in Debug, ASan/UBSan and Release. It runs both projects' tests, validation and dry runs before measuring. The source tree and previous run output need no changes.

```bash
taskset -pc $$
python3 benchmarks/size_class_allocator/v2/scripts/run.py --cpu 20 --smoke
python3 benchmarks/size_class_allocator/v2/scripts/run.py --cpu 20 \
    --repetitions 5 --min-time 0.1 --samples 100000 --perf-passes 16384
```

Select an allowed core explicitly if CPU 20 is unavailable. The run command prints its output path. To repeat the targeted stage, export cross-version traces, summarize, plot and package a new completed run, enter its Run ID. Preserve historical raw runs.

```bash
read -r -p "Run ID: " RUN_ID
RUN="build/benchmarks/v2/results/$RUN_ID"
export TMPDIR="$PWD/$RUN/tmp"
python3 benchmarks/size_class_allocator/v2/scripts/retest_anomalies.py "$RUN"
python3 benchmarks/size_class_allocator/v2/scripts/export_traces.py "$RUN"
bash benchmarks/size_class_allocator/v2/scripts/finish.sh "$RUN"
```

For a separate manual Release build from the measured local snapshot, use the following commands. Supply another existing benchmark package via benchmark_DIR or CMAKE_PREFIX_PATH if necessary.

```bash
RUN="$PWD/build/benchmarks/v2/results/20261218T123047_272811Z"
cmake -S "$RUN/source_snapshot/harness" -B build/benchmarks/v2/manual -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ \
    -DV1_INCLUDE="$RUN/source_snapshot/v1/include" \
    -DV2_INCLUDE="$RUN/source_snapshot/v2/include" \
    -DSHARED_BENCHMARKS="$RUN/source_snapshot/shared" \
    -Dbenchmark_DIR="$PWD/../MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build"
cmake --build build/benchmarks/v2/manual --parallel 2
taskset -c 20 build/benchmarks/v2/manual/bin/mapping_v1 --benchmark_filter='^B1/V1Arithmetic/Full/Random8/4096$'
taskset -c 20 build/benchmarks/v2/manual/bin/mapping_v2 --benchmark_filter='^B1/V2LUT/Full/Random8/4096$'
```

The extracted ZIP contains `source_snapshot/` with both baselines and the measured harness, plus scripts at the archive root. Run from the extracted top directory using the existing Google Benchmark CMake package. The new measured run lives below build/. The published figures/data at the archive root describe this report; run-specific output is under raw/, processed/ and run_figures/.

```bash
sha256sum -c SHA256SUMS
python3 scripts/run.py --snapshot source_snapshot --cpu 20 \
    --repetitions 5 --min-time 0.1 --samples 100000 --perf-passes 16384
```

The original full results are stored at `build/benchmarks/v2/results/20261218T123047_272811Z/`. The analysis ZIP `build/benchmarks/v2/MyCppAllocator_V2_Benchmark.zip` contains raw JSON/CSV, compressed individual latency, memory and request traces, perf stat records, assembly, logs, scripts and baseline hashes. The sidecar SHA-256 file checks the archive. An initial preflight stopped on a benchmark-runner log mode bug before measuring; the new run completed after correcting it. A post-run trace exporter initially required the existing benchmark link library and succeeded after adjustment. Raw measurements were retained throughout.

Original ZIP SHA-256 `af927dc52f4f2419a56071e5a4188ab2fd77cc4cfcddcb2c9687f6a505d7ea10`.
