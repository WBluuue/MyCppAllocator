# MyCppAllocator

## Overview

MyCppAllocator is a C++20 header-only memory allocator library for studying how
size classes, alignment and reuse affect fragmentation, locality, allocation
latency and memory utilization. The current allocators are single-threaded.

V1 maps small requests to 64 fixed-block pools. Its central trade-off shows up
in the Random trace. With 256 live requests, only **20.07%** of upstream
storage held requested bytes. With 4,096 live requests, that share rose to
**83.84%**, even though internal fragmentation stayed below 4% in both cases.

## Benchmark Reports

| Study | English | 简体中文 |
| --- | --- | --- |
| Benchmark overview | [Methods and reproduction](benchmarks/README.md) | [实验方法与复现](benchmarks/README.zh-CN.md) |
| SizeClassAllocator V1 | [Full report · B1–B8](benchmarks/size_class_allocator/v1/README.md) | [完整报告 · B1–B8](benchmarks/size_class_allocator/v1/README.zh-CN.md) |

## Project Status

| Stage | Focus | Status |
| --- | --- | --- |
| V0 | Allocator migration and regression tests | Complete |
| V1 | Basic size class allocator, PMR integration and performance baseline | Complete |
| V2 | Grouped size classes | Next |
| V3 | Page-local allocation and page lookup | Planned |
| V4 | Memory reclamation and page retention | Planned |
| V5 | Optimizations guided by measurements | Optional |
| Multithreaded allocation | Concurrency and cross-thread ownership | Later research |

## Components

| Public API | Responsibility |
| --- | --- |
| [FixedBlockPool](include/mycppallocator/fixed_block_pool.hpp) | Aligned blocks with fixed or growable capacity |
| [`ObjectPool<T>`](include/mycppallocator/object_pool.hpp) | Typed construction and explicit destruction on a fixed-block pool |
| [ArenaAllocator](include/mycppallocator/arena_allocator.hpp) | Variable-size slab allocation, reset and bulk release |
| [SizeClassAllocator](include/mycppallocator/size_class_allocator.hpp) | Small-block pooling, upstream bypass and sized deallocation |
| [SizeClassResource](include/mycppallocator/size_class_resource.hpp) | Owning PMR adapter with resource identity equality |

Two supporting types manage metadata. [detail::PoolChunk](include/mycppallocator/detail/pool_chunk.hpp)
owns one upstream allocation through RAII. [SmallVector](include/mycppallocator/small_vector.hpp)
stores the first four chunk descriptors inline in each pool.

## V1 Architecture

1. [Arithmetic mapping](include/mycppallocator/detail/size_class.hpp) checks the
   512 B size and 64 B alignment limits before rounding. It rounds at least
   one byte up to a multiple of `max(8, alignment)`. The index is
   `(block_size >> 3) - 1`.
2. Each of the 64 classes, from 8 to 512 B in 8 B steps, has a growable
   pool. Alignment is the largest power of two dividing the class size,
   capped at 64 B. The measured x86-64 build uses the class size as its stride.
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

## Performance Evaluation

The V1 study ran on an Intel Core i9-14900HX, pinned to logical CPU 2,
with GCC 16.2.1 and libstdc++ on Arch Linux. B1–B6 contain **427 formal cases**
and **2,135 repetitions**. The **75 additional retest repetitions** are
reported separately. B7 covers **193 memory traces**. B8 records **2,580,000
operation samples** and **100,000 empty timer samples**.

### Small allocations and lookup

Median CPU ns per allocate/return pair over five repetitions. Direct uses
SizeClassAllocator, PMR uses its adapter, StdPool uses the unsynchronized
standard pool and NewDelete uses the standard new/delete resource.

| Warm immediate return | Direct | PMR | StdPool | NewDelete |
| --- | ---: | ---: | ---: | ---: |
| 64 B, alignment 8 B | 2.16 | 2.58 | 12.91 | 7.25 |
| Random, 1–512 B | 2.20 | 2.55 | 22.36 | 8.88 |

