#include "variants/policies.hpp"
#include "operations.hpp"
using namespace lab;
int main(int argc, char **argv)
{
    for (auto name : policies)
        for (auto row : policy_cases())
        {
            benchmark::RegisterBenchmark(label("B5", name, row.mode, row.w, row.n).c_str(),
                                         [=](State &s)
                                         {
                                             const auto t = trace(row.w);
                                             variant(name,
                                                     [&]<class A>
                                                     {
                                                         auto &up = *system_resource();
                                                         if (row.mode == "Cold")
                                                             cold(
                                                                 s,
                                                                 [&](auto f)
                                                                 {
                                                                     A a(up);
                                                                     f(a);
                                                                 },
                                                                 t, row.n);
                                                         else
                                                         {
                                                             A a(up);
                                                             warm(s, a, row.mode, t, row.n);
                                                         }
                                                     });
                                         });
        }
    return run(argc, argv);
}
