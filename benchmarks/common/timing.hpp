#pragma once
#include <benchmark/benchmark.h>
#include <chrono>
#include <cstdint>
namespace lab
{
using State = benchmark::State;
template <class F> inline int64_t elapsed(F &&f)
{
    using Clock = std::chrono::steady_clock;
    auto a = Clock::now();
    f();
    benchmark::ClobberMemory();
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - a).count();
}
inline void items(State &s, int n)
{
    s.SetItemsProcessed(s.iterations() * n);
    s.counters["units"] = n;
}
inline void event(State &s, int64_t ns)
{
    s.counters["event_ns"] = double(ns) / s.iterations();
    items(s, 1);
}
inline int run(int argc, char **argv)
{
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv))
        return 1;
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
    return 0;
}
} // namespace lab
