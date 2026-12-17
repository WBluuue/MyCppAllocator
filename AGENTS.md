# AGENTS.md

## 1. Project Overview

MyCppAllocator is an educational high-performance memory allocator project written in Modern C++.

It inherits the allocator implementations from the completed MyCppContainer project:

https://github.com/WBluuue/MyCppContainer

The primary goals are to understand, implement, and evaluate important memory allocator design techniques used in modern high-performance systems.

The project focuses on:

- Size Class design and mapping.
- Memory layout and alignment.
- Internal fragmentation and memory utilization.
- Page-local allocation.
- Free List management.
- Page ownership lookup.
- Memory reclamation.
- Cache and TLB locality.
- Fast Path and Slow Path.
- Allocation latency and throughput.
- Performance engineering.

The project is intended to support future development in low-latency trading systems, high-performance networking, HPC, and C++ infrastructure.

This project does not aim to reproduce a complete production-grade malloc implementation.

## 2. Project Roadmap

### V0 — Project Migration

Establish an independent MyCppAllocator repository.

Migrate the existing implementations of:

- FixedBlockPool.
- ObjectPool.
- ArenaAllocator.
- PoolChunk.
- SmallVector and necessary dependencies.

Preserve the original algorithms, interfaces, memory layouts, and behavior wherever possible.

Migrate relevant allocator correctness tests for regression testing.

Do not migrate unrelated container tests, historical benchmark implementations, benchmark scripts, datasets, figures, or performance reports.

Record the original repository and source commit for provenance.

No formal performance experiments are required in V0.

### V1 — Basic SizeClassAllocator

Implement a basic single-threaded SizeClassAllocator based on the existing FixedBlockPool.

Reference implementations:

- SGI STL allocator.
- Loki Allocator.
- libstdc++ PMR pool resource.

Potential design topics:

- Traditional Size Class organization.
- Size and alignment mapping.
- Multiple FixedBlockPool instances.
- Pool initialization and ownership.
- Sized deallocation.
- Large allocation bypass.
- Upstream memory resource.
- PMR integration.

Establish the initial correctness and performance baseline.

### V2 — Grouped Size Class

Improve Size Class organization and mapping.

Reference implementations:

- jemalloc.
- TCMalloc.

Potential design topics:

- Power-of-two size ranges with subdivided intervals.
- Arithmetic and lookup-table mapping.
- Internal fragmentation.
- Number of Size Classes.
- Chunk capacity and memory utilization.

Compare V2 against V1.

### V3 — Page-local Allocation

Introduce page-local memory management.

Reference implementations:

- mimalloc.
- rpmalloc.
- TCMalloc.

Potential design topics:

- Page metadata and layout.
- Page-local Free List.
- Active Page.
- Partial, Full, and Empty Page management.
- Page ownership lookup.
- Address-based metadata lookup.
- Allocation and deallocation paths.
- Cache and TLB locality.

Compare V3 against V2.

### V4 — Memory Reclamation

Investigate memory reclamation based on page-local allocation.

Potential design topics:

- Empty Page detection.
- Page retention policies.
- Memory reuse.
- Returning memory to the upstream allocator.
- Reserved memory and RSS.
- Allocation latency and tail latency.

Compare V4 against V3.

### V5 — Optional Optimization

Implement additional optimizations only when justified by previous experiments.

Potential candidates:

- Bitmap-based allocation.
- Index Free List.
- Bulk allocation and deallocation.
- Size Class and Page capacity optimization.
- Unsized deallocation.
- Cross-class Page reuse.
- Specialized low-latency allocation policies.

V5 is optional.

The single-threaded phase should conclude at V4 or V5.

Multi-threaded allocator development requires a separate design discussion and explicit authorization.

The roadmap describes intended research directions, not authorization to implement all listed features.

## 3. Development Environment

Primary development environment:

- Linux.
- C++20.
- GCC.
- CMake.
- Ninja.
- Catch2.
- CTest.
- Google Benchmark.

Relevant development and performance tools include:

- GDB.
- AddressSanitizer.
- UndefinedBehaviorSanitizer.
- ThreadSanitizer when concurrency is introduced.
- perf.
- hyperfine.
- taskset.
- numactl.
- strace.
- objdump.

