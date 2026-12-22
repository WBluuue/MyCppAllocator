# SizeClassAllocator V4 — Empty Page Reclamation

[English](README.md) · [简体中文](README.zh-CN.md)

[Matrix](data/matrix.csv) · [Speed](data/speed.csv) · [PMU](data/pmu.csv) · [Memory](data/memory.csv) · [Activity](data/activity.csv) · [Latency](data/latency.csv) · [Inventory](data/inventory.json) · [Source](data/versions.json)

[Environment](data/environment.txt) · [Measurement identity](data/measurement.json) · [Retest selection](data/selection.json)

Final single-thread study. The original full archive is `build/benchmarks/v4/MyCppAllocator_V4_Benchmark.zip` (36,894,587 B; SHA-256 cf75119442e7a425ed0207b1ccef3e06bc979ab15def8545fe11c2925c8acfbe). The repository publishes summary tables, code and figures; individual latency samples, raw PMU and trace records remain in the local ZIP. Finalization recomputed all 11 processed files and 12 figures from that archive with identical bytes.

This report describes run **v44_run**. V4 changes page ownership and retention. Its objective is to reduce retained storage after demand falls, and quantify the cost of acquiring pages again. All comparisons remeasure the two source baselines with matched logical traces.

## Source and controls

V3 uses v3.0.0 (06716f053a45adbe31094c83450a5d5ec74e04bc). E1 is the unchanged V4 production tree (8f8e3dd64644c8fd0a3db57fda5a6740f61bce66). All eight binaries have isolated includes. The ZIP contains production/test snapshots, the V3→E1 patch, minimal E1 variant patches, tree digests and compile commands. Mapping, alignment, page geometry and the nonpooled path are shared.

| Arm | Limit | Representation | PagePool B | Allocator B |
| --- | --- | --- | --- | --- |
| V3 | unlimited | Available List | 48 | 992 |
| E0 | 0 | None | 48 | 992 |
| E1 | 1 | Single pointer | 56 | 1,152 |
| L1 | 1 | Intrusive list + count | 72 | 1,472 |
| L2 | 2 | Intrusive list + count | 72 | 1,472 |
| L4 | 4 | Intrusive list + count | 72 | 1,472 |
| L8 | 8 | Intrusive list + count | 72 | 1,472 |
| KeepNew | 1 | Single pointer | 56 | 1,152 |

E0 removes empty ownership. E1 keeps the older page on conflict. L1–L8 share one intrusive list/counter implementation with FIFO reuse and KeepOld. KeepNew differs from E1 only in which page is returned on conflict. V3 places both partial and empty pages in Available, so its selection rule also differs from all bounded policies. E1/L1 have equivalent logical semantics but different storage and generated code.

## Environment and methods

Intel Core i9-14900HX, CPU 20 (E-core), L1D 32 KiB / 64 B lines / 8 ways / 64 sets, L2 4 MiB shared by CPUs 20–23, LLC 36 MiB, OS pages 4096 B. Arch Linux, GCC 16.2.1, C++20, Release -O3 -DNDEBUG, Google Benchmark barriers and custom timers. Kernel, libc, compiler options, sysfs power settings, perf selectors and exact commands are archived in environment/ and logs/. No system tuning was applied.

Kernel 6.18.64-1-lts; glibc 2.44; powersave; Turbo allowed; global SMT active, CPU 20 sibling list 20. Available memory at capture was 5,067,567,104 B out of 16,356,089,856 B. Raw command logs and per-process measurements retain the actual environment.

| Group | Speed | PMU | Trace | Latency |
| --- | --- | --- | --- | --- |
| B1 | 114 | 114 | 114 | 36 |
| B2 | 18 | 18 | 64 | 0 |
| B3 | 140 | 140 | 147 | 42 |
| B4 | 36 | 36 | 44 | 44 |
| Control | 0 | 0 | 0 | 2 |

Formal speed processes: 1,540; independent retest speed processes: 1,230 (73 matched sets). PMU: 924 processes; tracking: 463 processes, 2,900 snapshots. Latency processes formal / retest: 620 / 530, with 26,214,400 / 20,316,160 operation or isolated event samples and 655,360 timer controls in total.

