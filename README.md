# MyCppAllocator

## Overview

MyCppAllocator is a C++20 header-only memory allocator library for studying how
size classes, alignment and reuse affect fragmentation, locality, allocation
latency and memory utilization. The current allocators are single-threaded.

V3 retains **20 grouped size classes** and manages small blocks through
page-local free lists. The allocator object shrinks from 5,312 B in V2 to
992 B in V3 on the measured x86-64 build. Concentrating reuse within a page
improves some fragmented traversal workloads, while page management adds
allocation and deallocation overhead. Address-based page ownership also
establishes the foundation for V4's independent empty-page reclamation.

| Milestone | Evidence |
| --- | --- |
| Correctness | 113 Catch2 cases across Debug, Release and ASan + UBSan |
| V1 baseline | 427 formal speed cases, 193 memory traces |
| V1 vs V2 | 240 formal speed cases, 400 memory traces, 12 million formal operation samples |
| V2 vs V3 | 402 formal speed cases, 480 memory traces, 22 million formal operation samples |

## Benchmark Reports

| Study | English | 简体中文 |
| --- | --- | --- |
| Benchmark overview | [Methods and reproduction](benchmarks/README.md) | [实验方法与复现](benchmarks/README.zh-CN.md) |
| SizeClassAllocator V1 | [Full report · B1–B8](benchmarks/size_class_allocator/v1/README.md) | [完整报告 · B1–B8](benchmarks/size_class_allocator/v1/README.zh-CN.md) |
| V1 vs V2 · Grouped size classes | [Full report · B1–B5](benchmarks/size_class_allocator/v2/README.md) | [完整报告 · B1–B5](benchmarks/size_class_allocator/v2/README.zh-CN.md) |
| V2 vs V3 · Page-local allocation | [Full report · B1–B5](benchmarks/size_class_allocator/v3/README.md) | [完整报告 · B1–B5](benchmarks/size_class_allocator/v3/README.zh-CN.md) |

## Project Status

| Stage | Focus | Status |
| --- | --- | --- |
| V0 | Allocator migration and regression tests | Complete |
| V1 | Basic size class allocator, PMR integration and performance baseline | Complete |
| V2 | Grouped size classes and constexpr lookup table | Complete |
| V3 | Page-local allocation and page lookup | Complete |
| V4 | Empty page reclamation and retention | Next |
| V5 | Optimizations guided by measurements | Optional |
| Multithreaded allocation | Concurrency and cross-thread ownership | Later research |

## Components

| Public API | Responsibility |
| --- | --- |
| [FixedBlockPool](include/mycppallocator/fixed_block_pool.hpp) | Aligned blocks with fixed or growable capacity |
| [`ObjectPool<T>`](include/mycppallocator/object_pool.hpp) | Typed construction and explicit destruction on a fixed-block pool |
| [ArenaAllocator](include/mycppallocator/arena_allocator.hpp) | Variable-size slab allocation, reset and bulk release |
| [SizeClassAllocator](include/mycppallocator/size_class_allocator.hpp) | Page-local grouped small-block pools, upstream bypass and sized deallocation |
| [SizeClassResource](include/mycppallocator/size_class_resource.hpp) | Owning PMR adapter with resource identity equality |

[detail::PoolChunk](include/mycppallocator/detail/pool_chunk.hpp) owns one
upstream allocation through RAII. [SmallVector](include/mycppallocator/small_vector.hpp)
stores the first four chunk descriptors inline in each FixedBlockPool.
[detail::PoolPage](include/mycppallocator/detail/pool_page.hpp) manages blocks
within one page. [detail::PagePool](include/mycppallocator/detail/page_pool.hpp)
owns available and full pages of one size class.

## SizeClassAllocator architecture

| Version | Pooled classes | Mapping | Storage and reuse |
| --- | ---: | --- | --- |
| V1 | 64 | Arithmetic index, 8 B steps | FixedBlockPool, class-wide free list |
| V2 | 20 | 64-entry constexpr lookup table | FixedBlockPool, grouped classes |
| V3 | 20 | Same grouped lookup table | PagePool, page-local free lists |

