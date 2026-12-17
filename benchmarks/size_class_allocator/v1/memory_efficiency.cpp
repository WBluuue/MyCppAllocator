#include "variants/policies.hpp"
#include <iostream>
#include <set>
using namespace lab;
static string ratio(size_t a, size_t b) { return b ? std::to_string(double(a) / b) : "N/A"; }
static string number(bool available, size_t n) { return available ? std::to_string(n) : "N/A"; }
template <class A> void sample(A &a, Tracker &t, string name, Scenario row)
{
    const auto [mode, w, n] = row;
    auto req = trace(w);
    auto pos = positions(n);
    vector<Live> live(n);
    bool own = name != "NewDelete" && name != "StdPool";
    std::set<size_t> active;
    size_t direct_calls = 0, direct_bytes = 0;
    auto take = [&](Request r)
    {
        size_t idx = sc::index(r.bytes, r.alignment);
        if (idx == sc::count)
        {
            ++direct_calls;
            direct_bytes += std::max(size_t{1}, r.bytes);
        }
        else
            active.insert(idx);
        return get(a, r);
    };
    auto record = [&](string phase, size_t step)
    {
        size_t bytes = 0, blocks = 0;
        for (auto x : live)
            if (x.p)
            {
                auto r = x.r;
                bytes += r.bytes;
                auto i = sc::index(r.bytes, r.alignment);
                blocks += i == sc::count ? std::max(size_t{1}, r.bytes) : sc::block_size(i);
            }
        std::cout << name << ',' << mode << ',' << w << ',' << n << ',' << phase << ',' << step << ','
                  << bytes << ',' << number(own, blocks) << ',' << number(own, blocks - bytes) << ','
                  << (own ? ratio(blocks - bytes, blocks) : "N/A") << ',' << t.calls << ',' << t.frees
                  << ',' << t.total << ',' << t.current << ',' << t.peak << ',' << ratio(bytes, t.current)
                  << ',' << number(own, t.calls - direct_calls) << ','
                  << number(own, t.total - direct_bytes) << ',' << number(own, active.size()) << ','
                  << number(name != "NewDelete", sizeof(A)) << ','
                  << number(name == "UniquePtrLazy", active.size() * sizeof(Fixed)) << '\n';
    };
    record("empty", 0);
    for (size_t i = 0; i < n; ++i)
        live[i] = take(req[i]);
    record("full", 0);
    if (mode == "Churn")
    {
        for (size_t i = 0; i < 2 * length; ++i)
        {
            size_t j = i % length;
            auto &x = live[pos[j]];
            put(a, x);
            x = take(req[j]);
            if ((i + 1) % 256 == 0)
                record("churn", i + 1);
        }
    }
    for (size_t i = 0; i < n; ++i)
    {
        put(a, live[i]);
        live[i].p = nullptr;
        if (i + 1 == n / 2)
            record("half", 0);
    }
    record("retained", 0);
    if constexpr (requires { a.release(); })
        a.release();
    record("released", 0);
    t.verify();
}
static void row(string name, Scenario spec)
{
    Tracker t;
    if (name == "PMR")
    {
        PMR a(t);
        sample(a, t, name, spec);
    }
    else if (name == "StdPool")
    {
        StdPool a(&t);
        sample(a, t, name, spec);
    }
    else if (name == "NewDelete")
        sample(t, t, name, spec);
    else
        variant(name,
                [&]<class A>
                {
                    A a(t);
                    sample(a, t, name, spec);
                });
    t.verify();
}
int main()
{
    std::cout << "allocator,mode,workload,n,phase,step,requested,live_block,fragmentation,fragmentation_"
                 "rate,calls,frees,total_bytes,outstanding,peak,utilization,chunks,chunk_bytes,active_"
                 "classes,static_bytes,dynamic_pool_bytes\n";
    for (auto a : main_alloc)
    {
        for (auto w : names)
            for (size_t n : {256, 4096})
                row(a, {"Batch", w, n});
        for (string w : {"ShuffledUniform", "Random", "Mixed"})
            for (size_t n : {256, 4096})
                row(a, {"Churn", w, n});
    }
    for (auto a : policies)
        for (auto spec : policy_cases())
            row(a, spec);
    for (auto a : metadata)
        for (string w : {"Fixed64A8", "ShuffledUniform", "Random"})
            row(a, {"Batch", w, 4096});
}