Inspect the actual repository and installed toolchain before assuming specific versions, paths, build targets, or configurations.

Do not introduce additional dependencies without a clear technical reason.

## 4. Coding Guidelines

### 4.1 General Principles

- Prefer simple, explicit, and maintainable designs.
- Correctness comes before performance optimization.
- Use Modern C++ features where appropriate.
- Follow RAII and clearly defined ownership semantics.
- Avoid unnecessary abstractions, inheritance, and template complexity.
- Do not introduce speculative optimizations.
- Do not introduce undefined behavior for performance gains.
- Preserve existing public interfaces unless an interface change has been explicitly approved.
- Keep implementation changes focused on the current task.

### 4.2 Code Style

Follow the existing repository style.

Use compact C++ formatting with braces on separate lines:

```cpp
template<typename T>
void func(T&& value)
{
    if(condition)
    {
        process(std::forward<T>(value));
    }
}
```

General preferences:

- Four-space indentation.
- No unnecessary whitespace.
- No unnecessary blank lines.
- Clear and consistent naming.
- Meaningful names for members and helper functions.
- Prefer snake_case for functions and variables.
- Prefer PascalCase for types.
- Use trailing underscores for private data members where consistent with existing code.

Do not perform unrelated formatting changes or repository-wide reformatting.

Comments should explain non-obvious design decisions, invariants, constraints, and performance trade-offs rather than restating the code.

### 4.3 Allocator Correctness

Pay particular attention to:

- Alignment requirements.
- Actual Block Stride.
- Integer overflow.
- Pointer arithmetic.
- Object lifetime.
- Raw storage management.
- Allocation failure.
- Exception safety.
- Resource ownership.
- Copy and move semantics.
- Upstream resource lifetime.
- Size Class mapping consistency.
- Page ownership and metadata validity.
- Free List invariants.
- Pointer invalidation after release.
- Sized deallocation contracts.
- PMR interface requirements.

Clearly distinguish caller preconditions, Debug checks, Release behavior, and guarantees provided by the C++ standard.

Do not add expensive runtime validation to the Fast Path without discussing its necessity.

## 5. Repository and Git Guidelines

### 5.1 Repository Inspection

Before starting a development task, inspect relevant repository state:

- Current working directory.
- AGENTS.md.
- Current Git branch.
- HEAD, if it exists.
- git status.
- Staged and unstaged changes.
- Relevant source files.
- CMake configuration.
- Existing tests and benchmarks.

Do not assume that the repository structure matches previous conversations.

Preserve existing user modifications.

If unexpected changes or conflicts affect the current task, report them before proceeding.

### 5.2 Git Operations

Do not perform Git write operations without explicit authorization.

This includes:

- Creating or switching branches.
- Staging files.
- Creating commits.
- Creating or deleting tags.
- Merging.
- Rebasing.
- Resetting.
- Stashing.
- Pushing.

Never overwrite, discard, or revert user changes without authorization.

Do not modify the original MyCppContainer repository.

Each commit should represent a coherent and reasonably scoped change.

Major version boundaries should have identifiable Git commits or tags to support reproducible performance comparisons.

## 6. Development Workflow

### 6.1 V0 — Human-driven Migration

During V0, the user performs the repository initialization, source migration, CMake configuration, and related engineering work manually.

The purpose is to reinforce practical knowledge of Git, CMake, dependency management, testing, and repository organization.

Codex must follow this workflow:

1. Inspect the actual repository in read-only mode.
2. Identify the next small task.
3. Explain the task and relevant engineering concepts.
4. Provide necessary commands, file lists, and acceptance criteria.
5. Wait for the user to perform the task.
6. Review the implementation when explicitly requested.
7. Report problems and explain possible corrections.
8. Execute builds and tests only when authorized.
9. Continue to the next task only after acceptance.

During V0, Codex must not automatically:

- Create or modify project files.
- Copy or migrate source files.
- Modify CMake configuration.
- Rewrite documentation.
- Fix reported problems.
- Perform Git write operations.

