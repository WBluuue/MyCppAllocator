# MyCppAllocator

## Overview

MyCppAllocator is a C++20 header-only memory allocator library for studying how
size classes, alignment and reuse affect fragmentation, locality, allocation
latency and memory utilization. **SizeClassAllocator (SCA) V0–V4 and
MultiThreadAllocator (MTA) V0 are complete.**

SCA V4 uses 20 grouped size classes, page-local free lists and a one-empty-page
retention policy per class (E1 KeepOld). At full drain, the active
size-class pools retain at most 96 KiB of upstream page storage. The
reclamation benefit depends on how surviving objects occupy pages, and
repeated growth can impose substantial allocation and tail-latency costs.

| Milestone | Evidence |
| --- | --- |
| Correctness | 139 Catch2 cases across Debug, Release and ASan + UBSan, with all 22 MTA cases also run under TSan |
| SCA V1 baseline | 427 formal speed cases, 193 memory traces |
| SCA V1 vs V2 | 240 formal speed cases, 400 memory traces, 12 million formal operation samples |
| SCA V2 vs V3 | 402 formal speed cases, 480 memory traces, 22 million formal operation samples |
| SCA V3 vs V4 | 308 formal speed cases (1,540 processes), 463 tracking processes, 26,214,400 formal operation/event samples |

## Benchmark Reports

| Study | English | 简体中文 |
| --- | --- | --- |
| Benchmark overview | [Methods and reproduction](benchmarks/README.md) | [实验方法与复现](benchmarks/README.zh-CN.md) |
| SizeClassAllocator V1 | [Full report · B1–B8](benchmarks/size_class_allocator/v1/README.md) | [完整报告 · B1–B8](benchmarks/size_class_allocator/v1/README.zh-CN.md) |
| V1 vs V2 · Grouped size classes | [Full report · B1–B5](benchmarks/size_class_allocator/v2/README.md) | [完整报告 · B1–B5](benchmarks/size_class_allocator/v2/README.zh-CN.md) |
| V2 vs V3 · Page-local allocation | [Full report · B1–B5](benchmarks/size_class_allocator/v3/README.md) | [完整报告 · B1–B5](benchmarks/size_class_allocator/v3/README.zh-CN.md) |
| V3 vs V4 · Page reclamation and retention | [Full report · B1–B4](benchmarks/size_class_allocator/v4/README.md) | [完整报告 · B1–B4](benchmarks/size_class_allocator/v4/README.zh-CN.md) |

## Project Status

| Stage | Focus | Status |
| --- | --- | --- |
| SCA V0 | Allocator migration and regression tests | Complete |
| SCA V1 | Basic size class allocator, PMR integration and performance baseline | Complete |
| SCA V2 | Grouped size classes and constexpr lookup table | Complete |
| SCA V3 | Page-local allocation and page lookup | Complete |
| SCA V4 | Empty page reclamation and retention (E1 KeepOld) | Complete |
| SCA V5 | Optional optimizations guided by measurements | Deferred |
| MTA V0 | Per-instance global mutex and owning PMR adapter | Complete |
| MTA V1–V4 | Further research on multithreaded allocation | Planned |

## Components

| Public API | Responsibility |
| --- | --- |
| [FixedBlockPool](include/mycppallocator/fixed_block_pool.hpp) | Aligned blocks with fixed or growable capacity |
| [`ObjectPool<T>`](include/mycppallocator/object_pool.hpp) | Typed construction and explicit destruction on a fixed-block pool |
| [ArenaAllocator](include/mycppallocator/arena_allocator.hpp) | Variable-size slab allocation, reset and bulk release |
| [SizeClassAllocator](include/mycppallocator/size_class_allocator.hpp) | Page-local grouped small-block pools, bounded empty-page retention, upstream bypass and sized deallocation |
| [SizeClassResource](include/mycppallocator/size_class_resource.hpp) | Owning PMR adapter with resource identity equality |
| [MultiThreadAllocator](include/mycppallocator/multi_thread_allocator.hpp) | Thread-safe sized allocation and deallocation through SCA V4 |
| [MultiThreadResource](include/mycppallocator/multi_thread_resource.hpp) | Owning PMR adapter for MultiThreadAllocator |

