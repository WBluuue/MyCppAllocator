# SizeClassAllocator V3 — Page-local allocation

[English](README.md) · [简体中文](README.zh-CN.md)

**Where does locality pay for itself?** With fragmented 64 B nodes, reading the replacement chain in creation order took 14.46 ns/node on V3 and 17.23 on V2 at 5 MiB. Rewiring it randomly reversed the ranking. The shorter allocator object also came with higher upstream demand and more expensive allocation pairs. These are separate costs. An application needs enough visits in a favorable order to offset them.

This final report describes run **v36**, 2026-12-20, CPU 20. All figures use this formal matrix. Replays generate new measurements and retain the historical report for reference.

[Experiment matrix](data/matrix.csv) · [Speed](data/speed.csv) · [Memory](data/memory.csv) · [Latency](data/latency.csv) · [PMU](data/pmu.csv)

## Baselines and design

| Version | Git | Implementation |
|---|---|---|
| V2 · v2.0.0 | `4aa2d718bfb9d0cc97b98392b040a52ee41b4065` | 20 × FixedBlockPool |
| V3 · allocator/v3 | `7a8e7b2c4c059fef1d91036ecdff19d7fc034639` | 20 × PagePool |

V2 was extracted with Git archive and remeasured. V3 headers matched HEAD. The snapshot was dirty due to the new untracked harness. See the [tree hashes](data/versions.json) and the ZIP’s `source/` for all six header trees, minimal patches, working-tree diffs, tests and shared workload sources. Separate binaries prevent header collisions. The shared compile definition `ALLOCATOR_VERSION=2` selects the inherited workload interface. Include paths select the allocator.

Both versions use the same 20 grouped classes, 64-entry LUT, 512 B / 64 B limits, sized return, PMR adapter and vector of RAII bypass blocks. V2 uses a per-class free list with max(16, floor(4096 / block size)) blocks per chunk. V3 changes the pooled path in SizeClassAllocator and introduces PoolPage and PagePool. Pages have a 64 B inline header here, align to their own size and use a local intrusive list before bump allocation. The mask for a valid block follows its class. Allocation uses the first available page. A full page reopens at the tail. Empty pages remain until release or destruction.

The original complete archive remains at `build/benchmarks/v3/MyCppAllocator_V3_Benchmark.zip` (38,249,458 B, 600 files). Its [SHA-256](data/archive.sha256), [original manifest](data/manifest.json), [measurement source hashes](data/measurement-source.sha256) and [environment record](data/environment.txt) identify the published data. Git contains selected summaries and figures. The large raw samples, per-process records and full snapshots remain in the local archive.

## Protocol and checks

Intel Core i9-14900HX, single E-core logical CPU 20, cpu_atom type 10, no SMT sibling on 20. L1D 32 KiB, 4 MiB L2 shared across 20–23, 36 MiB LLC shared across 0–31. OS pages 4096 B, physical memory 16,356,093,952 B. Arch Linux 6.18.64-1-lts, GCC 16.2.1 (C++20 default), libstdc++, glibc 2.44, CMake 4.5.1, Ninja 1.13.2, Google Benchmark 1.9.4, perf 7.3.4-1. Release `-O3 -DNDEBUG -Wall -Wextra -Wpedantic`. The governor remained powersave, turbo allowed, global SMT active. No isolation of neighbors, interrupts or frequency. No allocator tunables changed.

| [Matrix](data/matrix.csv) | Speed | Latency | Tracking |
|---|---:|---:|---:|
| B1 | 184 | 38 | 100 |
| B2 | 112 | 0 | 112 |
| B3 | 0 | 0 | 60 |
| B4 | 66 | 0 | 102 |
| B5a + B5b | 18 + 22 | 0 | 22 |
| Total | 402 | 38 | 396 |

A case includes the binary. Validation preceded measurement. Both snapshots passed full CTest in Debug, Release and ASan + UBSan with leak detection (107/107 and 113/113). Six binaries passed class, alignment, capacity, ownership, reuse and payload checks. Short Debug and sanitized traces, cross-version checksums and all 836 smoke entries passed. The first 110,592 available request and slot records matched the V2 archive. Short instrumented checks cannot exclude all suballocation errors.