1. [Mapping](include/mycppallocator/detail/size_class.hpp) checks the 512 B
   size and 64 B alignment limits before rounding. Zero bytes become one.
   Rounding to a multiple of `max(8, alignment)` selects one of 64 table slots.
   V2 and V3 map through `index_table[(rounded >> 3) - 1]`. Class sizes progress
   in steps of 8, 16, 32 and 64 B through 64, 128, 256 and 512 B respectively.
2. Each V3 PagePool lazily obtains page-aligned storage. Classes through
   256 B use 4 KiB pages and larger classes use 8 KiB. Each page holds an
   inline header (64 B on the measured host), its own intrusive LIFO free
   list and a bump pointer. Block stride equals the class size.
3. Allocation uses the head of the available-page list. When a page fills it
   moves to the full list. Deallocation derives the page base by clearing
   the low bits of the block address using the page-size mask. A previously
   full page reopens at the tail of the available list. Empty pages are
   retained until bulk release or destruction.
4. Larger or more strictly aligned requests go directly upstream. A vector
   owns these chunks. Returning one scans the records and fills the gap
   with the last record. Lookup is linear in the number of live unpooled blocks.

## Usage

Add `include/` to the compiler search path or link the `mycppallocator`
CMake interface target. This example uses all five public components.

```cpp
#include <mycppallocator/arena_allocator.hpp>
#include <mycppallocator/fixed_block_pool.hpp>
#include <mycppallocator/object_pool.hpp>
#include <mycppallocator/size_class_allocator.hpp>
#include <mycppallocator/size_class_resource.hpp>
#include <memory_resource>
#include <vector>

int main()
{
    mycppallocator::FixedBlockPool blocks(64, 16, 128);
    void* block = blocks.allocate();
    blocks.deallocate(block);

    mycppallocator::ObjectPool<int> objects(64);
    int* value = objects.create(42);
    objects.destroy(value);

    mycppallocator::ArenaAllocator arena(4096);
    (void)arena.allocate(96, 32);
    arena.reset();

    mycppallocator::SizeClassAllocator allocator;
    void* p = allocator.allocate(24, 8);
    allocator.deallocate(p, 24, 8);

    mycppallocator::SizeClassResource resource;
    {
        std::pmr::vector<int> values(&resource);
        values.push_back(42);
    }
    resource.release();
}
```

Use a nonzero power-of-two alignment. Return a block once to its owner with
the original byte count and alignment for sized deallocation. Borrowed
upstreams must outlive their allocators. Destroy objects and dependent
containers before bulk release. `release()` invalidates outstanding storage
and skips user destructors. Arena `reset()` keeps the first ordinary slab.

## Performance evaluation

### V2 vs V3 — Page-local allocation

Both baselines were independently rebuilt and measured on the same Intel
Core i9-14900HX E-core (CPU 20), GCC 16.2.1, Release and matched traces.
The speed matrix covers 402 version-specific cases with five independent
processes each. The latency study records 22 million formal operation
samples, another 22 million in targeted retests and two million timer controls.

**Allocation and deallocation.** All 92 matched B1 conditions have higher
median pair time on V3. Additional page-header accesses, state updates and
full-page transitions are plausible contributors to the overhead.

| MixedAlignment, 4,096 live slots or requests (Direct CPU ns/pair) | V2 | V3 |
| --- | ---: | ---: |
| Interleaved | 2.890 | 6.386 |
| Warm Batch | 5.636 | 9.860 |
| Cold Batch | 41.773 | 119.237 |
| Churn | 6.400 | 21.520 |

![Allocation performance](benchmarks/size_class_allocator/v3/figures/allocation.png)

Fixed64A8 Direct Stable/Flip increased V3 from 6.006 to 11.710 ns/pair and
97 to 135 instructions/pair. The Flip condition makes 8,192 page-state
transitions per 4,096 pairs without growth. The contrast includes state and
branch effects. [Transition data and analysis](benchmarks/size_class_allocator/v3/README.md)

![Page transitions](benchmarks/size_class_allocator/v3/figures/transition.png)

