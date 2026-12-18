# MyCppAllocator

## Overview

MyCppAllocator is a C++20 header-only memory allocator library for studying how
size classes, alignment and reuse affect fragmentation, locality, allocation
latency and memory utilization. The current allocators are single-threaded.

V2 groups small allocations into **20 size classes**. On the measured x86-64
build this reduces each allocator from 16,928 B to 5,312 B. Fewer pools leave
less unused capacity in sparse workloads. Larger blocks can cost more when
most pools are full.

| Milestone | Evidence |
| --- | --- |
| Correctness | 107 Catch2 cases across Debug, Release and ASan + UBSan |
| V1 baseline | 427 formal speed cases, 193 memory traces |
| V1 vs V2 | 240 formal speed cases, 400 memory traces, 12 million formal operation samples |

## Benchmark Reports

| Study | English | 简体中文 |
| --- | --- | --- |
| Benchmark overview | [Methods and reproduction](benchmarks/README.md) | [实验方法与复现](benchmarks/README.zh-CN.md) |
| SizeClassAllocator V1 | [Full report · B1–B8](benchmarks/size_class_allocator/v1/README.md) | [完整报告 · B1–B8](benchmarks/size_class_allocator/v1/README.zh-CN.md) |
| V1 vs V2 · Grouped size classes | [Full report · B1–B5](benchmarks/size_class_allocator/v2/README.md) | [完整报告 · B1–B5](benchmarks/size_class_allocator/v2/README.zh-CN.md) |

## Project Status

| Stage | Focus | Status |
| --- | --- | --- |
| V0 | Allocator migration and regression tests | Complete |
| V1 | Basic size class allocator, PMR integration and performance baseline | Complete |
| V2 | Grouped size classes and constexpr lookup table | Complete |
| V3 | Page-local allocation and page lookup | Next |
| V4 | Memory reclamation and page retention | Planned |
| V5 | Optimizations guided by measurements | Optional |
| Multithreaded allocation | Concurrency and cross-thread ownership | Later research |

## Components

| Public API | Responsibility |
| --- | --- |
| [FixedBlockPool](include/mycppallocator/fixed_block_pool.hpp) | Aligned blocks with fixed or growable capacity |
| [`ObjectPool<T>`](include/mycppallocator/object_pool.hpp) | Typed construction and explicit destruction on a fixed-block pool |
| [ArenaAllocator](include/mycppallocator/arena_allocator.hpp) | Variable-size slab allocation, reset and bulk release |
| [SizeClassAllocator](include/mycppallocator/size_class_allocator.hpp) | Grouped small-block pools, upstream bypass and sized deallocation |
| [SizeClassResource](include/mycppallocator/size_class_resource.hpp) | Owning PMR adapter with resource identity equality |

Two supporting types manage metadata. [detail::PoolChunk](include/mycppallocator/detail/pool_chunk.hpp)
owns one upstream allocation through RAII. [SmallVector](include/mycppallocator/small_vector.hpp)
stores the first four chunk descriptors inline in each pool.

## SizeClassAllocator architecture

| Version | Pooled block sizes | Selection after alignment |
| --- | --- | --- |
| V1 | 64 classes in 8 B steps | Arithmetic index |
| V2 | 20 classes in steps of 8, 16, 32 and 64 B through 64, 128, 256 and 512 B respectively | 64-entry compile-time table of byte-sized indices |

1. [Mapping](include/mycppallocator/detail/size_class.hpp) checks the 512 B
   size and 64 B alignment limits before rounding. Zero bytes become one.
   Rounding to a multiple of `max(8, alignment)` selects one of 64 table slots.
   V2 looks up `index_table[(rounded >> 3) - 1]`. For example, 65 B maps
   to 80 B at alignment 8 and to 128 B at alignment 64.
2. Each pool's alignment is the largest power of two dividing the class size,
   capped at 64 B. Its block stride equals the class size on this platform.
3. All pool objects are constructed up front. Each serves its intrusive LIFO
   free list first, then advances a bump pointer. On demand it acquires
   `max(16, floor(4096 / block_size))` blocks per chunk.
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

Both versions ran on the same Intel Core i9-14900HX E-core (CPU 20) with
GCC 16.2.1, libstdc++ and identical precomputed traces. Throughput timings use
medians over five independent Release processes. Tail percentiles combine
individual samples across those processes. The [original V1 study](benchmarks/size_class_allocator/v1/README.md)
used CPU 2 and is kept separate.

![Allocator size, batch utilization, full mapping throughput and warm PMR pairs](benchmarks/size_class_allocator/v2/figures/overview.png)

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
actual stride, growth and reuse.

| Recorded regression | Debug | Release | ASan + UBSan |
| --- | ---: | ---: | ---: |
| V1 | 106/106 | 106/106 | 106/106 |
| V2 | 107/107 | 107/107 | 107/107 |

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

The [V2 runner](benchmarks/size_class_allocator/v2/scripts/run.py) builds
both versions independently. Use a full checkout with the `v1.0.0` tag,
Linux, Python 3.12+, taskset, Google Benchmark 1.9+ and an allowed CPU.
See the [benchmark index](benchmarks/README.md) for analysis, dependencies
and the separate historical V1 build.

```bash
taskset -pc $$
python3 benchmarks/size_class_allocator/v2/scripts/run.py --cpu 20 --smoke
python3 benchmarks/size_class_allocator/v2/scripts/run.py --cpu 20 \
    --repetitions 5 --min-time 0.1 --samples 100000 --perf-passes 16384
```

## References and Provenance

V0 migrated allocator code and tests from
[MyCppContainer at e5fde02](https://github.com/WBluuue/MyCppContainer/commit/e5fde0289a8989a2df1af102e0555c36ed132473).
Its [correctness baseline](https://github.com/WBluuue/MyCppContainer/tree/allocator-baseline)
and [historical allocator study](https://github.com/WBluuue/MyCppContainer/blob/e5fde0289a8989a2df1af102e0555c36ed132473/docs/benchmarks/allocator/README.md)
remain there. V0 had no formal performance study.

V1 design references include the SGI STL allocator, Loki and libstdc++ PMR
pools. The experiments use the local libstdc++ implementation as a control.
V2 takes inspiration from jemalloc's grouped size ranges and uses this
project's own mapping and capacity rules. Future work will study page-local
allocation in mimalloc, rpmalloc and TCMalloc.
