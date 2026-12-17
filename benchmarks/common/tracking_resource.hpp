#pragma once
#include "workload.hpp"
#include <memory_resource>
#include <unordered_map>
namespace lab
{
using Resource = std::pmr::memory_resource;
inline Resource *system_resource() { return std::pmr::new_delete_resource(); }
struct Tracker final : Resource
{
    Resource *up;
    size_t calls = 0, frees = 0, total = 0, current = 0, peak = 0;
    std::unordered_map<void *, Request> live;
    explicit Tracker(Resource *p = system_resource()) : up(p) {}
    void *do_allocate(size_t b, size_t a) override
    {
        auto p = up->allocate(b, a);
        check(live.emplace(p, Request{b, a}).second, "duplicate allocation");
        ++calls;
        total += b;
        current += b;
        peak = std::max(peak, current);
        return p;
    }
    void do_deallocate(void *p, size_t b, size_t a) override
    {
        check(live.at(p) == Request{b, a}, "mismatched request");
        live.erase(p);
        ++frees;
        current -= b;
        up->deallocate(p, b, a);
    }
    bool do_is_equal(const Resource &r) const noexcept override { return this == &r; }
    void verify() const { check(!current && live.empty() && calls == frees, "upstream leak"); }
};
} // namespace lab