- Serial runs pair versions within each randomized comparison and rotate the first version. Five independent processes per timing cell, at least 100 ms cumulative thread CPU time per speed process, using `CLOCK_THREAD_CPUTIME_ID`, Google Benchmark barriers and a custom driver. Divide by rounds × units per round. Throughput is 10⁹ / ns per unit. Summaries use the median, sample SD and CV (SD/mean). [Speed](data/speed.csv) and [ratios](data/comparison.csv) include per-phase statistics. Speedup = baseline median / candidate median. Paired ratios use matching round numbers.
- Formal speed CV median 0.76%, 22/402 above 5%. [Selection](data/selection.json) repeats matched sets with CV >5%, baseline/candidate within 3% of one or time regression >10%. Separate targeted runs include cold faults, reversals, transitions, MixedBypass, large fragmented walks and B5b fragmentation. Formal / automatic / targeted speed processes = 2,010 / 1,785 / 530. Groups can overlap. No filtering or pooling across phases. All latency cases were independently repeated. Five samples of process-level time give limited precision.
- Hardware counters use separate user-only `perf_event_open` passes after timing. One group counts cycles, instructions, branches and misses. Traversal adds another pass for retired L1/L3 load misses (0x8d1 / 0x20d2), completed load DTLB walks (0xe08) and generic LLC-load-misses. The kernel rejected generic L1-dcache-load-misses. Events were selected from perf list and verbose Atom probes. All requested in-loop groups ran 100% of enabled time. Counts are scaled by enabled/running then divided by measured units. Unavailable values are NA. Retired events, generic LLC events and completed walks have different meanings. Six extra perf stat files include setup and teardown. They serve only as process diagnostics.

Final acceptance rebuilt the current V3 checkout in Debug, Release and ASan + UBSan with leak detection. Each passed 113/113 tests. The original ZIP passed CRC and all 599 manifest hashes, and the archived production headers and tests match the checkout. Recomputed medians from every speed repetition match the stored summaries. Across formal and targeted latency runs there are 44,000,000 operation samples and 2,000,000 timer controls.

## B1 · Allocation and return

Seed 42, mt19937. Fixed64A8 uses 64/8. Uniform cycles through 8/8, 16/16, 24/8, 32/32, 64/64, 96/32, 256/16 and 512/64. Random8 draws 1–512 B uniformly at alignment 8. Skewed selects 17, 33, 65, 73, 81, 129 or 257 B with 80% total probability and otherwise draws uniformly, always aligned to 8. MixedAlignment draws uniform sizes and a uniform power of two from 1 to 64. MixedBypass replaces about 10% with 513/8, 4096/16 or 32/128. Workloads, permutations, slots and auxiliary records are prepared outside timing.

A pair is one allocation and its return, or a replacement. Interleaved returns immediately. Warm fills then drains N after one warm-up batch. Cold uses a new empty allocator per batch and times filling plus draining, including first upstream requests and growth. Construction and destruction are outside. Churn maintains N live slots, replacing one at a time after one warm-up epoch. Interleaved and Churn repeat the same 4,096 operations, so N = 16,384 need not touch every slot. Main batches use FIFO. Fixed64A8 and MixedAlignment also test LIFO and shuffled return at N = 4,096. The PMR entry point may be devirtualized.

| MixedAlignment · 4,096 | V2 Direct ns/pair | V3 Direct ns/pair | V2 PMR ns/pair | V3 PMR ns/pair |
|---|---:|---:|---:|---:|
| Interleaved | 2.890 | 6.386 | 4.667 | 7.352 |
| Warm | 5.636 | 9.860 | 6.784 | 10.629 |
| Cold | 41.773 | 119.237 | 42.480 | 119.936 |
| Churn | 6.400 | 21.520 | 7.415 | 22.121 |

![Allocation](figures/allocation.png)

