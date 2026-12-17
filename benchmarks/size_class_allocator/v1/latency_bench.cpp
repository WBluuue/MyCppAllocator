#include "size_class_allocator/common/pools.hpp"
#include <iostream>
using namespace lab;
int main(int argc, char **)
{
    const size_t warm_n = argc > 1 ? 256 : 100000;
    const size_t growth_n = argc > 1 ? 32 : 10000;
    vector<int64_t> samples(warm_n);
    std::cout << "allocator,path,operation,sample,ns\n";
    auto output = [&](string a, string path, string op, size_t n)
    {
        for (size_t k = 0; k < n; ++k)
            std::cout << a << ',' << path << ',' << op << ',' << k << ',' << samples[k] << '\n';
    };
    for (auto &x : samples)
        x = elapsed([] {});
    output("Clock", "Empty", "timer", warm_n);
    auto arms = main_alloc;
    arms.push_back("FixedPool");
    const auto pos = positions(length);
    for (auto name : arms)
    {
        for (string w : {"Fixed64A8", "ShuffledUniform", "Random", "Mixed", "Unpooled"})
        {
            if (name == "FixedPool" && w != "Fixed64A8")
                continue;
            auto t = trace(w);
            dispatch(name, t[0], *system_resource(),
                     [&](auto &a)
                     {
                         if (w == "Mixed")
                         {
                             vector<Live> live(length);
                             for (size_t i = 0; i < length; ++i)
                                 live[i] = get(a, t[i]);
                             for (size_t i = 0; i < length; ++i)
                             {
                                 auto &x = live[pos[i]];
                                 put(a, x);
                                 x = get(a, t[i]);
                             }
                             for (size_t i = 0; i < warm_n; ++i)
                             {
                                 auto &x = live[pos[i % length]];
                                 auto r = t[i % length];
                                 samples[i] = elapsed(
                                     [&]
                                     {
                                         put(a, x);
                                         x = get(a, r);
                                     });
                             }
                             for (auto x : live)
                                 put(a, x);
                             output(name, "MixedChurn", "pair", warm_n);
                         }
                         else
                         {
                             for (auto r : t)
                                 put(a, get(a, r));
                             if (w == "Unpooled")
                             {
                                 for (auto &ns : samples)
                                 {
                                     Live x;
                                     ns = elapsed([&] { x = get(a, t[0]); });
                                     put(a, x);
                                 }
                                 output(name, w, "allocate", warm_n);
                                 for (auto &ns : samples)
                                 {
                                     auto x = get(a, t[0]);
                                     ns = elapsed([&] { put(a, x); });
                                 }
                                 output(name, w, "deallocate", warm_n);
                             }
                             else
                             {
                                 for (size_t i = 0; i < warm_n; ++i)
                                 {
                                     auto r = t[i % length];
                                     samples[i] = elapsed([&] { put(a, get(a, r)); });
                                 }
                                 output(name, w, "pair", warm_n);
                             }
                         }
                     });
        }
        if (name != "FixedPool" && name != "Direct")
            continue;
        for (int k : {1, 65, 257, 513})
        {
            Request r{64, 8};
            for (size_t i = 0; i < growth_n; ++i)
                dispatch(name, r, *system_resource(),
                         [&](auto &a)
                         {
                             for (int j = 1; j < k; ++j)
                                 get(a, r);
                             benchmark::ClobberMemory();
                             samples[i] = elapsed([&] { get(a, r); });
                         });
            output(name, "Growth" + std::to_string(k), "allocate", growth_n);
        }
    }
}