V3 and V4 passed all Debug, Release and ASan+UBSan regression suites (113/113 and 117/117). All eight arms validated all 20 classes, FIFO/retention/actual upstream return identities, disjoint live blocks, payload integrity, failure recovery and all-class bounds. Debug and sanitized short traces passed. The complete formal matrix passed smoke. The Catch2 listing initially needed XDG_RUNTIME_DIR redirected to the run temporary directory because the sandbox could not write /run/user/1000; the retry passed.

Fixed seed 42 and V3 request definitions. Uniform, Random8, Skewed and MixedAlignment follow the V2/V3 generator. Each matched set rotates arm order and shuffles sets per repetition. Standard speed measures at least 100 ms cumulative thread CPU time per process, five processes per cell; Cold creates/destroys each allocator outside timing. Warm and Repeated warm once and continue without release. Churn maintains N live slots and replays the same 4096 replacement positions per epoch. An allocation/return pair is one unit, as is a return/allocation replacement.

Isolated Reclaim/Growth/Replace/Reuse/Access use 2,048 fresh fixtures per speed process and monotonic wall intervals. Regrow uses 48 fresh high-water fixtures, reporting time per reallocated object. Initialization, scratch preparation, prior frees and destruction are excluded. Reuse and Access measure a batch of n blocks, dividing speed time by n; single latency observations remain entire event/batch ns. The fault probe brackets measured work, outside its clock interval. The control timer uses the same clock and compiler barrier. Short events are sensitive to this overhead.

Latency uses independent processes and preallocated arrays, split allocate/deallocate intervals for regular workloads (32,768 of each per process), 8,192 raw event samples per isolated condition. Empty timer P50 V3/E1 = 16/16 ns. Percentiles use nearest rank on concatenated samples, with no removal or timer subtraction. Speed median, mean, sample SD and CV are computed across processes. Formal median CV=1.80%; 27/308 cases exceed 5%. 0 formal cells report nonzero median major faults.

Separate PMU processes use user-mode perf_event_open groups selected against the Atom perf stat probe. Three processes per cell, 131,072 ordinary units or 512 isolated fixtures (16 Regrow) per group; rounding up complete batches is recorded. 7,392/7,392 event observations valid, minimum valid running fraction 100.0%. Raw counts are scaled by enabled/running and divided by counted units. The retired load miss events (0x8d1 and 0x20d2) and completed load walks (0xe08) have distinct meanings. Completed walks are only translation misses requiring page walks. Isolated-event PMU enable/disable calls bracket the event and add user-mode instrumentation instructions.

Automatic retests select any comparison with CV >5%, extreme median ratio >2 or overlapping process ranges. Targeted checks include B4, B1 isolated events and MixedAlignment Cold. Retest all members of the selected set for five more processes. Retest latency covers selected conditions, B4 and the timers. Selection reasons are in data/selection.json. Phase summaries remain separate.

## B1 · Allocation and return

Across 57 matched formal B1 speed conditions, E1 has a lower median in 10, a higher median in 47, with remaining equal. Different paths have different denominators. The following matched batch timings are CPU ns/pair.

| MixedAlignment · N=4096 | V3 Direct | E1 Direct | V3 PMR | E1 PMR |
| --- | --- | --- | --- | --- |
| Interleaved | 7.202 | 10.023 | 8.260 | 10.870 |
| Warm | 10.278 | 127.942 | 10.712 | 126.844 |
| Cold | 123.095 | 135.282 | 122.170 | 138.049 |
| Churn | 23.413 | 22.702 | 24.613 | 26.196 |

![Allocation throughput](figures/allocation.png)

| MixedAlignment Warm N=4096 · Direct | V3 | E1 |
| --- | --- | --- |
| Million pairs/s | 97.30 | 7.82 |
| Instructions/pair | 111.79 | 151.27 |
| Cycles/pair | 41.91 | 185.57 |
| Minor faults/batch | 0.00 | 517.01 |
| Page allocations/batch | 0 | 170 |
| Page returns/batch | 0 | 170 |

