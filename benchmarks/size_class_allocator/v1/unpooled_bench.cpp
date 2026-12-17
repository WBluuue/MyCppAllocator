#include "variants/slots.hpp"
using namespace lab;
static void lookup(State &s, Resource &up, size_t n, const string &mode)
{
    Direct a(up);
    auto pos = positions(n);
    if (mode != "Random")
        std::fill(pos.begin(), pos.end(), mode == "First" ? 0 : mode == "Middle" ? n / 2 : n - 1);
    vector<Live> order(n);
    for (auto &x : order)
        x = get(a, {4096, 16});
    int64_t ns = 0;
    size_t k = 0, probes = 0;
    for (auto _ : s)
    {
        size_t i = pos[k++ % length];
        probes += i + 1;
        auto x = order[i];
        ns += elapsed([&] { put(a, x); });
        // Mirror production swap-last removal, then restore length.
        order[i] = order.back();
        order.back() = get(a, x.r);
    }
    for (auto x : order)
        put(a, x);
    event(s, ns);
    s.counters["probes"] = double(probes) / s.iterations();
}
int main(int argc, char **argv)
{
    for (auto a : main_alloc)
        for (Request r : {Request{513, 8}, Request{4096, 16}, Request{65536, 64}, Request{32, 128}})
            for (string mode : {"Allocate", "Deallocate", "Pair"})
            {
                string w = std::to_string(r.bytes) + "A" + std::to_string(r.alignment);
                benchmark::RegisterBenchmark(label("B2", a, mode, w, 1).c_str(),
                                             [=](State &s)
                                             {
                                                 dispatch(a, r, *system_resource(),
                                                          [&](auto &pool)
                                                          {
                                                              put(pool, get(pool, r));
                                                              int64_t ns = 0;
                                                              if (mode == "Pair")
                                                              {
                                                                  for (auto _ : s)
                                                                      put(pool, get(pool, r));
                                                                  items(s, 1);
                                                                  return;
                                                              }
                                                              if (mode == "Allocate")
                                                              {
                                                                  for (auto _ : s)
                                                                  {
                                                                      Live x;
                                                                      ns += elapsed([&]
                                                                                    { x = get(pool, r); });
                                                                      put(pool, x);
                                                                  }
                                                              }
                                                              else
                                                              {
                                                                  for (auto _ : s)
                                                                  {
                                                                      auto x = get(pool, r);
                                                                      ns += elapsed([&] { put(pool, x); });
                                                                  }
                                                              }
                                                              event(s, ns);
                                                          });
                                             });
            }
    for (auto n : {1, 4, 16, 64, 256, 1024})
        for (string a : {"Direct", "Slots"})
            for (string pos : {"First", "Middle", "Last", "Random"})
                benchmark::RegisterBenchmark(label("B2", a, pos, "Lookup4096A16", n).c_str(),
                                             [=](State &s)
                                             {
                                                 if (a == "Direct")
                                                     lookup(s, *system_resource(), n, pos);
                                                 else
                                                 {
                                                     Slots slots(n);
                                                     lookup(s, slots, n, pos);
                                                 }
                                             });
    return run(argc, argv);
}
