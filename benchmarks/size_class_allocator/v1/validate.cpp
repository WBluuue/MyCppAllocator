#include "variants/policies.hpp"
#include "variants/slots.hpp"
#include <iostream>
#include <fstream>
#include <map>
#include <set>
using namespace lab;
template <class A> void exercise(A &a, const vector<Request> &t)
{
    vector<Live> live;
    std::set<void *> unique;
    for (auto r : t)
    {
        auto x = get(a, r);
        if (reinterpret_cast<uintptr_t>(x.p) % r.alignment)
        {
            std::cerr << "alignment " << r.bytes << " " << r.alignment << "\n";
            throw std::runtime_error("misaligned");
        }
        check(unique.insert(x.p).second, "overlap");
        std::fill_n(static_cast<unsigned char *>(x.p), r.bytes, static_cast<unsigned char>(live.size()));
        live.push_back(x);
    }
    for (size_t i = 0; i < t.size(); ++i)
    {
        auto p = static_cast<unsigned char *>(live[i].p);
        check(std::all_of(p, p + t[i].bytes,
                          [i](unsigned char c) { return c == static_cast<unsigned char>(i); }),
              "contents");
        put(a, live[i]);
    }
}
int main(int argc, char **argv)
{
    if (argc != 2)
        return 1;
    string dir = argv[1];
    StdPool stdpool;
    std::cout << "Google Benchmark " << GB_VERSION << " libstdc++ " << __GLIBCXX__
              << " StdPool max_blocks_per_chunk " << stdpool.options().max_blocks_per_chunk
              << " largest_required_pool_block " << stdpool.options().largest_required_pool_block
              << " empty string capacity " << std::pmr::string{}.capacity() << '\n';
    std::ofstream hist(dir + "/workload_histograms.csv"), seq(dir + "/requests.csv"),
        sizes(dir + "/metadata.csv");
    hist << "workload,class_bytes,count\n";
    seq << "workload,index,bytes,alignment,slot256,slot4096\n";
    auto p = positions(256), q = positions(length);
    auto u = trace("Uniform"), v = trace("ShuffledUniform");
    std::sort(u.begin(), u.end());
    std::sort(v.begin(), v.end());
    check(u == v, "composition");
    for (auto w : names)
    {
        auto t = trace(w);
        check(t == trace(w), "rng");
        std::map<size_t, int> counts;
        for (size_t i = 0; i < length; ++i)
        {
            auto [b, a] = t[i];
            check(std::has_single_bit(a), "alignment");
            size_t j = sc::index(b, a);
            if (w != "Mixed" && w != "Unpooled")
                check(j < 64, "mapping");
            ++counts[j == 64 ? 0 : sc::block_size(j)];
            seq << w << ',' << i << ',' << b << ',' << a << ',' << p[i] << ',' << q[i] << '\n';
        }
        for (auto [b, n] : counts)
            hist << w << ',' << b << ',' << n << '\n';
        for (auto name : main_alloc)
        {
            std::cerr << name << " " << w << "\n";
            Tracker tr;
            dispatch(name, t[0], tr, [&](auto &a) { exercise(a, t); });
            tr.verify();
        }
    }
    sizes << "allocator,active,static_bytes,fixed_pool_bytes,constructed,dynamic_pool_bytes\n";
    for (auto name : metadata)
        variant(name,
                [&]<class A>
                {
                    for (int n : {0, 1, 8, 16, 32, 64})
                        sizes << name << ',' << n << ',' << sizeof(A) << ',' << sizeof(Fixed) << ','
                              << (name == "Array" ? 64 : n) << ','
                              << (name == "UniquePtrLazy" ? n * sizeof(Fixed) : 0) << '\n';
                });
    for (string name : {"Array", "UniquePtrLazy", "OptionalLazy", "FixedCount", "FixedBytes", "Hybrid"})
    {
        variant(name,
                [&]<class A>
                {
                    Tracker t;
                    A a(t);
                    for (size_t b = 8; b <= 512; b += 8)
                    {
                        size_t n = name == "FixedCount" ? 64 : name == "FixedBytes" ? 4096 / b : cap(b);
                        auto calls = t.calls;
                        exercise(a, vector<Request>(n + 1, {b, 8}));
                        check(t.calls == calls + 2 && t.current == 2 * n * b, "capacity");
                        for (auto [_, r] : t.live)
                            check(r.alignment == sc::pool_alignment(b / 8 - 1), "pool alignment");
                        a.release();
                        t.verify();
                    }
                    exercise(a, trace("Random"));
                    a.release();
                    t.verify();
                });
    }
    for (size_t k : {1, 65, 129, 193, 257, 513})
    {
        Tracker tr;
        {
            Direct d(tr);
            for (size_t j = 0; j < k; ++j)
                get(d, {64, 8});
            check(tr.calls == 1 + (k - 1) / 64, "growth");
        }
        tr.verify();
    }
    Slots slots(1024);
    Direct a(slots);
    exercise(a, vector<Request>(1024, {4096, 16}));
    std::cout << "validation passed\n";
}