Across all 92 matched formal B1 conditions (184 version-specific speed cases), V3 has a higher median CPU time than V2. V3 first reads the available page and then its header for the free head or cursor. Sized returns recover the page address with a mask, inspect fullness and update the local free list and `used_`. Allocation also updates `used_` and checks fullness. Transitions splice the page between intrusive doubly linked lists. V2 keeps its class-wide state in the FixedBlockPool object. The extra state accesses, dependent loads, updates and branches are plausible contributors to the slowdown. Their individual costs have not been isolated.

Direct Churn falls from 156.3 to 46.5 million pairs/s. With the same logical inputs, V3 executes about 107 vs 75 instructions per pair here. For Warm, random return raises V2/V3 to 6.908/11.244 ns/pair. V3 pays more on these paths even before considering later user access.

### State changes and independent latency samples

Stable and Flip both replace the last live 64 B block 4,096 times per round. At 62 live blocks V3 stays available. At 63, each replacement opens then refills the page, producing 8,192 list transitions without growth. V2 fits 64 blocks and has no such lists. V3 Direct moves from 6.006 to 11.710 ns/pair and 97 to 135 instructions/pair. V2 stays near 3.719 ns and 70 instructions. This contrast includes state and branch effects together.

![Transitions](figures/transition.png)

[Latency](data/latency.csv) uses CLOCK_MONOTONIC, preallocated buffers and 100,000 samples per process per operation. Cold and Warm record allocation and return separately. Other cases time pairs. Nearest rank over five concatenated sample sets per condition, no trimming or overhead subtraction. The empty bracket P50 was 16 ns on both binaries. The formal and targeted phases each contain 22 million operation samples plus one million clock baselines. Values near the clock floor are difficult to separate.

| Direct Churn · ns/pair | P50 | P95 | P99 | P99.9 | Max |
|---|---:|---:|---:|---:|---:|
| MixedAlignment V2 | 28 | 40 | 47 | 54 | 7,044 |
| MixedAlignment V3 | 41 | 67 | 83 | 97 | 26,267 |

![Latency](figures/latency.png)

### Cold faults and a separate anomaly

Allocator coldness says nothing about libc, OS, caches or TLBs. For MixedAlignment Direct N = 4,096, V2 requested 210 chunks, V3 requested 80 × 4 KiB and 110 × 8 KiB, each aligned to its size. The separate 32-batch phase probe measured 128 + 48 vs 462 + 103 minor faults per batch (allocate + return). Targeted times were 41.244 vs 119.119 ns/pair. No major faults were observed in speed windows. First writes when linking freed blocks can touch new pages. The fault association alone does not establish the heap mechanism.

The timed fault counters give about 176.2 versus 565.2 minor faults per batch. Page-size alignment changes the upstream request constraints, and constructing the inline header touches each new page. Together with the upstream heap policy and free-node writes, these effects may change first-touch and page reuse behavior. The alignment, header initialization and upstream heap effects have not been isolated.

**Unresolved MixedBypass Interleaved outlier.** Direct measured 653.565/655.458 ns/pair (V2/V3), PMR 7.167/10.365. The targeted Direct results were 651.238/656.918. A [separate sensitivity check](data/sensitivity.csv) held the first 4,096 requests fixed, varying unused plan and scratch extents from 2,048 to 8,192 across 100 fresh processes. Direct still incurred about 174 minor faults per epoch against near zero via PMR. Separate single-pair latency means were only 43/48 ns for Direct. These runs have different memory and clock behavior. Do not infer a dispatch cost or general PMR advantage. The cause and individual spikes remain open.

## B2 · Application traversal and locality

A PMR-backed singly linked chain loads next and a logical ID for a rolling checksum. Node64 payloads span 16 KiB, 64 KiB, 5 MiB and 40 MiB (256, 1,024, 81,920, 655,360 nodes), crossing L1D, L2 and LLC. Node128 uses 512 and 40,960 nodes. These footprints include padding. Each visit reads only part of a node. Either link in creation order or use permutation seed 43. The two warm-up walks, construction, first touch and teardown are excluded. The timed pass only walks, updates the checksum and applies compiler barriers. Round counts are in `processed/speed_processes.csv`.