**Traversal after fragmentation.** In the creation-order Node64 chain,
5 MiB traversal improves from 17.232 to 14.463 ns/node, and 40 MiB from
95.516 to 65.562. The 40 MiB targeted retest gives 93.943 to 68.976 ns/node.
At 5 MiB the mean number of OS pages per 64 visits drops from 63.457 to
2.999, and completed DTLB page walks per node from 0.221 to 0.032.
Random links and churn often lose this benefit. Completed walks represent
only misses requiring a page walk.

![Node traversal](benchmarks/size_class_allocator/v3/figures/traversal.png)

| PMR traversal, 65,536 elements (ns/element) | V2 | V3 |
| --- | ---: | ---: |
| Fragmented list | 7.314 | 3.412 |
| Fragmented unordered_map | 7.300 | 3.389 |
| Fragmented map | 17.087 | 19.816 |
| Fresh vector | 1.474 | 1.474 |

![Container traversal](benchmarks/size_class_allocator/v3/figures/containers.png)

These times isolate traversal. The vector's 524,288 B buffer exceeds the
pooling limit and serves as a contiguous-storage control. A separate
Node128 regression is consistent with a cache-set conflict hypothesis,
which awaits a controlled layout experiment.
[Full locality and cache analysis](benchmarks/size_class_allocator/v3/README.md)

**Memory and reclamation potential.** The allocator instance decreased from
16,928 B (V1) to 5,312 B (V2) and 992 B (V3). For 16,384 MixedAlignment
objects, V2/V3 upstream utilization is 91.12%/88.30%, reflecting V3's
inline page headers and tail waste. After shrinking to 512 live objects,
the empty-page capacity depends on which objects survive.

| MixedAlignment, V3 | Empty pages / total | Theoretical reclaimable bytes | Share of pooled upstream |
| --- | ---: | ---: | ---: |
| LongLived (one in every 32) | 370 / 728 | 2,437,120 | 51.6% |
| HighWater (first 512) | 692 / 728 | 4,513,792 | 95.5% |

![Page occupancy after drawdown](benchmarks/size_class_allocator/v3/figures/occupancy.png)

V3 retains empty pages until bulk release. Upstream bytes and static
metadata are tracked separately, and neither gives process RSS.
The V3 report retains the Grouped, Checked and Tail configurations and
records unresolved MixedBypass timing anomalies.
[Complete B1–B5 study](benchmarks/size_class_allocator/v3/README.md)

### V1 vs V2 — Historical grouped-size study

The V1/V2 study also used CPU 20 and GCC 16.2.1, with five independent
Release processes per speed case. The [original V1 study](benchmarks/size_class_allocator/v1/README.md)
used CPU 2. Historical measurements remain available in their separate reports.

[Allocator size, batch utilization, mapping throughput and warm PMR pairs](benchmarks/size_class_allocator/v2/figures/overview.png)

### Where grouping saves memory

MixedAlignment draws sizes from 1–512 B and power-of-two alignments from
1–64 B. Utilization divides requested live bytes by outstanding upstream
bytes. The static instance, some dynamic metadata and heap overhead are
outside that measure.

| Live requests | V1 upstream | V2 upstream | V1 utilization | V2 utilization |
| ---: | ---: | ---: | ---: | ---: |
| 256 | 320,016 B | 136,728 B | 20.07% | 46.96% |
| 4,096 | 1,247,968 B | 1,190,856 B | 83.84% | 87.86% |
| 16,384 | 4,506,392 B | 4,580,672 B | 92.62% | 91.12% |

At 256 requests V2 saves 186,960 B of unused chunk capacity at a cost of
3,672 B of extra rounding. At 16,384 requests rounding costs an extra
214,720 B, exceeding the 140,440 B capacity saving.
[Full breakdown](benchmarks/size_class_allocator/v2/data/memory_breakdown.csv)

### Throughput and tail latency

The lookup table led the three grouped mappings on Random8 at 1.297 CPU
ns/mapping. Warm MixedAlignment pairs stayed close. Direct went from 3.919
to 3.923 CPU ns/pair and PMR from 5.150 to 5.137. In this immediate-return
loop the standard unsynchronized pool took 32.456 and the new/delete
resource 12.889 CPU ns/pair.