[detail::PoolChunk](include/mycppallocator/detail/pool_chunk.hpp) owns one
upstream allocation through RAII. [SmallVector](include/mycppallocator/small_vector.hpp)
stores the first four chunk descriptors inline in each FixedBlockPool.
[detail::PoolPage](include/mycppallocator/detail/pool_page.hpp) manages blocks
within one page. [detail::PagePool](include/mycppallocator/detail/page_pool.hpp)
owns partial and full pages of one size class and at most one retained empty page.

## SizeClassAllocator architecture

| Version | Pooled classes | Mapping | Storage and reuse |
| --- | ---: | --- | --- |
| V1 | 64 | Arithmetic index, 8 B steps | FixedBlockPool, class-wide free list |
| V2 | 20 | 64-entry constexpr lookup table | FixedBlockPool, grouped classes |
| V3 | 20 | Same grouped lookup table | PagePool, page-local free lists |
| V4 | 20 | Same grouped lookup table | Partial/Full lists, one retained empty page per class |

1. [Mapping](include/mycppallocator/detail/size_class.hpp) checks the 512 B
   size and 64 B alignment limits before rounding. Zero bytes become one.
   Rounding to a multiple of `max(8, alignment)` selects one of 64 table slots.
   V2–V4 map through `index_table[(rounded >> 3) - 1]`. Class sizes progress
   in steps of 8, 16, 32 and 64 B through 64, 128, 256 and 512 B respectively.
2. Each V4 PagePool lazily obtains page-aligned storage. Classes through
   256 B use 4 KiB pages and larger classes use 8 KiB. Each page holds an
   inline header (64 B on the measured host), its own intrusive LIFO free
   list and a bump pointer. Block stride equals the class size.
3. Allocation selects the head of the partial-page list, then the retained
   empty page, then creates a page upstream. When a page fills it moves to
   the full list. Sized deallocation derives the page base using a page-size
   address mask. A previously full page reopens at the tail of the partial
   list. When a page becomes empty, it leaves that list.
4. The first empty page is stored in a single pointer. If another page
   becomes empty, the new empty page is returned upstream and the older
   one is retained (KeepOld). After all classes are fully drained, the
   upper bound for owned page storage is 16 × 4,096 + 4 × 8,192 = 98,304 B.
   Bulk release also returns the retained pages.
5. Larger or more strictly aligned requests go directly upstream. A vector
   owns these chunks. Returning one scans the records and fills the gap
   with the last record. Lookup is linear in the number of live unpooled blocks.

## MultiThreadAllocator architecture

```mermaid
flowchart LR
    Direct["Direct API"] --> MTA["MultiThreadAllocator"]
    PMR["PMR containers"] --> Adapter["MultiThreadResource"]
    Adapter -->|owns| MTA
    MTA -->|owns and guards| SCA["SizeClassAllocator V4"]
    SCA -->|borrows| Upstream["Upstream memory_resource"]
```

Each `MultiThreadAllocator` instance holds its mutex throughout the
underlying `allocate`, `deallocate` and `release` calls, including upstream
requests. SCA V4 supplies the size classes, page pools, reclamation and
unpooled allocation. `MultiThreadResource` forwards the same requests
through `std::pmr::memory_resource`.

## Usage

Link the `mycppallocator` CMake interface target or add `include/` to the
compiler search path. For standalone MTA examples with GCC, use
`-std=c++20 -pthread -Iinclude`.

### Single-threaded allocators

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
The components in this example are single-threaded. SCA uses sized returns
and page-size alignment on the studied x86-64 platform. Live objects can
keep idle capacity locked inside nonempty pages. The empty-page upper bound
measures upstream storage. Process RSS depends on the upstream allocator and OS.

### MultiThreadAllocator direct API

The worker allocates the block, and the caller receives it through the future
and returns it to the same instance.

```cpp
#include <mycppallocator/multi_thread_allocator.hpp>
#include <future>

int main()
{
    mycppallocator::MultiThreadAllocator allocator;
    auto pending = std::async(std::launch::async, [&allocator] {
        return allocator.allocate(64, 16);
    });
    allocator.deallocate(pending.get(), 64, 16);
}
```

### MultiThreadResource with PMR containers

The caller and worker share a resource. Each call owns its own vector.

```cpp
#include <mycppallocator/multi_thread_resource.hpp>
#include <future>
#include <memory_resource>
#include <vector>

int main()
{
    mycppallocator::MultiThreadResource resource;
    const auto fill = [&resource](int value) {
        std::pmr::vector<int> values(&resource);
        values.resize(32, value);
    };
    auto worker = std::async(std::launch::async, fill, 42);
    fill(7);
    worker.get();
    resource.release();
}
```