Fresh starts with a new allocator. Fragmented builds a 2N reservoir, erases N objects in a seeded permutation, keeps survivors and builds N replacements. Churned replaces 4N logical slots before linking survivors by creation ID or shuffling. Custom nodes draw 4N slot indices. STL churn cycles a 4,096-slot stream. No choice of freed object depends on an address. Containers iterate naturally with the same input keys. Vector reserves once in Fresh, unordered maps reserve before filling.

| Node64 · 5 MiB · ns/node | V2 creation | V3 creation | V2 random | V3 random |
|---|---:|---:|---:|---:|
| Fresh | 3.050 | 3.401 | 16.042 | 17.470 |
| Fragmented | 17.232 | 14.463 | 17.620 | 20.516 |
| Churned | 15.597 | 17.516 | 15.250 | 17.068 |

![Node traversal](figures/traversal.png)

For the fragmented creation-order chain at 5 MiB, V3 reduces time by 16.1%. At 40 MiB it takes 65.562 vs 95.516 ns/node, with CV 7.57% vs 11.66%. The targeted medians were 68.976 vs 93.943. Random access and churn often lost ground. The single-run [address replay](data/locality.csv) assigns node addresses to upstream spans and OS pages in disjoint groups of 64. It records mean absolute neighbor distance and same-span fractions in both visit and creation order. Tracking can change heap layout. These are separate executions.

![Address locality](figures/address.png)

For the fragmented 5 MiB chain, creation-order OS pages per window fall from 63.457 to 2.999 and completed DTLB walks per node from 0.221 to 0.032. With random links the OS counts are 63.484 and 63.211 while walks rise from 0.222 to 0.608. This is consistent with grouping allocations by page. The counters cannot assign the entire time change to a single level of the memory hierarchy.

![Cache and TLB](figures/misses.png)

Completed DTLB page walks count a subset of translation misses requiring walks. Other misses can hit a higher-level TLB. The reported traversal rates describe the measured access loops; total container construction, insertion and deletion costs require separate measurement.

| PMR · 65,536 | V2 ns/element | V3 ns/element | Request B / alignment B |
|---|---:|---:|---|
| Fragmented list | 7.314 | 3.412 | 24 / 8 |
| Fragmented map | 17.087 | 19.816 | 48 / 8 |
| Fragmented unordered_map | 7.300 | 3.389 | 24 / 8 + buckets |
| Fresh vector | 1.474 | 1.474 | 524,288 / 8 |

List and unordered_map benefited here. Map iterates by key instead of insertion order and slowed down. [Requests](data/requests.csv) include reservoir allocations. Two unordered bucket buffers of 538,456 and 1,092,856 B bypassed pooling. The contiguous vector buffer also bypassed the pool and is a control. Node shapes depend on libstdc++.

![PMR traversal](figures/containers.png)

### Cache set conflicts · hypothesis

Node128 requests use 128 B blocks with a 64 B inline page header. In Churned/Random with 512 live nodes, the dependent next-pointer and value loads show a persistent slowdown.

| Node128 · N = 512 · Churned/Random | V2 | V3 |
|---|---:|---:|
| Formal ns/node | 1.491 | 4.922 |
| Automatic retest ns/node | 1.490 | 4.928 |
| Instructions/node | 5.016 | 5.016 |
| Retired L1-miss load uops/node | 0.039 | 2.002 |
| Retired L3-miss load uops/node | 0 | 0 |
| Completed DTLB page walks/node | 0.000004 | 0.000008 |

The exact row is `B2-Churned-Node128-512-Visit-Random` in [speed](data/speed.csv) and [PMU](data/pmu.csv). The CPU 20 L1D geometry was independently confirmed from `/sys/devices/system/cpu/cpu20/cache/index0/` during final review (32 KiB, 64 B cache lines, 8 ways, 64 sets).

Under the conventional set-index model, 4,096 B page alignment, the 64 B header and the 128 B stride give

