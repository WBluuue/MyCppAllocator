#pragma once
#include "common/workload.hpp"
#include "common/tracking_resource.hpp"
#include "common/timing.hpp"
#include <mycppallocator/size_class_resource.hpp>
#include <optional>
namespace lab
{
using Direct = mycppallocator::SizeClassAllocator;
using PMR = mycppallocator::SizeClassResource;
using Fixed = mycppallocator::FixedBlockPool;
using StdPool = std::pmr::unsynchronized_pool_resource;
namespace sc = mycppallocator::detail;
constexpr auto grow = mycppallocator::CapacityPolicy::Growable;
inline size_t cap(size_t b) { return std::max(size_t{16}, 4096 / b); }
inline const vector<string> main_alloc = {"Direct", "PMR", "StdPool", "NewDelete"};
// Standalone fixed-block arm with identical physical layout.
struct FixedArm
{
    Fixed pool;
    FixedArm(Request r, Resource &up)
        : pool(sc::block_size(sc::index(r.bytes, r.alignment)),
               sc::pool_alignment(sc::index(r.bytes, r.alignment)),
               cap(sc::block_size(sc::index(r.bytes, r.alignment))), up, grow)
    {
    }
    void *allocate(size_t, size_t) { return pool.allocate(); }
    void deallocate(void *p, size_t, size_t) { pool.deallocate(p); }
    void release() { pool.release(); }
};
template <class A> inline Live get(A &a, Request r)
{
    void *p = a.allocate(r.bytes, r.alignment);
    benchmark::DoNotOptimize(p);
    return {p, r};
}
template <class A> inline void put(A &a, Live x) { a.deallocate(x.p, x.r.bytes, x.r.alignment); }
template <class F> void resource(const string &name, Resource &up, F &&f)
{
    if (name == "PMR")
    {
        PMR a(up);
        f(static_cast<Resource &>(a));
    }
    else if (name == "StdPool")
    {
        StdPool a(&up);
        f(static_cast<Resource &>(a));
    }
    else if (name == "NewDelete")
        f(up);
    else
        throw std::invalid_argument(name);
}
template <class F> void dispatch(const string &name, Request r, Resource &up, F &&f)
{
    if (name == "Direct")
    {
        Direct a(up);
        f(a);
    }
    else if (name == "FixedPool")
    {
        FixedArm a(r, up);
        f(a);
    }
    else
        resource(name, up, f);
}
inline string label(string g, string a, string mode, string w, size_t n)
{
    return g + "/" + a + "/" + mode + "/" + w + "/" + std::to_string(n);
}
} // namespace lab
