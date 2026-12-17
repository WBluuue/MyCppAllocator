#include "operations.hpp"
#include "variants/policies.hpp"
using namespace lab;
int main(int argc, char **argv)
{
    for (auto name : metadata)
    {
        auto add = [&](string mode, size_t n)
        {
            benchmark::RegisterBenchmark(label("B4", name, mode, "Classes", n).c_str(),
                                         [=](State &s)
                                         {
                                             variant(name,
                                                     [&]<class A>
                                                     {
                                                         std::optional<A> a;
                                                         auto &up = *system_resource();
                                                         vector<Live> live(n);
                                                         vector<Request> requests(n);
                                                         for (size_t i = 0; i < n; ++i)
                                                             requests[i] = {8 * (i + 1), 8};
                                                         int64_t ns = 0;
                                                         auto construct = [&]
                                                         {
                                                             auto *p = &a.emplace(up);
                                                             benchmark::DoNotOptimize(p);
                                                             benchmark::ClobberMemory();
                                                         };
                                                         if (mode == "Lifecycle")
                                                         {
                                                             for (auto _ : s)
                                                             {
                                                                 construct();
                                                                 a.reset();
                                                             }
                                                             items(s, 1);
                                                             return;
                                                         }
                                                         if (mode == "Construct")
                                                         {
                                                             for (auto _ : s)
                                                             {
                                                                 ns += elapsed(construct);
                                                                 a.reset();
                                                             }
                                                         }
                                                         else if (mode == "Destroy")
                                                         {
                                                             for (auto _ : s)
                                                             {
                                                                 construct();
                                                                 ns += elapsed([&] { a.reset(); });
                                                             }
                                                         }
                                                         else
                                                         {
                                                             for (auto _ : s)
                                                             {
                                                                 construct();
                                                                 ns += elapsed(
                                                                     [&]
                                                                     {
                                                                         for (size_t j = 0; j < n; ++j)
                                                                             live[j] = get(*a, requests[j]);
                                                                     });
                                                                 for (auto x : live)
                                                                     put(*a, x);
                                                                 a.reset();
                                                             }
                                                         }
                                                         event(s, ns);
                                                     });
                                         });
        };
        for (auto mode : {"Construct", "Destroy", "Lifecycle"})
            add(mode, 0);
        for (size_t n : {1, 8, 16, 32, 64})
            add("Activate", n);
        for (string mode : {"Interleaved", "Batch", "Churn"})
            for (string w : {"ShuffledUniform", "Random"})
            {
                benchmark::RegisterBenchmark(label("B4", name, mode, w, length).c_str(),
                                             [=](State &s)
                                             {
                                                 auto t = trace(w);
                                                 variant(name,
                                                         [&]<class A>
                                                         {
                                                             A a(*system_resource());
                                                             warm(s, a, mode, t, length);
                                                         });
                                             });
            }
    }
    return run(argc, argv);
}