![Pair costs by request pattern and capacity state](benchmarks/size_class_allocator/v1/figures/B1_pairs.png)

The ordering changes outside the pools. For 4,096 B at 16 B alignment,
Direct took 23.65 CPU ns/pair and StdPool took 12.57. Returning the last
unpooled record took 29.31 wall ns with 64 live records and 241.29 wall ns
with 1,024. These individual event timings include the clock.

![Unpooled deallocation by record position](benchmarks/size_class_allocator/v1/figures/B2_lookup.png)

### PMR containers

For 1,024 integers, reserving a PMR vector cut the complete workload from
578 to 428 CPU ns. Reusing capacity took 414 CPU ns with no new allocation
requests. Building and destroying a 1,024-node list took 4.63 µs with PMR,
16.31 µs with StdPool and 19.30 µs with NewDelete.

![End-to-end container times with identical PMR types](benchmarks/size_class_allocator/v1/figures/B6_containers.png)

### Capacity and tail latency

| Direct Random batch | Classes touched | Requested B | Upstream B at full batch | Internal fragmentation | Utilization |
| --- | ---: | ---: | ---: | ---: | ---: |
| 256 live | 62 | 64,214 | 320,016 | 3.64% | 20.07% |
| 4,096 live | 64 | 1,046,298 | 1,247,968 | 3.68% | 83.84% |

The 256-object batch already needed a chunk in 62 pools. Unused slots
explain the gap between block rounding and overall utilization. Upstream
accounting excludes some metadata and cannot measure RSS.

With 4,096 live objects in Mixed Churn, Direct had a lower P50 than
StdPool (20 vs 56 wall ns per replacement) and a higher P99 (131 vs 85).
The empty timer P50 was 10 ns. The left panel also shows why a low
within-process variation alone cannot establish a first-use advantage.

![Activation retest and Mixed Churn percentiles](benchmarks/size_class_allocator/v1/figures/sensitivity.png)

## Correctness

V0 contributed 82 cases (38 FixedBlockPool, 9 ObjectPool, 22 ArenaAllocator
and 13 PoolChunk). V1 added 24 covering mapping, ownership, failure paths,
release, PMR containers and deterministic mixed allocation.

| Recorded V1 regression | Debug | Release | ASan + UBSan |
| --- | ---: | ---: | ---: |
| Catch2 cases passed | 106/106 | 106/106 | 106/106 |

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

The independent Release build uses Google Benchmark 1.9+. The Linux runner
also needs Python 3.10+, Bash, taskset and an available logical CPU.
See the [benchmark overview](benchmarks/README.md) for dependencies, selective
reruns, plotting and packaging. Run each command serially.

```bash
mkdir -p build/benchmarks/v1/tmp
export TMPDIR="$PWD/build/benchmarks/v1/tmp"
cmake -S benchmarks -B build/benchmarks/v1 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build/benchmarks/v1 --parallel 2
bash benchmarks/scripts/run_v1.sh --smoke --cpu 2
bash benchmarks/scripts/run_v1.sh --full --cpu 2 --repetitions 5 --min-time 0.1
```

## References and Provenance

V0 migrated allocator code and tests from
[MyCppContainer at e5fde02](https://github.com/WBluuue/MyCppContainer/commit/e5fde0289a8989a2df1af102e0555c36ed132473).
Its [correctness baseline](https://github.com/WBluuue/MyCppContainer/tree/allocator-baseline)
and [historical allocator study](https://github.com/WBluuue/MyCppContainer/blob/e5fde0289a8989a2df1af102e0555c36ed132473/docs/benchmarks/allocator/README.md)
remain there. V0 had no formal performance study.

V1 design references include the SGI STL allocator, Loki and libstdc++ PMR
pools. The experiments use the local libstdc++ implementation as a control.
Future research will examine grouped classes in jemalloc and TCMalloc, and
page-local techniques in mimalloc, rpmalloc and TCMalloc.