MixedAlignment Interleaved has zero allocations or returns upstream after warmup on both arms. Its 4,096 pairs each empty and reuse a page; E1 also moves each page between the partial list and the retained pointer. The selected MixedAlignment N=4096 Churn trace has zero page acquisition, reclamation or empty transitions in all eight observed post-warm epochs. Its Direct times and tails remain close; the PMR times differ slightly. These results bound the observed overhead of the extra empty check under occupied capacity.

| MixedAlignment Cold N=4096 | V3 | E1 |
| --- | --- | --- |
| minor_round | 564.17 | 564.19 |
| major_round | 0.00 | 0.00 |

MixedAlignment Warm Direct rises from 10.278 to 127.942 ns/pair. Retest: 10.259/127.408. E1 acquires and returns 170 extra pages per batch, with about 517 minor faults versus near zero on V3. Cold has similar fault counts across versions, while E1 does much of the upstream return during the timed drain (V3 returns at destruction outside timing).

With V4, Warm describes a pre-used allocator. Additional upstream calls after a large batch are part of the retention policy and included in timing. Cold begins with zero owned pages while OS and upstream heap state may be warm. V4 returns excess empty pages inside the measured drain, whereas part of the V3 return work occurs during destruction outside timing. A complete allocator lifecycle would require a different timing boundary. Fault counts are per complete measured round.

| 64 B control | Scope | V3 ns/unit | E1 ns/unit | V3 instructions/unit | E1 instructions/unit |
| --- | --- | --- | --- | --- | --- |
| NonEmpty | CPU pair | 6.795 | 6.676 | 108.0 | 114.0 |
| Retained | CPU pair | 6.780 | 9.661 | 108.0 | 148.0 |
| Reclaim | wall return | 18.250 | 26.357 | 82.0 | 238.0 |
| Growth | wall allocation | 17.502 | 40.953 | 97.0 | 509.0 |
| Cycle | CPU pair | 7.173 | 8.144 | 112.4 | 125.8 |

![Controlled page paths](figures/paths.png)

| 64 B control | Arm | Page allocs | Page returns | Partial→empty | Empty reuse |
| --- | --- | --- | --- | --- | --- |
| NonEmpty | V3 | 0 | 0 | 0 | 0 |
| NonEmpty | E1 | 0 | 0 | 0 | 0 |
| Retained | V3 | 0 | 0 | 4,096 | 4,096 |
| Retained | E1 | 0 | 0 | 4,096 | 4,096 |
| Reclaim | V3 | 0 | 0 | 1 | 0 |
| Reclaim | E1 | 0 | 1 | 1 | 0 |
| Growth | V3 | 0 | 0 | 0 | 1 |
| Growth | E1 | 1 | 0 | 0 | 0 |
| Cycle | V3 | 0 | 0 | 2 | 2 |
| Cycle | E1 | 1 | 1 | 2 | 1 |

NonEmpty maintains two live 64/320 B blocks and replaces the last, so a return never empties the page. Retained maintains one live block and forces a Partial→Empty→Partial cycle on every pair. Each observed epoch is 4096 pairs with zero upstream calls. Reclaim prepares two full pages, drains A then all but the last block of B, and times that last return. Growth performs that replacement, fills one page, then times one more allocation. V3 has existing capacity for the Growth control. Cycle repeatedly fills capacity+1 blocks then drains, without a release between rounds; it includes both growth and reclamation costs. Path differences include branches, list and upstream changes together.

Per-operation latency (wall ns):

| MixedAlignment · N=4096 | Arm | Operation | P50 | P95 | P99 | P99.9 | Max |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Warm | V3 | allocate | 27 | 33 | 40 | 46 | 51,460 |
| Warm | V3 | deallocate | 21 | 25 | 34 | 38 | 47,535 |
| Warm | E1 | allocate | 23 | 41 | 2,251 | 3,553 | 11,410 |
| Warm | E1 | deallocate | 22 | 59 | 747 | 1,994 | 85,496 |
| Churn | V3 | allocate | 29 | 41 | 45 | 50 | 23,586 |
| Churn | V3 | deallocate | 23 | 37 | 41 | 44 | 5,832 |
| Churn | E1 | allocate | 28 | 40 | 43 | 49 | 6,695 |
| Churn | E1 | deallocate | 23 | 38 | 41 | 44 | 47,308 |

