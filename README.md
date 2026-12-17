# MyCppAllocator

A C++20 memory allocator project focused on understanding allocator
architecture, memory management, and performance engineering.

The project explores the trade-offs between allocation latency,
memory utilization, fragmentation, locality, and implementation complexity.

## Current Status

V0 — Project Migration

The initial version establishes an independent header-only allocator
library and a correctness regression suite inherited from MyCppContainer.

The current implementations are single-threaded.

## Components

| Component | Description |
|---|---|
| FixedBlockPool | Fixed-size allocation with a bump pointer and an intrusive free list |
| ObjectPool | Typed object construction and destruction over FixedBlockPool |
| ArenaAllocator | Variable-size allocation with slab management and bulk reclamation |
| PoolChunk | Internal RAII storage ownership |
| SmallVector | Inline-storage container for allocator metadata |

## Build and Test

### Requirements

- C++20
- CMake 3.20+
- Ninja
- Catch2 3

### Debug

```bash
cmake -S . -B build/debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug --parallel 2
ctest --test-dir build/debug --output-on-failure --no-tests=error
```

### Release

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel 2
ctest --test-dir build/release --output-on-failure --no-tests=error
```

### Sanitizers

```bash
cmake -S . -B build/sanitized -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug \
    -DMYCPPALLOCATOR_ENABLE_SANITIZERS=ON

cmake --build build/sanitized --parallel 2

ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
    ctest --test-dir build/sanitized --output-on-failure --no-tests=error
```

## Correctness Baseline

| Component | Test Cases |
|---|---:|
| FixedBlockPool | 38 |
| ObjectPool | 9 |
| ArenaAllocator | 22 |
| PoolChunk | 13 |
| Total | 82 |

| Configuration | Result |
|---|---:|
| Debug | 82/82 |
| Release | 82/82 |
| ASan + UBSan | 82/82 |

## Source Provenance

The initial allocator implementations and regression tests were migrated
from [MyCppContainer](https://github.com/WBluuue/MyCppContainer).

- Source commit: [`e5fde02`](https://github.com/WBluuue/MyCppContainer/commit/e5fde0289a8989a2df1af102e0555c36ed132473)
- Correctness baseline: [`allocator-baseline`](https://github.com/WBluuue/MyCppContainer/tree/allocator-baseline)
- Historical performance study: [Allocator Benchmark](https://github.com/WBluuue/MyCppContainer/blob/e5fde0289a8989a2df1af102e0555c36ed132473/docs/benchmarks/allocator/README.md)

V0 preserves the original allocator algorithms and memory layouts.
Historical benchmark implementations, measurements, and reports remain
in MyCppContainer.

No formal performance experiments were conducted during V0.

## Roadmap

| Version | Focus |
|---|---|
| V0 | Project Migration |
| V1 | Basic SizeClassAllocator |
| V2 | Grouped Size Classes |
| V3 | Page-local Allocation |
| V4 | Memory Reclamation |
| V5 | Optional Optimizations |

A dedicated benchmark framework is planned for V1.
Subsequent versions will use shared workloads to evaluate allocator
design trade-offs.

Multithreaded allocation will be explored separately.