The user may explicitly authorize exceptions for individual tasks.

### 6.2 V1 and Later — Design-driven Implementation

The user leads technical understanding, architecture design, and engineering decisions.

Development follows a design-driven workflow:

1. Define the current Part and its objectives.
2. Study relevant allocator principles and reference implementations.
3. Discuss data structures, interfaces, invariants, and design alternatives.
4. Confirm the technical design.
5. Receive an explicit implementation prompt from the user.
6. Implement only the authorized Part.
7. Add necessary tests and CMake integration.
8. Execute relevant validation.
9. Report implementation details and results.
10. Wait for user review and acceptance.

Codex may implement code and tests within the explicitly authorized scope.

Do not independently decide major architectural changes.

Do not implement future roadmap features in advance.

A general request to continue does not automatically authorize code modification.

If a request is for explanation, research, planning, or code review, remain read-only unless the user explicitly requests changes.

### 6.3 Task Boundaries

Each development task should have:

- A clear objective.
- A limited implementation scope.
- Confirmed design decisions.
- Explicit correctness requirements.
- Acceptance criteria.
- Clear exclusions.

Avoid implementing multiple unrelated features in a single task.

If the implementation requires a significant change to the approved design, report the issue and wait for further authorization.

## 7. Testing Guidelines

Use Catch2 and CTest for correctness testing.

During V0, preserve relevant allocator regression tests inherited from MyCppContainer.

Do not migrate unrelated container tests by default.

Starting from V1, add tests specifically targeting SizeClassAllocator and its subsequent versions.

Relevant test categories include:

- Basic allocation and deallocation.
- Boundary sizes.
- Size Class boundaries.
- Alignment.
- Memory reuse.
- Multiple Pages or Chunks.
- Capacity exhaustion.
- Allocation failure.
- Exception safety.
- Upstream allocation and deallocation.
- Release semantics.
- Page state transitions.
- Memory reclamation.
- Randomized allocation traces.
- Regression tests.

Only introduce tests relevant to implemented features.

Run appropriate Debug, Release, ASan, and UBSan configurations.

Do not weaken or remove existing tests merely to make a new implementation pass.

Do not claim that tests passed unless they were actually executed successfully.

Distinguish previously recorded test results from current validation results.

## 8. Benchmark and Performance Engineering

### 8.1 Benchmark Scope

Do not migrate the historical MyCppContainer benchmark suite during V0.

The original repository remains the authoritative source of its historical experimental results.

Starting from V1, establish a new benchmark suite focused on SizeClassAllocator.

Each subsequent version should primarily be compared against the previous version.

Do not repeat all previous experiments unless necessary for a specific research question.

### 8.2 Experimental Methodology

Before conducting an experiment, identify:

- The research question.
- The baseline.
- The independent variable.
- Controlled variables.
- The workload.
- The measurement boundaries.
- Relevant performance metrics.
- Expected trade-offs.

Keep comparable workloads consistent across versions.

Control relevant factors such as:

- Allocation size distributions.
- Alignment.
- Allocation and deallocation order.
- Object lifetime.
- Random seeds.
- Working-set size.
- CPU affinity.
- Compiler and optimization flags.
- Warm-up conditions.
- Initial allocator state.

Clearly distinguish:

- Allocator-only performance.
- Object construction and destruction.
- Application-level performance.
- Cold start.
- Hot reuse.
- Dynamic growth.
- First touch.
- Memory reclamation.
- Fast Path and Slow Path.

### 8.3 Performance Metrics

Select metrics according to the research question.

Potential metrics include:

- ns/op.
- cycles/op.
- instructions/op.
- IPC.
- Throughput.
- Branch misses.
- Cache misses.
- dTLB misses.
- Page faults.
- Upstream allocation count.
- Requested bytes.
- Live Block bytes.
- Reserved bytes.
- Metadata bytes.
- Internal fragmentation.
- RSS.
- Peak memory.
- P50.
- P99.
- P99.9.

Do not collect every metric for every experiment.

### 8.4 Performance Interpretation

A new version is not required to outperform the previous version in every metric.

A design may sacrifice allocation latency in exchange for better memory utilization, locality, reclamation, or additional functionality.

