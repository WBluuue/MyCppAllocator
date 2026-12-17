#include "size_class_allocator/common/pools.hpp"
#include <list>
#include <numeric>
using namespace lab;
using Vec = std::pmr::vector<int>;
using Map = std::pmr::unordered_map<int, int>;
using List = std::pmr::list<int>;
using Str = std::pmr::string;
struct Info
{
    size_t buckets = 0;
    float load = 0;
    bool rehash = false;
};
template <class C> void observe(C &c)
{
    auto *p = &c;
    benchmark::DoNotOptimize(p);
    benchmark::ClobberMemory();
}
static void containers(State &s, Resource &up, string kind, string mode, int n)
{
    vector<int> keys(n);
    std::iota(keys.begin(), keys.end(), 0);
    std::mt19937 rng(42);
    std::shuffle(keys.begin(), keys.end(), rng);
    // Mirror a single iteration outside timing with a front-end counter.
    Tracker front(&up);
    Info info;
    auto experiment = [&]<bool probe>(Resource *r)
    {
        Vec vec(r);
        Map map(r);
        List list(r);
        if (mode == "Reuse")
            vec.reserve(n);
        if (mode == "Churn")
        {
            if (kind == "Map")
                for (int i : keys)
                    map.emplace(i, i);
            else
                for (int i : keys)
                    list.push_back(i);
        }
        auto before = front.calls;
        auto once = [&]
        {
            if (kind == "Vector")
            {
                if (mode == "Reuse")
                {
                    vec.clear();
                    for (int i : keys)
                        vec.push_back(i);
                    observe(vec);
                }
                else
                {
                    Vec v(r);
                    if (mode == "Reserve")
                        v.reserve(n);
                    if (mode == "Sized")
                        v.assign(n, 42);
                    else
                        for (int i : keys)
                            v.push_back(i);
                    observe(v);
                }
            }
            else if (kind == "List")
            {
                if (mode == "Churn")
                {
                    for (int i : keys)
                    {
                        list.pop_front();
                        list.push_back(i);
                    }
                    observe(list);
                }
                else if (mode == "Clear")
                {
                    for (int i : keys)
                        list.push_back(i);
                    observe(list);
                    list.clear();
                }
                else
                {
                    List x(r);
                    for (int i : keys)
                        x.push_back(i);
                    observe(x);
                }
            }
            else if (kind == "Map")
            {
                auto update = [&](Map &m)
                {
                    auto start = m.bucket_count();
                    if (mode == "Reserve")
                        m.reserve(n);
                    for (int i : keys)
                    {
                        if (mode == "Churn")
                            m.erase(i);
                        m.emplace(i, i);
                    }
                    observe(m);
                    if constexpr (probe)
                    {
                        check(m.size() == keys.size(), "map");
                        info = {m.bucket_count(), m.max_load_factor(), m.bucket_count() != start};
                    }
                    else
                        (void)start;
                };
                if (mode == "Churn")
                    update(map);
                else
                {
                    Map m(r);
                    update(m);
                }
            }
            else
            {
                Str x(r);
                if (mode == "Append")
                    for (int i = 0; i < n; ++i)
                        x.push_back('x');
                else
                    x.assign(n, 'x');
                observe(x);
            }
        };
        if constexpr (probe)
        {
            once();
            s.counters["alloc_calls"] = front.calls - before;
        }
        else
            for (auto _ : s)
                once();
    };
    experiment.template operator()<true>(&front);
    front.verify();
    experiment.template operator()<false>(&up);
    s.counters["buckets"] = info.buckets;
    s.counters["load_factor"] = info.load;
    s.counters["rehash"] = info.rehash;
    items(s, 1);
}
int main(int argc, char **argv)
{
    for (string a : {"PMR", "StdPool", "NewDelete"})
    {
        auto add = [&](string kind, string mode, int n)
        {
            benchmark::RegisterBenchmark(label("B6", a, mode, kind, n).c_str(),
                                         [=](State &s)
                                         {
                                             resource(a, *system_resource(), [&](Resource &r)
                                                      { containers(s, r, kind, mode, n); });
                                         });
        };
        for (int n : {16, 128, 1024, 8192})
            for (auto mode : {"Push", "Reserve", "Sized", "Reuse"})
                add("Vector", mode, n);
        for (int n : {128, 1024})
        {
            for (auto mode : {"Clear", "Build", "Churn"})
                add("List", mode, n);
            for (auto mode : {"Build", "Reserve", "Churn"})
                add("Map", mode, n);
        }
        for (int n : {8, 32, 1024})
            add("String", "Assign", n);
        add("String", "Append", 1024);
    }
    return run(argc, argv);
}
