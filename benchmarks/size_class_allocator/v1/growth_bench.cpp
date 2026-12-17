#include "size_class_allocator/common/pools.hpp"
using namespace lab;
int main(int argc, char **argv)
{
    for (string name : {"Direct", "FixedPool"})
        for (int k : {0, 1, 2, 65, 129, 193, 257, 513})
        {
            string mode = k == 0                 ? "Reuse"
                          : k == 1               ? "First"
                          : k == 2               ? "Bump"
                          : k == 257 || k == 513 ? "Metadata"
                                                 : "Growth";
            benchmark::RegisterBenchmark(label("B3", name, mode, "Fixed64A8", k).c_str(),
                                         [=](State &s)
                                         {
                                             int64_t ns = 0;
                                             Request r{64, 8};
                                             auto measure = [&](auto &a)
                                             {
                                                 if (k == 0)
                                                     put(a, get(a, r));
                                                 for (int i = 1; i < k; ++i)
                                                     get(a, r);
                                                 benchmark::ClobberMemory();
                                                 ns += elapsed([&] { get(a, r); });
                                             };
                                             if (name == "Direct")
                                             {
                                                 for (auto _ : s)
                                                 {
                                                     Direct a;
                                                     measure(a);
                                                 }
                                             }
                                             else
                                             {
                                                 for (auto _ : s)
                                                 {
                                                     FixedArm a(r, *system_resource());
                                                     measure(a);
                                                 }
                                             }
                                             event(s, ns);
                                         });
        }
    return run(argc, argv);
}