Do not claim that a specialized allocator is generally faster than an industrial allocator based on a narrow workload.

Do not confuse:

- Requested size with actual Block Stride.
- Reserved memory with resident memory.
- Returning memory to an upstream allocator with returning memory to the operating system.
- Reserve with Prefault.
- Microbenchmark results with application-level performance.
- Conditioned Fast Path or Slow Path latency with overall workload latency.

Consider measurement overhead, sample size, workload fairness, and experimental limitations.

Never fabricate benchmark results or hardware performance counter data.

## 9. Reference Implementation Research

Study relevant open-source allocator implementations according to the current development task.

Primary references:

- SGI STL allocator.
- Loki Allocator.
- libstdc++ PMR implementation.
- TCMalloc: https://github.com/google/tcmalloc
- mimalloc: https://github.com/microsoft/mimalloc
- jemalloc: https://github.com/jemalloc/jemalloc
- rpmalloc: https://github.com/mjansson/rpmalloc
- DPDK: https://github.com/DPDK/dpdk
- snmalloc: https://github.com/microsoft/snmalloc

When analyzing a reference implementation:

- Prefer actual source code and official design documentation.
- Identify the relevant version or commit.
- Identify source files, structures, classes, and functions.
- Explain relevant data structures and invariants.
- Trace important allocation and deallocation paths.
- Explain the problem addressed by each design.
- Discuss performance benefits and trade-offs.
- Distinguish reference implementation details from C++ standard guarantees.

Do not blindly reproduce industrial allocator designs.

Do not mix implementation details from different versions without clarification.

Do not copy substantial third-party code without checking its license and receiving authorization.

Important allocator concepts may be studied and documented without being implemented in MyCppAllocator.

## 10. Scope Control

The single-threaded phase does not include:

- Thread-local caches.
- Per-CPU caches.
- Atomic Free Lists.
- CAS-based allocation.
- Remote Free.
- Concurrent memory reclamation.
- Lock-free allocator structures.
- rseq.
- Complete malloc/free replacement.

These topics may be studied for architectural understanding but must not be implemented without explicit authorization.

The following are optional research directions rather than mandatory deliverables:

- Bitmap allocation.
- Complex Page Maps.
- Dedicated Page Heap.
- mmap and madvise backends.
- Huge Pages.
- Cross-class Page reuse.
- Advanced memory reclamation policies.

Do not expand project scope merely to reproduce more industrial allocator features.

Prefer a small number of well-understood, correctly implemented, and experimentally evaluated designs.

## 11. Documentation

Maintain accurate project documentation.

Documentation should explain:

- Project goals and current scope.
- Implemented components.
- Allocator architecture.
- Important design decisions.
- Public interface contracts.
- Build and test instructions.
- Benchmark reproduction instructions.
- Experimental results and limitations.
- Known issues.
- Current version and development progress.

Record the provenance of code migrated from MyCppContainer.

Keep historical experimental results separate from newly generated results.

Do not document planned features as completed features.

Do not invent performance claims.

Update documentation when explicitly authorized or when documentation changes are included in the current task.

## 12. Task Completion Report

After completing an authorized implementation or review task, report:

1. Task objectives.
2. Files modified, if any.
3. Implementation details or review findings.
4. Important design decisions.
5. Commands executed.
6. Build and test results.
7. Benchmark results, if applicable.
8. Known issues and limitations.
9. Whether the acceptance criteria have been satisfied.

Clearly identify anything that was not verified.

During read-only review, explicitly confirm that no source files were modified.

Do not automatically fix discovered issues unless authorized.

Do not automatically proceed to the next Part after completing the current task.

Wait for user review and further instructions.

## 13. Communication

Use Chinese for communication with the user unless otherwise requested.

Use English for source code identifiers and code comments.

Keep explanations technically precise and focused on the current task.

Explain why a design is useful, what problem it solves, and what trade-offs it introduces.

Distinguish confirmed facts, experimental observations, hypotheses, and recommendations.

The purpose of this project is not simply to produce working code, but to develop a deep understanding of memory allocator architecture and performance engineering.