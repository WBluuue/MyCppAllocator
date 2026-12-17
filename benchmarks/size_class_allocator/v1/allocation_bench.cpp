#include "operations.hpp"
using namespace lab;
int main(int argc, char **argv)
{
    auto add = [](string a, string mode, string w, size_t n)
    {
        benchmark::RegisterBenchmark(label("B1", a, mode, w, n).c_str(),
                                     [=](State &s)
                                     {
                                         const auto t = trace(w);
                                         auto factory = [&](auto f)
                                         { dispatch(a, t[0], *system_resource(), f); };
                                         if (mode == "Cold")
                                             cold(s, factory, t, n);
                                         else
                                             factory([&](auto &pool) { warm(s, pool, mode, t, n); });
                                     });
    };
    for (auto a : main_alloc)
    {
        for (auto w : names)
            add(a, "Interleaved", w, length);
        for (size_t n : {256, 4096})
        {
            for (auto w : {"Fixed64A8", "ShuffledUniform", "Random", "Mixed"})
                add(a, "Batch", w, n);
            for (auto w : {"ShuffledUniform", "Mixed"})
                add(a, "Churn", w, n);
        }
        for (auto w : {"Fixed64A8", "Random"})
            add(a, "Cold", w, length);
    }
    for (auto w : {"Fixed24A8", "Fixed64A8", "Fixed512A64"})
        add("FixedPool", "Interleaved", w, length);
    for (size_t n : {256, 4096})
        add("FixedPool", "Batch", "Fixed64A8", n);
    return run(argc, argv);
}