```text
addr = 4096k + 64 + 128i
set  = (addr >> 6) & 63
     = (1 + 2i) % 64
```

The first line of a block maps only to odd sets. The modeled capacity for those lines is 32 sets × 8 ways × 64 B = 16 KiB instead of the full 32 KiB. The traversal touches the next pointer and value near the start of each node. With 512 distinct first lines, the working set of accessed lines alone is 32 KiB. More generally, if the block stride S is a multiple of 64 B, the periodic set sequence has `64 / gcd(64, S / 64)` distinct sets. Finite page capacity and the actual hardware indexing mechanism constrain the distribution.

**Hypothesis supported by geometry and PMU observations.** Concentrated set mapping may explain the L1 miss increase while instruction count, L3 misses and completed page walks stay close. A future controlled experiment can alternate the block-start offset between 64 B and 128 B across pages. Both offsets permit 31 blocks of size 128 B in a 4 KiB page. This would exercise both set parities under the model while keeping page-size alignment for `from_block()`. It requires a separate layout experiment. No offset intervention or causal validation has been performed.

## B3 · Capacity and page occupancy

Five independent tracking replays per memory case produced identical byte accounts. For all six workloads at 256, 1,024, 4,096 and 16,384 live objects, fill, remove half in random order, refill the original slots, run eight churn epochs, drain and release. Fixed64A8, MixedAlignment and Skewed also retain either the first 1/32 of objects (HighWater) or one in every 32 (LongLived) at the high-water mark. The ZIP retains per-unit occupancy in `raw/trace-formal.jsonl`. [Summary](data/memory.csv) bins partial occupancy by upper quartile, separating empty and full.

`current = requested + rounding + idle + header + tail + bypass`

The first five terms cover pooled upstream storage. Requested plus rounding equals live block bytes, with free-list links inside idle capacity. Bypass is separately owned (a zero-size bypass requests one byte upstream). Utilization uses all live requested bytes including bypass divided by current. Internal loss uses rounding divided by pooled live block bytes. Zero denominators give NA. The audit verifies ownership by upstream span and checks cumulative allocated minus returned bytes at every stage. Peaks, calls, bytes and sizes (bytes:alignment:count) are recorded separately. Static objects, dynamic metadata outside the upstream, heap overhead and RSS are excluded. Unobserved dynamic metadata remains unknown.

| Bytes | V2 | V3 |
|---|---:|---:|
| Single pool | 264 | 48 |
| Pool array | 5,280 | 960 |
| SizeClassAllocator | 5,312 | 992 |
| SizeClassResource | 5,320 | 1,000 |
| MixedAlignment · 16,384 requested | 4,173,695 | 4,173,695 |
| Rounding | 375,305 | 375,305 |
| Idle | 31,672 | 28,664 |
| Header | 0 | 46,592 |
| Tail | 0 | 102,528 |
| Upstream | 4,580,672 | 4,726,784 |

![Object size](figures/footprint.png)

The historical V1 allocator object was 16,928 B, V2 was 5,312 B, and V3 is 992 B (same x86-64 ABI). The static savings come from replacing the class-wide inline chunk descriptors with page-list heads and tails. V3 moves metadata into individual dynamically allocated pages. `locked` in the memory table is idle block capacity inside nonempty units, a subset of `idle`. It is unavailable to whole-page reclamation while those live blocks remain.

The allocator object shrank by 81.3%. Initial upstream utilization at N = 16,384 fell from 91.12% to 88.30%. The 3,008 B saving in idle blocks did not cover 149,120 B of headers and tails. Class rounding did not change. V3 initially held 728 pages and grew to 740 during churn. Draining retained all 740 pages (4,808,704 B). Release returned every one.

![Storage decomposition](figures/composition.png)

| MixedAlignment · partial · V3 | Empty / total | Whole empty B | Idle B inside nonempty pages |
|---|---:|---:|---:|
| Half | 1 / 728 | 8,192 | 2,282,264 |
| LongLived | 370 / 728 | 2,437,120 | 2,080,000 |
| HighWater | 692 / 728 | 4,513,792 | 62,904 |

