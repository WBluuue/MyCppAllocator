# SizeClassAllocator V1

Run from the project root using benchmarks/scripts/run_v1.sh. The matrix and units are documented in benchmarks/methodology.md. allocation_bench through pmr_container_bench are Google Benchmark programs. memory_efficiency and latency_bench write CSV to stdout. validate takes a writable output directory and checks the workload, upstream accounting, actual growth boundaries and benchmark-only variants. All variants are private to this version.