## Thread Safety and Lifetime

- Threads can share one MTA instance for allocation and deallocation.
  Return each block to its original instance with its original size and
  alignment, including after a cross-thread handoff.
- Synchronize access to shared objects and STL containers and use a
  synchronized handoff when transferring pointers or objects between threads.
- `MultiThreadResource` compares equal by instance identity. Each instance
  owns its own allocations, including instances that share an upstream.
- Before `release()` or destruction, finish all relevant operations and
  end the lifetimes of dependent objects and containers. Bulk release
  invalidates outstanding storage and leaves destruction of user objects to
  the caller.
- Keep the borrowed upstream alive through destruction. Externally
  synchronize all access to a non-thread-safe upstream shared by multiple
  instances. Keep upstream callbacks non-reentrant with respect to the
  instance issuing the call.

## Performance evaluation

The results below cover SCA. MTA V0 provides the synchronization baseline
for the multithreaded allocator. Formal MTA benchmarking starts in V1 with
V0 and V1 measured together under the same workloads.

### V3 vs V4 — Empty-page reclamation

The two baselines and six policy variants were measured independently on
CPU 20 (E-core) on the Intel Core i9-14900HX with GCC 16.2.1. Formal
and supplemental runs contain 1,540 and 1,230 speed processes respectively,
plus 26,214,400 formal and 20,316,160 retest operation/event latency samples.
Timer controls (655,360 samples) are counted separately.

**Lifecycle memory.** Starting with 16,384 MixedAlignment requests, both
versions hold 4,726,784 upstream bytes. V4 returns 675 pages when retaining
the first 512 objects, but only 356 when retaining every 32nd object.

| Drawdown condition | V3 upstream | V4 upstream |
| --- | ---: | ---: |
| HighWater (512 prefix survivors) | 4,726,784 B | 299,008 B |
| LongLived (512 spaced survivors) | 4,726,784 B | 2,363,392 B |
| RandomHalf | 4,726,784 B | 4,726,784 B |
| Drain | 4,726,784 B | 98,304 B |

![V3/V4 memory lifecycle](benchmarks/size_class_allocator/v4/figures/lifecycle.png)

The fully drained V4 retains 96 KiB, a 97.92% reduction from peak.
HighWater regrowth rises from 10.752 to 50.844 wall ns/allocation in the
isolated regrowth test. Reclamation depends on whole-page occupancy;
nonempty pages still lock idle bytes.

**Allocation performance.** In the MixedAlignment Direct trace at N=4,096,
Warm Batch rises from 10.278 to 127.942 CPU ns/pair (97.30 to 7.82 million
pairs/s), with 170 upstream allocations and returns per batch and about
517 minor faults on V4. The retest preserves this regression. Direct Churn,
with no page growth or reclamation in the observed epochs, takes 23.413
and 22.702 ns/pair. Cold measures different return boundaries because V4
reclaims pages during Drain and V3 returns remaining pages at destruction.

![Warm and churn latency tails](benchmarks/size_class_allocator/v4/figures/tails.png)

Warm allocation P99/P99.9 rises from 40/46 ns to 2,251/3,553 ns, and return
P99/P99.9 from 34/38 to 747/1,994 ns.

**Retention alternatives.** Larger retained-page budgets can reduce repeat
growth. In the separate B3 MixedAlignment Warm matrix at N=4,096:

| Policy | CPU ns/pair | Drain bytes | Minor faults/batch |
| --- | ---: | ---: | ---: |
| V3 unlimited | 10.240 | 1,228,800 | 0 |
| E0 immediate | 137.712 | 0 | 565 |
| E1 (V4) | 126.978 | 98,304 | 517 |
| L1 | 127.401 | 98,304 | 517 |
| L2 | 69.830 | 167,936 | 247 |
| L4 | 16.226 | 290,816 | 0 |
| L8 | 15.600 | 499,712 | 0 |

![Retention policy comparison](benchmarks/size_class_allocator/v4/figures/mixed_retention.png)