The same survivor count of 512 yields about 51.6% vs 95.5% of pooled upstream bytes in empty pages. With half the live objects left, only one whole page is empty. These are theoretical limits at that instant. V3 does not return empty pages on individual pooled frees. Neither the V2 chunk comparison nor an upstream return predicts an RSS drop.

![Occupancy](figures/occupancy.png)

## B4 · Page size policy

The two experimental copies change only page_size_for. The page size also sets upstream alignment, mask, end cursor and return parameters. V3 chooses 4 KiB through 256 B, 8 KiB above. With a 64 B header, capacity is floor((page bytes − 64) / block bytes). See [all classes](data/capacity.csv) and [growth counts](data/activity.csv). Fixed requests use alignment 8. Nodes of 64 and 320 B test both sides of the threshold.

| Block B | 4 KiB blocks / tail B | 8 KiB blocks / tail B | V3 blocks |
|---:|---:|---:|---:|
| 8 | 504 / 0 | 1,016 / 0 | 504 |
| 64 | 63 / 0 | 127 / 0 | 63 |
| 256 | 15 / 192 | 31 / 192 | 15 |
| 320 | 12 / 192 | 25 / 128 | 25 |
| 512 | 7 / 448 | 15 / 448 | 15 |

| MixedAlignment · N = 4,096 | K4 | Grouped V3 | K8 |
|---|---:|---:|---:|
| Initial pages | 306 | 190 | 156 |
| Initial upstream B | 1,253,376 | 1,228,800 | 1,277,952 |
| Cold ns/pair | 122.557 | 119.232 | 120.065 |
| Minor faults / cold batch | 580.2 | 565.2 | 577.2 |
| Warm ns/pair | 10.162 | 9.817 | 9.182 |
| Churn ns/pair | 23.483 | 21.518 | 17.892 |
| List transitions / churn pair | 0.886 | 0.647 | 0.553 |

![Page policy](figures/policy.png)

The production policy remains Grouped, preserving lower upstream demand in the representative 4,096-object case while allowing larger pages for wide classes.

K8 uses fewer pages and transitions in this churn trace, but holds the most bytes initially. At 256 live objects, utilization is 46.1% / 44.8% / 31.4% in table order. Even when a fixed class uses the same geometry, compiled constant and grouped policies differ. For Fixed64A8 Warm, K4 and V3 took 6.357 and 7.499 ns/pair. Geometry alone cannot explain those differences. Fragmented Node320 V3 had the highest formal CV (45.28%, still 23.06% in automatic repeats). Its 6.420 ns/node vs K8’s 6.464 is inconclusive.

## B5 · Mechanism controls

The production cursor exhaustion check survives in `assembly/V3-PagePool.s` as a compare and conditional jump before advancing. Unchecked removes that guard and retains the later fullness test. Only PagePool calls the unchecked path with capacity available. Interleaved, Warm and Churn preferentially reuse freed blocks, limiting exposure to bump allocation. Fixed64A8 Warm measured 7.481 vs 7.594 ns/pair (automatic 7.477 vs 7.610), about 98.7 vs 102.6 instructions. Register use and layout also differ. There is no consistent reason here to remove the check.

| Churn · 4,096 replacements | Tail ns/pair | Head ns/pair | Head changes · tail policy | Head changes · head policy |
|---|---:|---:|---:|---:|
| Fixed64A8 | 22.188 | 20.205 | 1,827 | 8,192 |
| Fixed320A8 | 30.387 | 20.109 | 3,988 | 8,152 |
| MixedAlignment | 21.458 | 28.748 | 1,328 | 5,545 |

Head only changes insertion when a full page reopens. In the independent post-warm replay, `head_changes` models changes on filling and reopening, checked against the next actual owner. `switches` compares consecutive allocation owners within a class. They can differ. In mixed churn the latter rose from 1,325 to 3,022, with 0 vs 2 empty pages among 198. The mixed slowdown persisted in automatic repeats (21.559 vs 28.786). Head improved fixed-size churn despite more head changes. Fragmented creation-order Node64 took 14.857 vs 14.913 ns/node. Neither policy dominates.