Under MixedBypass churn at 4,096 live objects, Direct P99 rose from 221 to
255 wall ns/replacement while PMR P99 fell from 209 to 196. Returning
unpooled blocks still requires a linear scan. See the [conditional latency
analysis](benchmarks/size_class_allocator/v2/README.md#mixedbypass-by-operation-and-search-position)
for the effect of record position, timing limits and retests.

## Correctness

V0 contributed 82 cases (38 FixedBlockPool, 9 ObjectPool, 22 ArenaAllocator
and 13 PoolChunk). V1 added 24 covering mapping, ownership, failure paths,
release, PMR containers and deterministic mixed allocation.

V2 uses a linear reference over 20 expected sizes to check all 3,591 pooled
size/alignment combinations. The suite also checks all 64 lookup slots,
actual stride, growth and reuse. V3 adds six cases for page layout,
address-derived ownership, state transitions, available-list ordering,
upstream failure handling and page-local reuse.

| Recorded regression | Debug | Release | ASan + UBSan |
| --- | ---: | ---: | ---: |
| V1 | 106/106 | 106/106 | 106/106 |
| V2 | 107/107 | 107/107 | 107/107 |
| V3 | 113/113 | 113/113 | 113/113 |

## Build and Reproduction

Run from the repository root with a C++20 compiler, CMake 3.20+, Ninja
and Catch2 3 for tests.

**Debug**

```bash
cmake -S . -B build/debug -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -DBUILD_TESTING=ON -DMYCPPALLOCATOR_ENABLE_SANITIZERS=OFF
cmake --build build/debug --target allocator_tests --parallel 2
ctest --test-dir build/debug --output-on-failure --no-tests=error
```

**Release**

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=ON -DMYCPPALLOCATOR_ENABLE_SANITIZERS=OFF
cmake --build build/release --target allocator_tests --parallel 2
ctest --test-dir build/release --output-on-failure --no-tests=error
```

**ASan + UBSan**

```bash
cmake -S . -B build/sanitized -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -DBUILD_TESTING=ON -DMYCPPALLOCATOR_ENABLE_SANITIZERS=ON
cmake --build build/sanitized --target allocator_tests --parallel 2
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
    ctest --test-dir build/sanitized --output-on-failure --no-tests=error
```

**Benchmarks**

The [V3 runner](benchmarks/size_class_allocator/v3/scripts/run.py) extracts V2
from `v2.0.0` and builds it alongside a snapshot of the V3 checkout. It also
builds four separate experimental variants. Run on the recorded host with
Linux, GCC, CMake/Ninja, Catch2 3, Google Benchmark 1.9+, Python 3.12+,
NumPy/Matplotlib, taskset and perf, with CPU 20 available.

```bash
python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v3/scripts/run.py --finish
```

The full workflow includes validation, independent measurements, retests,
analysis, plotting and ZIP packaging under `build/benchmarks/v3/`.
See the [benchmark index](benchmarks/README.md) for the V1 and V2 historical
builds and the [V3 report](benchmarks/size_class_allocator/v3/README.md)
for environment details and archive replay.

## References and Provenance

V0 migrated allocator code and tests from
[MyCppContainer at e5fde02](https://github.com/WBluuue/MyCppContainer/commit/e5fde0289a8989a2df1af102e0555c36ed132473).
Its [correctness baseline](https://github.com/WBluuue/MyCppContainer/tree/allocator-baseline)
and [historical allocator study](https://github.com/WBluuue/MyCppContainer/blob/e5fde0289a8989a2df1af102e0555c36ed132473/docs/benchmarks/allocator/README.md)
remain there. V0 had no formal performance study.

V1 design references include the SGI STL allocator, Loki and libstdc++ PMR
pools. The experiments use the local libstdc++ implementation as a control.
V2 takes inspiration from jemalloc's grouped size ranges and uses this
project's own mapping and capacity rules. V3 explores page-local allocation
and address-derived ownership in the research direction of mimalloc,
rpmalloc and TCMalloc. V4 will investigate empty-page retention and
reclamation.