![Allocation and return tails](figures/tails.png)

In 64 B NonEmpty, the direction of the small time gap differs from the instruction count, and E1 formal CV exceeds 5%. Retained adds roughly 40 instructions/pair and raises time from 6.780 to 9.661 ns. Reclaim/Growth measure single events close to the timer floor, so the PMU counts and actual upstream return identity are important context. The Warm allocation P99/P99.9 increase from 40/46 to 2,251/3,553 ns and return from 34/38 to 747/1,994 ns. The retest E1 allocation P99/P99.9 are 2,262/3,586 and return 750/2,017 ns. Churn tails remain similar in the selected mixed-size trace, where capacity mostly stays occupied.

## B2 · Memory lifecycle

Independent tracking wraps the same allocator through PMR. Upstream spans carry unique allocation IDs. The reference model uses the actual block-to-page mask plus an independent class/capacity calculation, records used counts, verifies FIFO and exact deallocation identity after each operation, and checks every snapshot. Occupancy entries in raw/trace-formal.jsonl contain allocation ID, upstream base address, class size and live count. Absolute addresses vary with ASLR and tracking overhead.

Current upstream bytes = requested pooled live bytes + class rounding + idle block bytes + inline headers + page tails + bypass allocation bytes. Live block bytes = requested + rounding. Locked idle bytes are a subset of idle in nonempty pages. Empty bytes include entire retained empty pages. Utilization = total requested live bytes (including bypass requests) / outstanding upstream bytes. Zero denominators use N/A. Static objects, untracked dynamic metadata, allocator overhead and RSS are separate.

Lifecycle records Initial (empty allocator), Peak, Drawdown, Idle (unchanged snapshot, no artificial sleeping), Regrowth, Drain and Release. HighWater keeps the first N/32; LongLived retains every 32nd; RandomHalf uses V3 seed-42 permutation to keep half; Drain releases all. Regrowth reissues the original freed request slots. Interleaved, batch and churn traces separately record warm/steady/drain; Churn observes eight epochs after warmup.

| MixedAlignment · N=16384 | Arm | Peak B | Drawdown B | Pages | Empty pages | Locked idle B | Reclaimed B | Drain B |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| HighWater | V3 | 4,726,784 | 4,726,784 | 728 | 692 | 62,904 | 0 | 4,726,784 |
| HighWater | E1 | 4,726,784 | 299,008 | 53 | 17 | 62,904 | 4,427,776 | 98,304 |
| LongLived | V3 | 4,726,784 | 4,726,784 | 728 | 370 | 2,080,000 | 0 | 4,726,784 |
| LongLived | E1 | 4,726,784 | 2,363,392 | 372 | 14 | 2,080,000 | 2,363,392 | 98,304 |
| RandomHalf | V3 | 4,726,784 | 4,726,784 | 728 | 1 | 2,282,264 | 0 | 4,726,784 |
| RandomHalf | E1 | 4,726,784 | 4,726,784 | 728 | 1 | 2,282,264 | 0 | 98,304 |
| Drain | V3 | 4,726,784 | 4,726,784 | 728 | 728 | 0 | 0 | 4,726,784 |
| Drain | E1 | 4,726,784 | 98,304 | 20 | 20 | 0 | 4,628,480 | 98,304 |

![Lifecycle upstream storage](figures/lifecycle.png)

At the 16,384-object peak both baselines hold 4,726,784 B. E1 drawdown retains 299,008 B for HighWater (93.67% below peak), 2,363,392 B for LongLived (50.00% below peak), and 4,726,784 B for RandomHalf. The scattered survivors lock many partially occupied pages. The fully drained E1 allocator holds 98,304 B across 20 classes: 16 × 4,096 + 4 × 8,192. Sparse class activation keeps less. For this peak, 4,628,480 B (97.92%) has been returned upstream by drain; release returns the rest.

![Page capacity decomposition](figures/composition.png)