![Ablation](figures/ablation.png)

V3 retains the cursor exhaustion guard and tail insertion. Empty Page Reclamation is the next architectural study. The recorded occupancy data provides its V3 baseline.

## Interpretation and reproduction

V3 trades additional page management for a smaller allocator and more clustered reuse. The traversal benefit depends on the history of holes and the next consumer’s visit order. Application speed cannot be predicted from either metric alone. This single-platform, single-threaded study does not establish multi-core behavior, long-term RSS or a general reclamation policy. Timing, counter and tracking passes are deliberately separate. Pairs reuse deterministic streams, so individual observations within a process are correlated.

From the repository root on the recorded host, use a non-root shell with CPU 20 allowed. Requires GCC, CMake, Ninja, Catch2 3, Google Benchmark CMake config, Python 3.12+, taskset, binutils, perf and a plotting interpreter with NumPy and Matplotlib. The scripts discover the existing sibling build and plot virtual environment or use installed packages. Set `BENCHMARK_DIR` and `PLOT_PYTHON` for custom paths. No installation or system changes. The raw Atom event encodings are gated to this model and topology. Other platforms can yield NA.

Run either smoke alone or the complete workflow. Each starts a new time-stamped directory. Full runs automatically build all configurations, validate, smoke, measure, retest, diagnose, summarize, plot and verify the ZIP. `--resume` accepts an interrupted run with unchanged binaries. The measured commands are preserved in `logs/commands.jsonl` and the auxiliary diagnostic commands in `raw/sensitivity.jsonl`.

```bash
python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --finish
```

Reprocess this local run without repeating completed measurements, or redraw directly from published CSV. The packager creates a distinct filename if a ZIP already exists. Only the explicit `--publish` option copies selected identical or new files into the study.

```bash
bash benchmarks/size_class_allocator/v3/scripts/finish.sh build/benchmarks/v3/results/v36
MPLCONFIGDIR="$PWD/build/benchmarks/v3/tmp/mpl" XDG_CACHE_HOME="$PWD/build/benchmarks/v3/tmp" \
  ../MyCppContainer/build/benchmark-plot-venv/bin/python -B benchmarks/size_class_allocator/v3/scripts/plot.py \
  benchmarks/size_class_allocator/v3 build/benchmarks/v3/redrawn
```

After extracting the ZIP, from inside `MyCppAllocator_V3_Benchmark/` regenerate tables and figures locally in the extracted directory, or rebuild from the embedded source trees on the same host. Verify the original manifest before regenerating files.

```bash
python3 -B -c 'import pathlib,hashlib,json; files=json.load(open("manifest.json"))["files"]; assert all(hashlib.sha256(pathlib.Path(f).read_bytes()).hexdigest()==d["sha256"] for f,d in files.items()); print(len(files))'
python3 -B benchmarks/size_class_allocator/v3/scripts/summarize.py .
python3 -B benchmarks/size_class_allocator/v3/scripts/diagnose.py . --read-only
export BENCHMARK_DIR="$HOME/Desktop/MyCppContainer/build/allocator-study/release/_deps/googlebenchmark-build"
export PLOT_PYTHON="$HOME/Desktop/MyCppContainer/build/benchmark-plot-venv/bin/python"
MPLCONFIGDIR="$PWD/build/mpl" XDG_CACHE_HOME="$PWD/build/cache" "$PLOT_PYTHON" -B benchmarks/size_class_allocator/v3/scripts/plot.py .
FROZEN="$PWD/source" python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --finish
```

The last two commands assume Matplotlib and NumPy in the selected Python and an accessible Google Benchmark installation for rebuilding. [Inventory](data/inventory.json) covers the primary pipeline. The ZIP adds raw JSONL, little-endian unsigned 64-bit nanoseconds in gzip files (allocation half first for split batches), assembly, patches, PMU probes and per-process CSV. The 100 sensitivity runs and six whole-process perf diagnostics are counted separately in `status.json`.