L4 is a useful compromise in this trace; L8 still has a substantial benefit
in the 320 B, 400-object batch. Heap-layout and page-reuse effects remain
unresolved. E1 KeepOld is the finalized production policy for the bounded
space requirement and small metadata. KeepNew can improve reuse under
specific cache interference, while KeepOld led the measured complete
capacity+1 cycles. [Full V4 study](benchmarks/size_class_allocator/v4/README.md)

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

SCA V0 contributed 82 cases (38 FixedBlockPool, 9 ObjectPool, 22 ArenaAllocator
and 13 PoolChunk). SCA V1 added 24 covering mapping, ownership, failure paths,
release, PMR containers and deterministic mixed allocation.

SCA V2 uses a linear reference over 20 expected sizes to check all 3,591 pooled
size/alignment combinations. The suite also checks all 64 lookup slots,
actual stride, growth and reuse. SCA V3 adds six cases for page layout,
address-derived ownership, state transitions, available-list ordering,
upstream failure handling and page-local reuse. SCA V4 adds four tests for
empty-page retention, list removal, all-class reclamation bounds and mixed
allocation/failure recovery.

MTA V0.1 adds 12 direct API cases and V0.2 adds 10 PMR cases to the 117
existing cases. Coverage includes cross-thread returns, failure recovery,
resource identity and handoff of the original pooled and unpooled PMR
vector buffers.

| Recorded regression | Debug | Release | ASan + UBSan | TSan |
| --- | ---: | ---: | ---: | ---: |
| SCA V1 | 106/106 | 106/106 | 106/106 | — |
| SCA V2 | 107/107 | 107/107 | 107/107 | — |
| SCA V3 | 113/113 | 113/113 | 113/113 | — |
| SCA V4 | 117/117 | 117/117 | 117/117 | — |
| MTA V0 final, including earlier allocator tests | 139/139 | 139/139 | 139/139 | 22/22 (MTA only) |

The final MTA run used GCC 16.2.1 on Linux x86-64 with leak detection enabled
in the ASan + UBSan build. Six concurrency cases also passed 420 additional
runs across the four configurations.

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

**TSan (MTA tests)**

```bash
cmake -S . -B build/tsan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -DBUILD_TESTING=ON -DMYCPPALLOCATOR_ENABLE_SANITIZERS=OFF \
    -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer" \
    -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
TSAN_OPTIONS=halt_on_error=1 \
    cmake --build build/tsan --target allocator_tests --parallel 2
TSAN_OPTIONS=halt_on_error=1 \
    ctest --test-dir build/tsan -R '^MultiThread(Allocator|Resource) ' \
        --output-on-failure --no-tests=error --timeout 60
```

**Benchmarks**

The [V4 runner](benchmarks/size_class_allocator/v4/scripts/run.py) extracts V3
from `v3.0.0` and compares it with a snapshot of the V4 checkout and six
experimental policy controls. Run on the recorded host with Linux, GCC,
CMake/Ninja, Catch2 3, Google Benchmark 1.9+, Python 3.12+,
NumPy/Matplotlib, taskset and perf, with CPU 20 available.

```bash
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --smoke
python3 -B benchmarks/size_class_allocator/v4/scripts/run.py --finish
```

Complete runs include validation, independent measurements, retests,
analysis, plotting and packaging under `build/benchmarks/v4/`.
Use the [benchmark index](benchmarks/README.md) for historical version
reproduction and the [V4 report](benchmarks/size_class_allocator/v4/README.md)
for data, environment records and archive replay.

## References and Provenance

SCA V0 migrated allocator code and tests from
[MyCppContainer at e5fde02](https://github.com/WBluuue/MyCppContainer/commit/e5fde0289a8989a2df1af102e0555c36ed132473).
Its [correctness baseline](https://github.com/WBluuue/MyCppContainer/tree/allocator-baseline)
and [historical allocator study](https://github.com/WBluuue/MyCppContainer/blob/e5fde0289a8989a2df1af102e0555c36ed132473/docs/benchmarks/allocator/README.md)
remain there. SCA V0 had no formal performance study.

SCA V1 design references include the SGI STL allocator, Loki and libstdc++ PMR
pools. The experiments use the local libstdc++ implementation as a control.
V2 takes inspiration from jemalloc's grouped size ranges and uses this
project's own mapping and capacity rules. V3 explores page-local allocation
and address-derived ownership in the research direction of mimalloc,
rpmalloc and TCMalloc. V4 completes the investigation of empty-page
retention and reclamation for the current single-threaded design.