| MixedAlignment · N=16384 | V3 ns/alloc | E1 ns/alloc | V3 new pages | E1 new pages |
| --- | --- | --- | --- | --- |
| HighWater | 10.752 | 50.844 | 0 | 675 |
| LongLived | 7.860 | 11.246 | 0 | 356 |
| RandomHalf | 12.892 | 11.350 | 0 | 0 |

HighWater actually returns 675 pages, LongLived returns 356, and RandomHalf returns none at drawdown; the sole empty RandomHalf page fits E1’s allowance. The regrowth cost follows this distinction broadly. RandomHalf isolated speed reverses ranking in the retest (V3 13.410 vs E1 18.734 ns/alloc, both CV above 30%); its relative timing remains inconclusive despite exactly matching page growth counts.

Regrow includes only the allocation of freed slots, with the original peak and drawdown established outside the interval. Retaining more empty pages avoids some allocation calls but raises idle storage. Returning pages upstream does not guarantee that the OS immediately reclaims physical memory.

## B3 · Retention limits and representation

Repeated batches use 1/2/4/8/16 full pages plus the 1-page and 8-page boundaries at +1 block, for 64 B and 320 B classes. The retention list arms have identical structure and FIFO selection; E1 and L1 are semantically equivalent. Trace activity reports four post-warm batches and per-batch deltas. The 64 B capacity is 63 blocks and the 320 B capacity is 25. Each ordinary round returns every allocated block in creation order.

| Arm | N=63 ns/pair | N=64 ns/pair | N=64 new pages/batch | N=1008 ns/pair | N=1008 new pages/batch | N=1008 drain B |
| --- | --- | --- | --- | --- | --- | --- |
| V3 | 7.049 | 7.308 | 0 | 7.773 | 0 | 65,536 |
| E0 | 8.539 | 9.149 | 2 | 9.115 | 16 | 0 |
| E1 | 7.587 | 7.986 | 1 | 9.077 | 15 | 4,096 |
| L1 | 7.877 | 8.661 | 1 | 9.429 | 15 | 4,096 |
| L2 | 7.771 | 8.047 | 0 | 9.344 | 14 | 8,192 |
| L4 | 7.771 | 7.971 | 0 | 9.294 | 12 | 16,384 |
| L8 | 7.907 | 8.101 | 0 | 9.119 | 8 | 32,768 |

![Repeated batch time](figures/retention_speed.png)

![Retained space and upstream calls](figures/retention_space.png)

![Single-pointer and list representation](figures/representation.png)

| Fixed320A8 Repeated N=400 | Formal ns/pair | Retest ns/pair | Minor faults/batch | Page allocs/batch | Drain B |
| --- | --- | --- | --- | --- | --- |
| V3 | 8.067 | 8.225 | 0.000 | 0 | 131,072 |
| E0 | 90.195 | 91.644 | 32.000 | 16 | 0 |
| E1 | 83.264 | 82.914 | 28.000 | 15 | 8,192 |
| L1 | 83.491 | 83.411 | 28.000 | 15 | 8,192 |
| L2 | 73.774 | 73.516 | 24.000 | 14 | 16,384 |
| L4 | 55.212 | 55.334 | 16.000 | 12 | 32,768 |
| L8 | 10.699 | 10.749 | 0.000 | 8 | 65,536 |

| MixedAlignment Warm N=4096 | Formal ns/pair | Retest ns/pair | New pages/batch | Minor faults/batch | Drain B |
| --- | --- | --- | --- | --- | --- |
| V3 | 10.240 | 10.249 | 0 | 0.00 | 1,228,800 |
| E0 | 137.712 | 136.318 | 190 | 565.01 | 0 |
| E1 | 126.978 | 125.088 | 170 | 517.00 | 98,304 |
| L1 | 127.401 | 127.357 | 170 | 517.01 | 98,304 |
| L2 | 69.830 | 69.127 | 157 | 247.00 | 167,936 |
| L4 | 16.226 | 16.308 | 135 | 0.00 | 290,816 |
| L8 | 15.600 | 15.776 | 100 | 0.00 | 499,712 |

![Mixed workload capacity and faults](figures/mixed_retention.png)

Across the tested Fixed64A8 repeated batches, the median minor faults per batch remain near zero for all capacities, including E0 and E1 where upstream page calls continue. For Fixed320A8 (8 KiB pages), N=400 gives about 32, 28, 24, 16 and 0 faults per batch for E0/E1/L2/L4/L8, respectively. L8 still allocates eight pages per batch. Page sizes, alignments, heap layout, coalescing of freed chunks, first-touch and glibc release/reuse policy may jointly affect the result. The experiment neither observed a particular trim operation nor established that larger pages cannot reuse mapped physical pages. A separate heap-policy study could investigate trim thresholds.

L4 is a useful measured compromise for MixedAlignment Warm: 16.226 ns/pair at 290,816 B retained, versus L8 at 15.600 ns/pair and 499,712 B. For Fixed320A8 N=400, L8 still has a substantial measured speed advantage over L4 (10.699 vs 55.212 ns/pair, consistent retests). E1 and L1 exhibit equal page counts, but L1 owns an extra list tail and count and maintains links at the empty-page boundary. Its 1,472 B allocator is larger than E1’s 1,152 B. Different code layout and upstream effects can also influence the measured gap.

For the 64 B one-page boundary, E1 and L1 need one new page when N rises from 63 to 64, while L2 and larger reuse two retained pages. For 320 B N=400, E1, L4 and L8 measure 83.264, 55.212 and 10.699 ns/pair; their retests preserve this pattern. In MixedAlignment Warm at N=4096, L4 and L8 still acquire 135 and 100 pages per round, but minor faults reach zero and time drops sharply. Retests preserve this nonlinear effect. Aligned heap allocation and page first-touch/reuse are plausible contributors; the exact libc policy or heap layout has not been isolated.

The measured page acquisition count changes when the number of pages exceeds the retention limit. The corresponding speed changes can also depend on upstream allocation, deallocation, caching and page faults. E1 and L1 share the same retained bytes/calls in these traces but differ in object size and generated code. No universal optimal capacity is implied; the appropriate limit depends on batch size, idle duration and memory budget.

## B4 · KeepOld vs KeepNew

E1 and KeepNew each own at most one empty page. The fixture first fills and initializes two pages, A and B. A is drained first, then B except the last block. The measured replacement is the last B return, which causes exactly one upstream return. KeepOld retains allocation ID A; KeepNew retains B. The actual return identity and reuse owner are verified in tracking. Immediate uses no extra interference; Between sweeps one byte per cache line in a preallocated 256 KiB buffer between A and B drains; After sweeps the same buffer after replacement before reuse. All other work is identical.

Replace values below are wall ns per last return. Reuse and Access are wall ns per block averaged over one whole retained-page event. Access runs after reallocation, initializes the payload with memset and observes a checksum. The nested upstream P50/P99 measure the actual deallocation through a separately timed forwarding resource. They cannot be subtracted from the complete return time to derive a precise list cost.

| 320 B fixture | E1 formal | KeepNew formal | E1 retest | KeepNew retest |
| --- | --- | --- | --- | --- |
| Replace / Immediate | 28.819 | 34.558 | 28.931 | 32.266 |
| Replace / Between | 41.514 | 44.161 | 42.179 | 44.014 |
| Reuse / Immediate | 4.018 | 4.069 | 4.065 | 4.013 |
| Reuse / Between | 4.559 | 4.150 | 5.041 | 4.193 |
| Reuse / After | 5.038 | 4.915 | 4.933 | 4.831 |
| Access / Immediate | 8.195 | 8.198 | 8.202 | 8.201 |
| Access / Between | 9.334 | 9.343 | 9.330 | 9.483 |
| Access / After | 9.433 | 9.364 | 9.374 | 9.358 |

| 320 B nested upstream return · wall ns | E1 P50 | KeepNew P50 | E1 P99 | KeepNew P99 |
| --- | --- | --- | --- | --- |
| Immediate | 21 | 23 | 22 | 24 |
| Between | 33 | 40 | 36 | 57 |

![Replacement and upstream return](figures/replacement.png)

![Reuse and payload access](figures/reuse.png)

| 320 B Reuse | Arm | Instructions/block | L1 misses/block | L3 misses/block | Walks/block |
| --- | --- | --- | --- | --- | --- |
| Immediate | E1 | 60.440 | 0.078 | 0.000 | 0.000 |
| Immediate | KeepNew | 60.440 | 0.079 | 0.000 | 0.000 |
| Between | E1 | 60.440 | 0.884 | 0.000 | 0.000 |
| Between | KeepNew | 60.440 | 0.861 | 0.000 | 0.000 |
| After | E1 | 60.440 | 1.260 | 0.000 | 0.000 |
| After | KeepNew | 60.440 | 1.275 | 0.000 | 0.000 |

![Reuse PMU counters](figures/reuse_pmu.png)

| Repeated capacity+1 · CPU ns/pair | E1 formal | KeepNew formal | E1 retest | KeepNew retest |
| --- | --- | --- | --- | --- |
| Fixed64A8 | 8.270 | 9.161 | 8.273 | 8.615 |
| Fixed320A8 | 9.972 | 11.346 | 9.978 | 11.445 |

For 320 B, KeepNew improves reuse after Between interference (4.150 vs 4.559 wall ns/block, retest 4.193 vs 5.041), but Immediate reuse and Access are close. Replace Immediate and both capacity+1 Cycle cases favor KeepOld in formal and retest results. The retired L1 load miss contrast between policies is small compared with the increase caused by cache interference itself. The observed reuse gain is therefore conditional and does not establish a net lifecycle benefit for KeepNew.

The recently emptied page may have hotter blocks or metadata, and the older page may have less favorable locality when returned to the upstream. Those are hypotheses; the cache/TLB counters do not establish a general locality advantage. Both policies also release a different aligned upstream allocation and can change heap behavior. Counter and timing passes are separate executions; a relative winner can change with page size, interference and phase. This experiment evaluates time locality under two fixed page histories and does not establish a general LRU policy or spatial-locality effect.

## Limitations and reproduction

Single thread and host; CPU affinity leaves shared-cache neighbors, interrupts, frequency and ASLR uncontrolled. Upstream behavior remains libc-dependent. Clocks and tracking influence execution, especially isolated tiny events. PMU counters are user-mode observations with separate phases; missing events are N/A. The raw latency values include timer overhead and all outliers. Five process observations bound precision. The complete formal and retest data, including unfavorable results, are preserved.

From repository root, run with CPU 20 allowed. Dependencies are GCC/C++20, CMake, Ninja, Catch2 3, Google Benchmark 1.9+, Python 3.12+, taskset, perf, NumPy and Matplotlib. The runner discovers the existing sibling Google Benchmark build. BENCHMARK_DIR and PLOT_PYTHON select alternatives. A fresh run never replaces an earlier archive.

```bash
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --finish
```

Recompute and package the existing run, without measuring again:

```bash
bash benchmarks/size_class_allocator/v4/scripts/finish.sh build/benchmarks/v4/results/v44_run
```

From inside the extracted ZIP, verify the manifest and independently recompute CSV and plots. To rebuild measured versions, set FROZEN to the included source directory and use the same runner with an accessible benchmark package. The gzip latency arrays are little-endian unsigned 64-bit nanoseconds, split arrays contain allocation samples first.

```bash
python3 -B -c 'import hashlib,json,pathlib; m=json.load(open("manifest.json"))["files"]; assert all(hashlib.sha256(pathlib.Path(k).read_bytes()).hexdigest()==v["sha256"] for k,v in m.items()); print(len(m))'
python3 -B benchmarks/size_class_allocator/v4/scripts/summarize.py .
MPLCONFIGDIR="$PWD/build/mpl" XDG_CACHE_HOME="$PWD/build/cache" python3 -B benchmarks/size_class_allocator/v4/scripts/plot.py .
FROZEN="$PWD/source" python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --finish
```

The finalized single-thread allocator retains E1 KeepOld for its predictable one-page-per-class bound and small metadata. The larger retention limits and KeepNew remain experimental comparisons. This completes V1–V4; concurrency is a later research phase requiring a separate design.
